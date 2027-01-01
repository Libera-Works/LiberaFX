// #139 prepared playback and effect world options through the C ABI (liberafx/Playback.h).
#include "LbInteropThreads.h"
#include "LbInteropInternal.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbPreparedPlayback.h"
#include "liberafx/LiberaFX.h"

namespace liberafx::interop_detail {
namespace interop_playback_detail {

struct NativePreparedCache final {
    std::thread::id owner = std::this_thread::get_id();
    std::unique_ptr<host::PreparedPlaybackCache> cache = std::make_unique<host::PreparedPlaybackCache>();
};
std::unordered_map<LiberaPreparedCacheHandle, NativePreparedCache> preparedCaches;

auto ownedCache(LiberaPreparedCacheHandle handle, NativePreparedCache*& out) -> LiberaResult
{
    const auto found = preparedCaches.find(handle);
    if (found == preparedCaches.end()) return LIBERA_INVALID_HANDLE;
    if (found->second.owner != std::this_thread::get_id()) return LIBERA_BUSY;
    out = &found->second;
    return LIBERA_OK;
}

auto hostOptions(const LiberaSpawnableHostOptions* configuration, SpawnableHostOptions& options,
    host::ProjectNodeRegistry& registry) -> LiberaResult
{
    const auto converted = toHostOptions(configuration, options);
    if (converted != LIBERA_OK) return converted;
    registry = customNodeRegistry();
    if (registry.policyCount && !registry.policies) return LIBERA_INVALID_ARGUMENT;
    options.customNodePolicies.assign(registry.policies, registry.policies + registry.policyCount);
    return LIBERA_OK;
}

auto poolOptions(uint32_t capacity, uint32_t workers, const LiberaSpawnableHostOptions* configuration,
    SpawnableHostPoolOptions& options) -> LiberaResult
{
    auto registry = host::ProjectNodeRegistry{};
    const auto converted = hostOptions(configuration, options.host, registry);
    if (converted != LIBERA_OK) return converted;
    if (capacity) options.capacity = capacity;
    if (workers) options.preparationWorkers = workers;
    options.registry = registry.descriptors;
    options.registryCount = registry.count;
    return LIBERA_OK;
}

auto adopt(host::PlaybackHost playback, LiberaSpawnableHostHandle* outHost) -> LiberaResult
{
    if (!nextHandle) return LIBERA_INSUFFICIENT_WORK;
    reserveSpawnableHostHandles();
    auto owner = NativeSpawnableHost{};
    owner.ownerThread = std::this_thread::get_id();
    owner.prepared = std::move(playback);
    owner.get()->setGlobalSender(nextHandle); // #290
    const auto handle = nextHandle++;
    spawnableHosts.emplace(handle, std::move(owner));
    *outHost = handle;
    return LIBERA_OK;
}

auto validBytes(const uint8_t* bytes, uint64_t byteCount) -> bool
{
    return bytes && byteCount && byteCount <= std::numeric_limits<std::size_t>::max();
}

} // namespace interop_playback_detail
using namespace interop_playback_detail;

} // namespace liberafx::interop_detail

using namespace liberafx::interop_detail;

