#pragma once
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include <atomic>

namespace liberafx {
// #153: a pool starts small and grows in chunks while every host is in use, up to maximumCapacity and the memory
// budget. One effect per bullet is a normal workflow, so the count is not known in advance.
inline constexpr std::size_t kLbDefaultPreparedHosts = 16;
inline constexpr std::size_t kLbDefaultMaximumPreparedHosts = 1024;
inline constexpr std::size_t kLbMaxPreparedHosts = 65536;
inline constexpr std::size_t kLbMaxPreparationWorkers = 16;

struct SpawnableHostLease final {
    std::uint32_t slot = UINT32_MAX;
    std::uint64_t generation = 0;
};
// A memory budget several pools share: a prepared playback cache's, from the platform profile's
// preparedPoolMemoryMiB. Pools of one cache run on its owner thread; the counter is atomic only for safety.
struct SpawnableHostPoolBudget final {
    std::uint64_t limitBytes = 0; // 0 = no budget
    std::atomic<std::uint64_t> reservedBytes{0};
};
struct SpawnableHostPoolOptions final {
    // Hosts prepared when the pool is created (1 to kLbMaxPreparedHosts).
    std::size_t capacity = kLbDefaultPreparedHosts;
    // The most lanes preparation uses, the caller included (1 to kLbMaxPreparationWorkers); the lanes come from `threads`.
    std::size_t preparationWorkers = 4;
    // #259: the game's threads (Core starts none). threads.parallelFor prepares hosts in parallel; threads.background
    // runs growth and the freeing of trimmed hosts off the owner thread. Unset, both happen on the owner thread
    // (growth then in the acquire that finds no host free). Not part of host compatibility.
    Threads threads{};
    // The most hosts the pool grows to. A value below capacity means capacity: the pool never grows.
    std::size_t maximumCapacity = kLbDefaultMaximumPreparedHosts;
    // Hosts added per growth step; 0 = capacity. Never one at a time unless this is 1.
    std::size_t growthChunk = 0;
    // Estimated bytes all prepared hosts may hold (SpawnableHost::reservedBytes, summed); 0 = no budget.
    // Preparation and growth stop at it; the package the hosts share is not counted.
    std::size_t memoryBudgetBytes = 0;
    // Shared with other pools (not part of host compatibility); both budgets apply when both are set.
    std::shared_ptr<SpawnableHostPoolBudget> sharedBudget;
    SpawnableHostOptions host;
    const CustomNodeDescriptor *registry = nullptr;
    std::size_t registryCount = 0;
};
struct SpawnableHostPoolStats final {
    std::size_t capacity = 0, active = 0, available = 0, preparationWorkers = 0;
    std::size_t maximumCapacity = 0;
    std::size_t growths = 0;    // growth steps taken (background or on acquire)
    std::size_t exhausted = 0;  // acquires refused: maximumCapacity or the memory budget was reached
    std::size_t preparing = 0;  // hosts a background growth step is preparing now
    std::uint64_t bytesPerHost = 0;      // estimate of one host at rest, measured at preparation
    std::uint64_t reservedBytes = 0;     // estimate of every prepared host (idle hosts re-measured on return)
    std::uint64_t memoryBudgetBytes = 0; // 0 = no budget
    std::size_t trimmed = 0;     // hosts freed by trim and trimIfIdle so far
    std::size_t peakHosts = 0;   // the most hosts prepared at once: a good starting capacity for this effect
    std::size_t peakActive = 0;  // the most hosts in use at once
};
// Prepares complete Core instances and their memory before gameplay. The pool starts with `capacity` hosts. An
// acquire that leaves fewer than a quarter of a chunk free starts preparing the next chunk as a background job on the
// game's threads (options.threads.background, when every used project callback allows parallel preparation;
// otherwise on the next acquire that finds no host free, on the owner thread). An acquire with no free host waits for that chunk. Past maximumCapacity or the memory
// budget, acquire returns InsufficientWork and counts it in `exhausted`. Release resets state while retaining
// programs, buffers and queues. Host pointers are valid only for the current lease. Owner-thread operations;
// preparation hands quiescent worker-built instances to that owner. Hierarchies and Core procedural mesh emitters
// are prepared recursively. Used project callbacks require explicit reusable policies; worker execution and
// parallel preparation are independent opt-ins. Engine objects stay outside.
class LIBERA_RUNTIME_CORE_API SpawnableHostPool final {
public:
    static Result create(const SpawnablePackage& package, const SpawnableHostPoolOptions& options,
        std::unique_ptr<SpawnableHostPool>& out) noexcept;
    static Result create(std::shared_ptr<const host::EffectPlan> plan, const SpawnableHostPoolOptions& options,
        std::unique_ptr<SpawnableHostPool>& out) noexcept;
    ~SpawnableHostPool();
    SpawnableHostPool(const SpawnableHostPool&) = delete;
    SpawnableHostPool& operator=(const SpawnableHostPool&) = delete;
    Result acquire(SpawnableHostLease& lease, SpawnableHost*& host) noexcept;
    Result lookup(const SpawnableHostLease& lease, SpawnableHost*& host) const noexcept;
    // Discards this playback's events and inputs; does not emit lifecycle signals.
    // Busy leaves the lease checked out. Failed resets quarantine the slot.
    Result release(const SpawnableHostLease& lease) noexcept;
    // Prepares hosts now (owner thread, blocking) until `count` exist, within maximumCapacity and the budget: for
    // a loading screen that knows the peak. InsufficientWork when the limits stop it first (hosts made so far stay).
    Result reserve(std::size_t count) noexcept;
    // #153: frees idle hosts until at most max(keep, hosts in use) stay prepared; keep 0 = the pool's starting
    // capacity. Hosts in use are never touched, and the pool can grow again afterwards. The freed hosts are destroyed
    // on a background thread, so this does not stall the owner thread. Call it at a loading screen or level change.
    Result trim(std::size_t keep = 0) noexcept;
    // #153 automatic shrinking: trim() down to the starting capacity when no more than that many hosts have been in
    // use for idleSeconds (steady clock). Nothing happens for idleSeconds <= 0. Cheap when there is nothing to do.
    Result trimIfIdle(double idleSeconds) noexcept;
    SpawnableHostPoolStats stats() const noexcept;
private:
    struct Impl;
    explicit SpawnableHostPool(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};
}
