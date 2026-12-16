// #251: LIBERA FX's work on Godot's WorkerThreadPool (form A of docs/design/thread-provider.md).
#include "LiberaFxGodotThreads.h"

#include <algorithm>
#include <vector>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/classes/worker_thread_pool.hpp>
#include <godot_cpp/variant/dictionary.hpp>

namespace liberafx::godot_adapter {
namespace threads_detail {
// Runs task(context, i) for every i on the pool; the caller waits for the group (EffectWorld calls this only from
// the thread that advances it, never from a pool thread, so the wait never blocks a worker that the group needs).
void run(void*, std::uint32_t count, ParallelTask task, void* context) noexcept
{
    auto* pool = godot::WorkerThreadPool::get_singleton();
    if (!pool)
    {
        for (auto index = 0u; index < count; ++index) task(context, index);
        return;
    }
    const auto group = pool->add_native_group_task(task, context, static_cast<int>(count), -1, true, "LIBERA FX");
    pool->wait_for_group_task_completion(group);
}

// #259: a background job (the prepared-host pools' growth and freeing) as one WorkerThreadPool task. Godot frees a
// task's record only when it is waited for, so finished ones are collected on the next call (main thread only).
struct BackgroundCall final {
    ParallelTask task;
    void* context;
};
void runBackgroundCall(void* argument)
{
    const auto call = *static_cast<BackgroundCall*>(argument);
    delete static_cast<BackgroundCall*>(argument);
    call.task(call.context, 0);
}
std::vector<std::int64_t>& backgroundTasks()
{
    static auto tasks = std::vector<std::int64_t>{};
    return tasks;
}
bool background(void*, ParallelTask task, void* context) noexcept
{
    auto* pool = godot::WorkerThreadPool::get_singleton();
    if (!pool || !godot::Thread::is_main_thread()) return false;
    auto& tasks = backgroundTasks();
    tasks.erase(std::remove_if(tasks.begin(), tasks.end(), [pool](std::int64_t id) {
        if (!pool->is_task_completed(id)) return false;
        pool->wait_for_task_completion(id);
        return true;
    }), tasks.end());
    try
    {
        auto* call = new BackgroundCall{task, context};
        tasks.push_back(pool->add_native_task(&runBackgroundCall, call, false, "LIBERA FX background"));
        return true;
    }
    catch (...)
    {
        return false;
    }
}
} // namespace threads_detail

void registerThreadSettings()
{
    auto* settings = godot::ProjectSettings::get_singleton();
    if (!settings) return;
    if (!settings->has_setting(kLbThreadLanesSetting)) settings->set_setting(kLbThreadLanesSetting, 0);
    settings->set_initial_value(kLbThreadLanesSetting, 0);
    auto info = godot::Dictionary{};
    info["name"] = kLbThreadLanesSetting;
    info["type"] = godot::Variant::INT;
    info["hint"] = godot::PROPERTY_HINT_RANGE;
    info["hint_string"] = "0,16,1";
    settings->add_property_info(info);
}

Threads godotThreads()
{
    auto* settings = godot::ProjectSettings::get_singleton();
    auto lanes = settings ? static_cast<std::int64_t>(settings->get_setting(kLbThreadLanesSetting, 0)) : 0;
    if (lanes <= 0)
    {
        auto* os = godot::OS::get_singleton();
        lanes = os ? os->get_processor_count() : 1;
    }
    lanes = std::clamp<std::int64_t>(lanes, 1, kLbMaxThreadLanes);
    if (lanes <= 1 || !godot::WorkerThreadPool::get_singleton()) return {};
    return {static_cast<std::uint32_t>(lanes), &threads_detail::run, nullptr, &threads_detail::background, nullptr};
}
} // namespace liberafx::godot_adapter
