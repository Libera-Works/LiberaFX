#pragma once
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

// The most pools one cache holds: one for each package with the same settings.
inline constexpr std::size_t kLbMaxPreparedPools = 64;

// Engine-world-owned, bounded loading cache. Compare the actual package bytes,
// not a filename, asset address or collision-prone hash. Changed assets get a
// new preparation; existing leases retain the matching old pool until returned.
class LIBERA_RUNTIME_CORE_API PreparedPlaybackCache final
{
    struct Impl;
    std::unique_ptr<Impl> impl_;

  public:
    PreparedPlaybackCache();
    ~PreparedPlaybackCache();
    PreparedPlaybackCache(const PreparedPlaybackCache &) = delete;
    PreparedPlaybackCache &operator=(const PreparedPlaybackCache &) = delete;
    Result prepare(const std::uint8_t *, std::size_t, const SpawnableHostPoolOptions &) noexcept;
    // The sentence for the user about a prepare that was refused for a limit, each limit once until clear(); else nullptr.
    const char *takeRefusal() noexcept;
    // NotReady: no prepared host is free (none was prepared, or the pools are full, #647); play on an ordinary host.
    Result acquire(const std::uint8_t *, std::size_t, const SpawnableHostPoolOptions &, PlaybackHost &out) noexcept;
    // Capacity/preparation workers describe reservation, not playback semantics.
    // An engine loader may prepare once for subsequently created players.
    Result acquireCompatible(const std::uint8_t *, std::size_t, const SpawnableHostOptions &, PlaybackHost &out,
                             const CustomNodeDescriptor *registry = nullptr, std::size_t registryCount = 0) noexcept;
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
