// #151 part 3: lanes for one CPU Particle system (LbCpuParticleParallel.h).
#include "LbCpuParticleParallel.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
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
    void drain() noexcept
    {
        for (auto index = next.fetch_add(1, std::memory_order_relaxed); index < count;
             index = next.fetch_add(1, std::memory_order_relaxed))
            task(context, index);
    }
};

// A helper job's ticket. The job data is (generation, slot index), not a pointer into the caller's stack, so a job
// that starts after its caller has already finished every task (and withdrawn the ticket) touches nothing but this
// static table. The caller waits only for helpers that really started: a scheduler whose workers are all busy (or
// waiting on this very caller) cannot block the step.
inline constexpr std::uint32_t kLbTicketSlots = 256;
inline constexpr std::uintptr_t kLbFree = 0, kLbReserved = 1, kLbPending = 2, kLbRunning = 3, kLbFinished = 4;
struct Ticket final {
    std::atomic<std::uintptr_t> state{0}; // generation << 3 | phase
    Batch* batch = nullptr;
};
inline Ticket gTickets[kLbTicketSlots];
inline std::atomic<std::uintptr_t> gGeneration{1};
inline std::atomic<std::uint32_t> gTicketCursor{0};

inline auto packState(std::uintptr_t generation, std::uintptr_t phase) noexcept -> std::uintptr_t { return generation << 3 | phase; }
// Job data: generation and slot (8 bits).
inline auto packData(std::uintptr_t generation, std::uint32_t slot) noexcept -> void*
{
    return reinterpret_cast<void*>(generation << 8 | slot);
}

inline auto reserveTicket(Batch& batch, std::uint32_t& slot, std::uintptr_t& generation) noexcept -> bool
{
    for (auto attempt = 0u; attempt < kLbTicketSlots; ++attempt)
    {
        slot = gTicketCursor.fetch_add(1, std::memory_order_relaxed) % kLbTicketSlots;
        auto& ticket = gTickets[slot];
        auto state = ticket.state.load(std::memory_order_acquire);
        if ((state & 7u) != kLbFree) continue;
        // Generations fit in the job data with the 8-bit slot, and in the state with the 3-bit phase.
        generation = gGeneration.fetch_add(1, std::memory_order_relaxed) & (~std::uintptr_t{} >> 8);
        if (!ticket.state.compare_exchange_strong(state, packState(generation, kLbReserved), std::memory_order_acq_rel)) continue;
        ticket.batch = &batch;
        ticket.state.store(packState(generation, kLbPending), std::memory_order_release);
        return true;
    }
    return false;
}

inline void helper(void* data) noexcept
{
    const auto value = reinterpret_cast<std::uintptr_t>(data);
    auto& ticket = gTickets[value & 0xffu];
    const auto generation = value >> 8;
    auto expected = packState(generation, kLbPending);
    // Withdrawn (or a stale job): nothing to do.
    if (!ticket.state.compare_exchange_strong(expected, packState(generation, kLbRunning), std::memory_order_acq_rel)) return;
    ticket.batch->drain();
    ticket.state.store(packState(generation, kLbFinished), std::memory_order_release);
}

// After the caller has run out of tasks: withdraw a helper that has not started, or wait for one that has.
inline void releaseTicket(std::uint32_t slot, std::uintptr_t generation) noexcept
{
    auto& ticket = gTickets[slot];
    auto expected = packState(generation, kLbPending);
    if (!ticket.state.compare_exchange_strong(expected, packState(generation, kLbFree), std::memory_order_acq_rel))
    {
        while (ticket.state.load(std::memory_order_acquire) != packState(generation, kLbFinished)) std::this_thread::yield();
        ticket.state.store(packState(generation, kLbFree), std::memory_order_release);
    }
}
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
    std::uint32_t slots[kLbMaxLanes];
    std::uintptr_t generations[kLbMaxLanes];
    auto issued = 0u;
    for (auto helper = 0u; helper < helpers && helper < kLbMaxLanes; ++helper)
    {
        if (!detail::reserveTicket(batch, slots[issued], generations[issued])) break;
        if (!scheduler.enqueue(scheduler.context, detail::helper, detail::packData(generations[issued], slots[issued])))
        {
            // Refused: that lane is not used.
            detail::gTickets[slots[issued]].state.store(detail::kLbFree, std::memory_order_release);
            continue;
        }
        ++issued;
    }
    batch.drain();
    for (auto index = 0u; index < issued; ++index) detail::releaseTicket(slots[index], generations[index]);
}
} // namespace liberafx::cpu_particle_parallel
