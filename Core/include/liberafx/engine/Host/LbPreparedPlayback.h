#pragma once
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"

namespace liberafx::host
{
struct PreparedHostDeleter
{
    std::shared_ptr<SpawnableHostPool> pool;
    SpawnableHostLease lease{};
    void operator()(SpawnableHost *value) const noexcept
    {
        if (pool)
        {
            pool->release(lease);
        }
        else
        {
            delete value;
        }
    }
};
using PlaybackHost = std::unique_ptr<SpawnableHost, PreparedHostDeleter>;

// #153: what one cache holds, summed over its pools.
struct PreparedPlaybackStats final {
    std::size_t pools = 0, hosts = 0, active = 0, available = 0, preparing = 0, growths = 0, exhausted = 0;
    std::uint64_t reservedBytes = 0, memoryBudgetBytes = 0;
    std::size_t trimmed = 0, peakHosts = 0, peakActive = 0; // summed over pools
};

// The pools of one effect. They belong to the loaded effect: the engine's asset holds them beside its plan, and they go with it, or when it gets
// another package. All who hold the same plan hold the same pools. A play holds only the pool of its host, until it gives the host back.
class LIBERA_RUNTIME_CORE_API PreparedPools final
{
    friend class PreparedPlaybackCache;
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit PreparedPools(std::shared_ptr<const EffectPlan> plan);

  public:
    ~PreparedPools();
    PreparedPools(const PreparedPools &) = delete;
    PreparedPools &operator=(const PreparedPools &) = delete;
    // Those that somebody holds for this plan, or new ones without a pool. Null without a plan or without memory. Any thread.
    static std::shared_ptr<PreparedPools> of(const std::shared_ptr<const EffectPlan> &plan) noexcept;
};

// The game's pools: what they may hold together, their threads and their totals. It owns none of them (PreparedPools), and has no limit for their
// number: only the memory budget. Owner thread only.
class LIBERA_RUNTIME_CORE_API PreparedPlaybackCache final
{
    struct Impl;
    std::unique_ptr<Impl> impl_;

  public:
    PreparedPlaybackCache();
    ~PreparedPlaybackCache();
    PreparedPlaybackCache(const PreparedPlaybackCache &) = delete;
    PreparedPlaybackCache &operator=(const PreparedPlaybackCache &) = delete;
    Result prepare(const std::shared_ptr<PreparedPools> &, const SpawnableHostPoolOptions &) noexcept;
    // The sentence for the user about a prepare that the memory budget refused, once until clear(); else nullptr.
    const char *takeRefusal() noexcept;
    // NotReady: no prepared host is free (none was prepared, or the pools are full, #647); play on an ordinary host.
    Result acquire(const std::shared_ptr<PreparedPools> &, const SpawnableHostPoolOptions &, PlaybackHost &out) noexcept;
    // Capacity/preparation workers describe reservation, not playback semantics.
    // An engine loader may prepare once for subsequently created players.
    Result acquireCompatible(const std::shared_ptr<PreparedPools> &, const SpawnableHostOptions &, PlaybackHost &out,
                             const CustomNodeDescriptor *registry = nullptr, std::size_t registryCount = 0) noexcept;
    // Takes the pools of this cache from every effect; hosts in use keep theirs.
    void clear() noexcept;
    // #153: limits for pools prepared from now on. maximumCapacity/growthChunk 0 keep each request's own values;
    // memoryBudgetBytes (0 = none) is one budget all pools of this cache share, existing ones included.
    void setLimits(std::size_t maximumCapacity, std::size_t growthChunk, std::uint64_t memoryBudgetBytes) noexcept;
    PreparedPlaybackStats stats() const noexcept;
    // #153: frees idle hosts in every pool down to `keep` each (0 = each pool's starting capacity). Hosts in use stay.
    // For a loading screen or a level change; the pools grow again when needed.
    Result trim(std::size_t keep = 0) noexcept;
    // #153: automatic shrinking (off by default, 0): pools prepared from now on and existing ones free their grown
    // hosts after `seconds` with no more than their starting capacity in use. update() does the check: call it once
    // a frame (cheap when there is nothing to do).
    void setIdleTrimSeconds(double seconds) noexcept;
    // #259: the game's threads for pools prepared from now on (SpawnableHostPoolOptions::threads): their parallel
    // preparation, background growth and the freeing of trimmed hosts. Unset (the default), all on the owner thread.
    void setThreads(const Threads &threads) noexcept;
    Result update() noexcept;
    // #153: the platform profile's limits for a tier: preparedHostPool = the most hosts one pool grows to,
    // preparedPoolMemoryMiB = the budget all pools share. Keys the profile does not set mean no limit.
    void applyProfile(const profile::RuntimeProfile &profile, HostQualityTier tier) noexcept;
};
} // namespace liberafx::host
