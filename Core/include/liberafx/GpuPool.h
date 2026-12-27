#ifndef LIBERAFX_GPU_POOL_H
#define LIBERAFX_GPU_POOL_H

/* LIBERA FX C interface: where the particles of GPU systems live (docs/design/gpu-children.md 8.3). Systems of the same program share a
   pool, a list of chunks: buffers that never move and never grow. Core decides chunk, slot, growth, hold time and release. The engine
   makes, clears and frees the buffers of a chunk. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

typedef uint64_t LiberaGpuPoolsHandle;

#define LIBERA_GPU_POOL_NONE UINT32_MAX

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuPoolPacket {
    const void* data;
    uint64_t size;                     /* bytes */
} LiberaGpuPoolPacket;

/* What the systems of one pool have in common; take compares all of it, and keeps a copy. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuPoolProgram {
    uint32_t structSize;
    uint32_t capacity;                 /* particles of a system */
    uint32_t customWords;              /* of custom data, of a system */
    uint32_t registerWords;            /* of a particle */
    const LiberaGpuPoolPacket* packets; /* everything else that must be equal: the kernels, and what the engine tells programs apart by */
    uint32_t packetCount;
} LiberaGpuPoolProgram;

typedef struct LiberaGpuPoolSlot {
    uint32_t pool, chunk;              /* numbers to index the engine's own arrays with; a freed one is given out again. chunk NONE: no pool
                                          takes such a system, it needs buffers of its own */
    uint32_t slot;                     /* its particles begin at slot * capacity */
    uint32_t slots;                    /* of the chunk */
    uint32_t newChunk;                 /* 1: the engine makes the buffers of the chunk, all zero. 0: it clears the slot, which has the particles
                                          of its last system */
} LiberaGpuPoolSlot;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuPoolTotals {
    uint32_t structSize;
    uint32_t waiting;                  /* 1: an empty chunk waits, so that trim has something to do sooner or later */
    uint64_t pools, chunks, slots, usedSlots;
    uint64_t bytes, usedBytes;         /* of particles and custom data */
    uint64_t allocations;              /* chunks made since the start */
} LiberaGpuPoolTotals;

/* Use one handle from one thread at a time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_create(LiberaGpuPoolsHandle* outPools);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_release(LiberaGpuPoolsHandle pools);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_take(LiberaGpuPoolsHandle pools, const LiberaGpuPoolProgram* program,
    LiberaGpuPoolSlot* outSlot);
/* The engine could not make the buffers of the new chunk: as if it had not been asked for. Right after take; without newChunk nothing. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_drop(LiberaGpuPoolsHandle pools, const LiberaGpuPoolSlot* slot);
/* now: seconds of any clock that does not go back. LIBERA_INVALID_ARGUMENT: the slot was free already. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_give_back(LiberaGpuPoolsHandle pools, const LiberaGpuPoolSlot* slot,
    double now);
/* The chunks that were empty for `hold` seconds (negative: the usual time, 0: all). The engine frees their buffers before it calls take
   again. The array is valid until the next call with this handle. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_trim(LiberaGpuPoolsHandle pools, double now, double hold,
    const uint32_t** outChunks, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_totals(LiberaGpuPoolsHandle pools, LiberaGpuPoolTotals* outTotals);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_GPU_POOL_H */
