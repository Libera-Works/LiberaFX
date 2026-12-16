// #151 part 3: lanes for one CPU Particle system (LbCpuParticleParallel.h).
#include "LbCpuParticleParallel.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace liberafx::cpu_particle_parallel {
namespace detail {
inline thread_local Lanes tlsLanes{};

// The process-wide pool used when the host gave no scheduler. Created on first use and never destroyed: its threads
// wait on the queue for the life of the process (joining them from a static destructor could deadlock a library
// unload).
class Pool final {
public:
    static auto instance() noexcept -> Pool*
    {
        static Pool* pool = [] () -> Pool* {
            try { return new Pool(); }
            catch (...) { return nullptr; }
        }();
        return pool;
    }
    // Starts threads up to `wanted` (at most kLbMaxLanes - 1); returns how many exist.
    auto ensure(std::uint32_t wanted) noexcept -> std::uint32_t
    {
        auto lock = std::lock_guard<std::mutex>(mutex_);
        wanted = std::min(wanted, kLbMaxLanes - 1);
        try
        {
            while (started_ < wanted)
            {
                std::thread([this] { work(); }).detach();
                ++started_;
            }
        }
        catch (...)
        {
        }
        return started_;
    }
    auto enqueue(Job job, void* data) noexcept -> bool
    {
        {
            auto lock = std::lock_guard<std::mutex>(mutex_);
            if (started_ == 0) return false;
            try { queue_.emplace_back(job, data); }
            catch (...) { return false; }
        }
        wake_.notify_one();
        return true;
    }
    static auto enqueueThunk(void* context, Job job, void* data) noexcept -> bool
    {
        return static_cast<Pool*>(context)->enqueue(job, data);
    }

private:
    void work() noexcept
    {
        for (;;)
        {
            auto item = std::pair<Job, void*>{};
            {
                auto lock = std::unique_lock<std::mutex>(mutex_);
                wake_.wait(lock, [&] { return !queue_.empty(); });
                item = queue_.front();
                queue_.pop_front();
            }
            item.first(item.second);
        }
    }
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::pair<Job, void*>> queue_;
    std::uint32_t started_ = 0;
};

struct Batch final {
    Task task = nullptr;
    void* context = nullptr;
    std::uint32_t count = 0;
    std::atomic<std::uint32_t> next{0};
    std::mutex mutex;
    std::condition_variable done;
    std::uint32_t helpers = 0; // enqueued helpers that have not finished
    void drain() noexcept
    {
        for (auto index = next.fetch_add(1, std::memory_order_relaxed); index < count;
             index = next.fetch_add(1, std::memory_order_relaxed))
            task(context, index);
    }
    static void helper(void* data) noexcept
    {
        auto& batch = *static_cast<Batch*>(data);
        batch.drain();
        auto lock = std::lock_guard<std::mutex>(batch.mutex);
        if (--batch.helpers == 0) batch.done.notify_all();
    }
};
} // namespace detail

auto currentLanes() noexcept -> const Lanes& { return detail::tlsLanes; }

LaneScope::LaneScope(const Lanes& lanes) noexcept : saved_(detail::tlsLanes) { detail::tlsLanes = lanes; }
LaneScope::~LaneScope() { detail::tlsLanes = saved_; }

auto resolveLanes(std::uint32_t requested) noexcept -> std::uint32_t
{
    if (requested != 0) return std::min(requested, kLbMaxLanes);
    const auto hardware = std::max(1u, std::thread::hardware_concurrency());
    return std::min(hardware, 8u);
}

void run(const Lanes& lanes, std::uint32_t count, Task task, void* context) noexcept
{
    if (count == 0) return;
    auto helpers = std::min(lanes.count, count);
    helpers = helpers == 0 ? 0 : helpers - 1;
    auto scheduler = lanes.scheduler;
    if (helpers != 0 && scheduler.enqueue == nullptr)
    {
        auto* pool = detail::Pool::instance();
        helpers = pool ? std::min(helpers, pool->ensure(helpers)) : 0;
        scheduler = {detail::Pool::enqueueThunk, pool};
    }
    if (helpers == 0)
    {
        for (auto index = 0u; index < count; ++index) task(context, index);
        return;
    }
    auto batch = detail::Batch{};
    batch.task = task;
    batch.context = context;
    batch.count = count;
    batch.helpers = helpers;
    for (auto helper = 0u; helper < helpers; ++helper)
    {
        if (!scheduler.enqueue(scheduler.context, detail::Batch::helper, &batch))
        {
            // Refused: that lane is not used. Account for it as finished.
            auto lock = std::lock_guard<std::mutex>(batch.mutex);
            --batch.helpers;
        }
    }
    batch.drain();
    auto lock = std::unique_lock<std::mutex>(batch.mutex);
    batch.done.wait(lock, [&] { return batch.helpers == 0; });
}
} // namespace liberafx::cpu_particle_parallel