// LbInteropEffectWorld.cpp, LbInteropRuntimeProfile.cpp
auto createEffectWorld(const liberafx::EffectWorldOptions& options, LiberaEffectWorldHandle* outWorld) -> LiberaResult;
auto useRuntimeProfile(liberafx::host::PreparedPlaybackCache& cache, LiberaRuntimeProfileHandle profile, std::uint8_t tier) -> LiberaResult;
auto effectWorldStats(LiberaEffectWorldHandle world, liberafx::EffectWorldStats& out) -> LiberaResult;

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_create(LiberaPreparedCacheHandle* outCache)
{
    if (!outCache) return LIBERA_INVALID_ARGUMENT;
    *outCache = 0;
    return guarded([&]() -> LiberaResult {
        if (!nextHandle) return LIBERA_INSUFFICIENT_WORK;
        const auto handle = nextHandle++;
        preparedCaches.emplace(handle, NativePreparedCache{});
        *outCache = handle;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_release(LiberaPreparedCacheHandle cache)
{
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        const auto found = ownedCache(cache, owner);
        if (found != LIBERA_OK) return found;
        preparedCaches.erase(cache);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_set_threads(LiberaPreparedCacheHandle cache,
    const LiberaThreads* threads)
{
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        auto result = ownedCache(cache, owner);
        if (result != LIBERA_OK) return result;
        auto converted = liberafx::Threads{};
        result = toThreads(threads, converted);
        if (result != LIBERA_OK) return result;
        owner->cache->setThreads(converted);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_prepare(LiberaPreparedCacheHandle cache, const uint8_t* bytes,
    uint64_t byteCount, uint32_t capacity, uint32_t preparationWorkers, const LiberaSpawnableHostOptions* host)
{
    if (!validBytes(bytes, byteCount)) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        auto result = ownedCache(cache, owner);
        if (result != LIBERA_OK) return result;
        auto options = liberafx::SpawnableHostPoolOptions{};
        result = poolOptions(capacity, preparationWorkers, host, options);
        if (result != LIBERA_OK) return result;
        return toLiberaResult(owner->cache->prepare(bytes, static_cast<std::size_t>(byteCount), options));
    });
}

const char* LIBERA_INTEROP_CALL libera_prepared_cache_take_refusal(LiberaPreparedCacheHandle cache)
{
    const char* text = nullptr;
    static_cast<void>(guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        const auto result = ownedCache(cache, owner);
        if (result == LIBERA_OK) text = owner->cache->takeRefusal();
        return result;
    }));
    return text;
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_acquire(LiberaPreparedCacheHandle cache, const uint8_t* bytes,
    uint64_t byteCount, uint32_t capacity, uint32_t preparationWorkers, const LiberaSpawnableHostOptions* host,
    LiberaSpawnableHostHandle* outHost)
{
    if (!outHost) return LIBERA_INVALID_ARGUMENT;
    *outHost = 0;
    if (!validBytes(bytes, byteCount)) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        auto result = ownedCache(cache, owner);
        if (result != LIBERA_OK) return result;
        auto options = liberafx::SpawnableHostPoolOptions{};
        result = poolOptions(capacity, preparationWorkers, host, options);
        if (result != LIBERA_OK) return result;
        auto playback = liberafx::host::PlaybackHost{};
        const auto acquired = owner->cache->acquire(bytes, static_cast<std::size_t>(byteCount), options, playback);
        if (acquired != liberafx::Result::Ok) return toLiberaResult(acquired);
        return adopt(std::move(playback), outHost);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_acquire_compatible(LiberaPreparedCacheHandle cache,
    const uint8_t* bytes, uint64_t byteCount, const LiberaSpawnableHostOptions* host, LiberaSpawnableHostHandle* outHost)
{
    if (!outHost) return LIBERA_INVALID_ARGUMENT;
    *outHost = 0;
    if (!validBytes(bytes, byteCount)) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        auto result = ownedCache(cache, owner);
        if (result != LIBERA_OK) return result;
        auto options = liberafx::SpawnableHostOptions{};
        auto registry = liberafx::host::ProjectNodeRegistry{};
        result = hostOptions(host, options, registry);
        if (result != LIBERA_OK) return result;
        auto playback = liberafx::host::PlaybackHost{};
        const auto acquired = owner->cache->acquireCompatible(bytes, static_cast<std::size_t>(byteCount), options,
            playback, registry.descriptors, registry.count);
        if (acquired != liberafx::Result::Ok) return toLiberaResult(acquired);
        return adopt(std::move(playback), outHost);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_clear(LiberaPreparedCacheHandle cache)
{
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        const auto result = ownedCache(cache, owner);
        if (result != LIBERA_OK) return result;
        owner->cache->clear();
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_set_limits(LiberaPreparedCacheHandle cache,
    uint32_t maximumCapacity, uint32_t growthChunk, uint64_t memoryBudgetBytes)
{
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        const auto result = ownedCache(cache, owner);
        if (result != LIBERA_OK) return result;
        owner->cache->setLimits(maximumCapacity, growthChunk, memoryBudgetBytes);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_stats(LiberaPreparedCacheHandle cache,
    LiberaPreparedCacheStats* outStats)
{
    if (!outStats || outStats->structSize < sizeof(LiberaPreparedCacheStats)) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        const auto result = ownedCache(cache, owner);
        if (result != LIBERA_OK) return result;
        const auto stats = owner->cache->stats();
        *outStats = {};
        outStats->structSize = sizeof(LiberaPreparedCacheStats);
        outStats->pools = static_cast<uint32_t>(stats.pools);
        outStats->hosts = stats.hosts;
        outStats->active = stats.active;
        outStats->available = stats.available;
        outStats->preparing = stats.preparing;
        outStats->growths = stats.growths;
        outStats->exhausted = stats.exhausted;
        outStats->reservedBytes = stats.reservedBytes;
        outStats->memoryBudgetBytes = stats.memoryBudgetBytes;
        outStats->trimmed = stats.trimmed;
        outStats->peakHosts = stats.peakHosts;
        outStats->peakActive = stats.peakActive;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_trim(LiberaPreparedCacheHandle cache, uint32_t keep)
{
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        const auto result = ownedCache(cache, owner);
        if (result != LIBERA_OK) return result;
        return toLiberaResult(owner->cache->trim(keep));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_set_idle_trim(LiberaPreparedCacheHandle cache, double seconds)
{
    if (!(seconds == seconds)) return LIBERA_INVALID_ARGUMENT; // NaN
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        const auto result = ownedCache(cache, owner);
        if (result != LIBERA_OK) return result;
        owner->cache->setIdleTrimSeconds(seconds);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_use_profile(LiberaPreparedCacheHandle cache,
    LiberaRuntimeProfileHandle profile, uint8_t tier)
{
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        const auto result = ownedCache(cache, owner);
        return result != LIBERA_OK ? result : useRuntimeProfile(*owner->cache, profile, tier);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_update(LiberaPreparedCacheHandle cache)
{
    return guarded([&]() -> LiberaResult {
        auto* owner = static_cast<NativePreparedCache*>(nullptr);
        const auto result = ownedCache(cache, owner);
        if (result != LIBERA_OK) return result;
        return toLiberaResult(owner->cache->update());
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_create_ex(const LiberaEffectWorldOptions* configuration,
    LiberaEffectWorldHandle* outWorld)
{
    if (!outWorld) return LIBERA_INVALID_ARGUMENT;
    *outWorld = 0;
    auto options = liberafx::EffectWorldOptions{};
    if (configuration) {
        const auto& c = *configuration;
        if (c.structSize < sizeof(LiberaEffectWorldOptions) || c.minimumParallelWorkSet > 1 ||
            c.minimumParallelWork > std::numeric_limits<std::size_t>::max())
            return LIBERA_INVALID_ARGUMENT;
        if (c.maximumEffects) options.maximumEffects = c.maximumEffects;
        const auto threads = toThreads(c.lanes, c.parallelFor, c.parallelForUser, c.workerThreads, options.threads);
        if (threads != LIBERA_OK) return threads;
        if (c.minimumParallelWorkSet) options.minimumParallelWork = static_cast<std::size_t>(c.minimumParallelWork);
    }
    return createEffectWorld(options, outWorld);
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_stats(LiberaEffectWorldHandle world,
    LiberaEffectWorldStats* outStats)
{
    if (!outStats || outStats->structSize < sizeof(LiberaEffectWorldStats)) return LIBERA_INVALID_ARGUMENT;
    auto stats = liberafx::EffectWorldStats{};
    const auto result = effectWorldStats(world, stats);
    if (result != LIBERA_OK) return result;
    outStats->reserved = 0;
    outStats->maximumEffects = stats.maximumEffects;
    outStats->workers = stats.workers;
    outStats->lastEffects = stats.lastEffects;
    outStats->lastExecutingLanes = stats.lastExecutingLanes;
    outStats->lastParallelEffects = stats.lastParallelEffects;
    outStats->lastBigEffects = stats.lastBigEffects;
    outStats->lastOwnerEffects = stats.lastOwnerEffects;
    return LIBERA_OK;
}

} // extern "C"
