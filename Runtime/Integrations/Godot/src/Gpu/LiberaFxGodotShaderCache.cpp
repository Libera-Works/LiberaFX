// #268: the per-process SPIR-V cache (LiberaFxGodotShaderCache.h).
#include "LiberaFxGodotShaderCache.h"

#include <godot_cpp/classes/os.hpp>

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <utility>

namespace liberafx::godot_adapter {
namespace shader_cache_detail {

struct Cache final {
    std::mutex lock;
    std::map<std::pair<const godot::RenderingDevice*, std::string>, godot::Ref<godot::RDShaderSPIRV>> entries;
    std::atomic<std::uint64_t> compiles{0};
    std::atomic<std::uint64_t> hits{0};
};

// Leaked on purpose: Ref<> members must not be released after Godot's object database is gone at exit.
auto cache() -> Cache&
{
    static auto* instance = new Cache{};
    return *instance;
}

// LIBERAFX_GODOT_SHADER_CACHE=0 compiles every request (for before/after measurements only).
auto enabled() -> bool
{
    static const auto on = [] {
        auto* os = godot::OS::get_singleton();
        return !os || os->get_environment("LIBERAFX_GODOT_SHADER_CACHE") != "0";
    }();
    return on;
}

auto key(const godot::Ref<godot::RDShaderSource>& source) -> std::string
{
    auto text = std::string{};
    text += static_cast<char>('0' + static_cast<int>(source->get_language()));
    for (const auto stage : {godot::RenderingDevice::SHADER_STAGE_VERTEX, godot::RenderingDevice::SHADER_STAGE_FRAGMENT,
             godot::RenderingDevice::SHADER_STAGE_TESSELATION_CONTROL,
             godot::RenderingDevice::SHADER_STAGE_TESSELATION_EVALUATION, godot::RenderingDevice::SHADER_STAGE_COMPUTE})
    {
        const auto utf8 = source->get_stage_source(stage).utf8();
        text += '\x1f';
        text.append(utf8.get_data(), static_cast<std::size_t>(utf8.length()));
    }
    return text;
}

} // namespace shader_cache_detail

using namespace shader_cache_detail;

auto cachedSpirv(godot::RenderingDevice& device, const godot::Ref<godot::RDShaderSource>& source)
    -> godot::Ref<godot::RDShaderSPIRV>
{
    auto& shared = cache();
    if (source.is_null() || !enabled())
    {
        shared.compiles.fetch_add(1, std::memory_order_relaxed);
        return device.shader_compile_spirv_from_source(source);
    }
    auto entry = std::make_pair(static_cast<const godot::RenderingDevice*>(&device), key(source));
    {
        std::lock_guard<std::mutex> guard(shared.lock);
        if (const auto found = shared.entries.find(entry); found != shared.entries.end())
        {
            shared.hits.fetch_add(1, std::memory_order_relaxed);
            return found->second;
        }
    }
    // Compiled outside the lock: two threads asking for the same new source both compile once, the first one stored wins.
    auto spirv = device.shader_compile_spirv_from_source(source);
    shared.compiles.fetch_add(1, std::memory_order_relaxed);
    if (spirv.is_null()) return spirv;
    std::lock_guard<std::mutex> guard(shared.lock);
    return shared.entries.emplace(std::move(entry), spirv).first->second;
}

auto shaderCacheCompiles() -> std::uint64_t
{
    return cache().compiles.load(std::memory_order_relaxed);
}

auto shaderCacheHits() -> std::uint64_t
{
    return cache().hits.load(std::memory_order_relaxed);
}

} // namespace liberafx::godot_adapter
