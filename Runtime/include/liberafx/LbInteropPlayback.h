#ifndef LIBERAFX_INTEROP_PLAYBACK_H
#define LIBERAFX_INTEROP_PLAYBACK_H

/* #139 prepared playback and the shared simulation world through the C ABI: the C view of
   liberafx/host/LbPreparedPlayback.h (PreparedPlaybackCache) and EffectWorldOptions (liberafx/LbEffectWorld.h). */

#include "liberafx/LbInteropCustomNodes.h"

#ifdef __cplusplus
extern "C" {
#endif

/* An engine-world-owned loading cache keyed by the package bytes themselves (not a name or hash). Prepare a package
   once while loading; later acquires take a ready host from its pool without allocating. Changed bytes get a new
   preparation; hosts already acquired keep the old pool until released. Owner thread only. */
typedef uint64_t LiberaPreparedCacheHandle;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_create(LiberaPreparedCacheHandle* outCache);
/* Hosts already acquired stay valid: each keeps its own pool until released. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_release(LiberaPreparedCacheHandle cache);
/* capacity 0 = 16 hosts prepared now, preparationWorkers 0 = 4 (bounded, including the caller); host NULL =
   defaults. #153: the pool grows in chunks while every host is in use, up to libera_prepared_cache_set_limits'
   maximum (default 1024) and memory budget; past them acquire returns INSUFFICIENT_WORK. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_prepare(LiberaPreparedCacheHandle cache,
    const uint8_t* bytes, uint64_t byteCount, uint32_t capacity, uint32_t preparationWorkers,
    const LiberaSpawnableHostOptions* host);
/* A host from the pool prepared with exactly these settings (prepared now if missing). Release it with
   libera_spawnable_host_release: that returns it to the pool. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_acquire(LiberaPreparedCacheHandle cache,
    const uint8_t* bytes, uint64_t byteCount, uint32_t capacity, uint32_t preparationWorkers,
    const LiberaSpawnableHostOptions* host, LiberaSpawnableHostHandle* outHost);
/* A host from any pool prepared for these bytes with the same host options (capacity and workers do not matter).
   INSUFFICIENT_WORK when every such pool is in use, NOT_READY when none was prepared: create a plain host then. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_acquire_compatible(
    LiberaPreparedCacheHandle cache, const uint8_t* bytes, uint64_t byteCount, const LiberaSpawnableHostOptions* host,
    LiberaSpawnableHostHandle* outHost);
/* Drops pools no acquired host uses. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_clear(LiberaPreparedCacheHandle cache);

/* #153: limits for pools prepared after this call. maximumCapacity and growthChunk 0 keep the defaults (1024; a chunk
   = the capacity asked for). memoryBudgetBytes is one budget all of this cache's pools share (0 = none): set it from
   the platform profile's preparedPoolMemoryMiB. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_set_limits(LiberaPreparedCacheHandle cache,
    uint32_t maximumCapacity, uint32_t growthChunk, uint64_t memoryBudgetBytes);

/* #153: summed over the cache's pools. hosts = prepared hosts (in use + idle); bytes are estimates and leave out the
   packages the hosts share. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaPreparedCacheStats {
    uint32_t structSize, pools;
    uint64_t hosts, active, available, preparing, growths, exhausted, reservedBytes, memoryBudgetBytes;
    uint64_t trimmed;     /* hosts freed by trim and automatic shrinking so far */
    uint64_t peakHosts;   /* the most hosts prepared at once (summed over pools): a good starting capacity */
    uint64_t peakActive;  /* the most hosts in use at once (summed over pools) */
} LiberaPreparedCacheStats;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_stats(LiberaPreparedCacheHandle cache,
    LiberaPreparedCacheStats* outStats);

/* #153: frees idle prepared hosts of every pool down to `keep` each (0 = each pool's starting capacity). Hosts in use
   are never touched and the pools grow again when needed. The memory is returned on a background thread. Call it at a
   loading screen or a level change. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_trim(LiberaPreparedCacheHandle cache,
    uint32_t keep);
/* #153: automatic shrinking, off by default (seconds <= 0): a pool frees its grown hosts once no more than its
   starting capacity has been in use for `seconds`. The platform profile's preparedPoolIdleTrimSeconds sets it too.
   libera_prepared_cache_update does the check: call it once a frame (cheap when there is nothing to do). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_set_idle_trim(LiberaPreparedCacheHandle cache,
    double seconds);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_update(LiberaPreparedCacheHandle cache);

/* An engine job system for libera_effect_world_create_ex. Return 1 when the job was accepted (it must run exactly
   once, on any thread, before the world's advance returns: Core waits for it), 0 when it was not and never will be
   (Core then runs it itself). enqueue is called during libera_effect_world_advance with the library lock held: it
   must only hand the job over and must not call into the library. */
typedef void(LIBERA_INTEROP_CALL* LiberaJob)(void* data);
typedef uint32_t(LIBERA_INTEROP_CALL* LiberaEnqueueJob)(void* context, LiberaJob job, void* data);

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaEffectWorldOptions {
    uint32_t structSize;
    uint32_t maximumEffects;        /* 0 = 1024 */
    uint32_t workers;               /* total lanes including the caller; 0 = 4 */
    uint32_t minimumParallelWorkSet;/* 1: use minimumParallelWork (0 forces jobs); 0: the default 2048 */
    uint64_t minimumParallelWork;
    LiberaEnqueueJob enqueue;       /* NULL: Core's own workers */
    void* enqueueContext;
} LiberaEffectWorldOptions;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaEffectWorldStats {
    uint32_t structSize, reserved;
    uint64_t maximumEffects, workers, lastEffects, lastExecutingLanes;
} LiberaEffectWorldStats;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_create_ex(
    const LiberaEffectWorldOptions* options, LiberaEffectWorldHandle* outWorld);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_stats(LiberaEffectWorldHandle world,
    LiberaEffectWorldStats* outStats);

#ifdef __cplusplus
}
#endif

#endif
