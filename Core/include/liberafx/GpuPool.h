#ifndef LIBERAFX_GPU_POOL_H
#define LIBERAFX_GPU_POOL_H

/* LIBERA FX C interface: where the particles of GPU systems live, and which systems step together, and how many particles are born in a step
   (docs/design/gpu-children.md 8.2, 8.3, 8.5). Systems of the same program share a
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
typedef struct LiberaGpuPoolProgram {
    uint32_t structSize;
    uint32_t capacity;                 /* particles of a system */
    uint32_t customWords;              /* of custom data, of a system */
    uint32_t registerWords;            /* of a particle */
    const LiberaGpuPoolPacket* packets; /* everything else that must be equal: the kernels, and what the engine tells programs apart by */
    uint32_t packetCount;
    uint32_t particleLayout;           /* LiberaGpuProgramInfo.particleLayout */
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

/* What one system does with its particles in this frame: a step, or what reads or writes them between steps (a copy before a step, a mix after
   it). Report only what can be put off until the plan runs; a system whose step is needed at once is not reported at all. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuStepEntry {
    uint64_t system;                   /* any number that only this system has */
    uint64_t textures[4];              /* numbers of what its four texture slots show now; a batch binds one set of them */
    uint32_t step;                     /* 1: a step, 0: something else */
    uint32_t fallback;                 /* LIBERA_GPU_BATCH_FALLBACK_*; other than none it steps alone */
    uint32_t pool, chunk, slot;        /* its place; chunk NONE: it steps alone */
    uint32_t reserved;
} LiberaGpuStepEntry;

typedef struct LiberaGpuStepRun {
    uint32_t first, count;             /* of outOrder */
    uint32_t batch;                    /* 1: steps of several systems of one chunk, by slot; 0: count is 1 */
} LiberaGpuStepRun;

/* The births of one system, step by step (docs/design/gpu-children.md 8.5). The engine keeps the record with the system and does not read it.
   All zero: a system that has not stepped. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuSpawnClock {
    uint64_t state[4];
} LiberaGpuSpawnClock;

typedef struct LiberaGpuSpawnStep {
    uint32_t start, count;             /* the slots of the step's births, round the ring of `capacity` */
    uint32_t bornBefore;               /* births before this step, modulo 2^32: the spawnTotal of a step in GpuWork.h */
    uint32_t frame;                    /* steps before this one */
    uint32_t constraintTotal;          /* the spawnTotal of a LiberaGpuWorkConstraint after this step */
} LiberaGpuSpawnStep;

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
/* Who steps together, and in what order (docs/design/gpu-children.md 8.2). entries: in the order in which it happens. outOrder: the indices of
   the entries, in the order to run them. Both arrays are valid until the next plan of this handle. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_plan_steps(LiberaGpuPoolsHandle pools, const LiberaGpuStepEntry* entries,
    uint32_t count, const LiberaGpuStepRun** outRuns, uint32_t* outRunCount, const uint32_t** outOrder);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_totals(LiberaGpuPoolsHandle pools, LiberaGpuPoolTotals* outTotals);

/* Whether the step of a frame in which the system's time moved by `moved` seconds runs: 1 or 0. One that does not leaves all that waits for it:
   the burst, Event Points and their snapshot. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_gpu_spawn_clock_runs(const LiberaGpuSpawnClock* clock, double moved);
/* Births at the next step beside those of the rate, up to the capacity. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_spawn_clock_add_burst(LiberaGpuSpawnClock* inOutClock, uint32_t count, uint32_t capacity);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_spawn_clock_clear_burst(LiberaGpuSpawnClock* inOutClock);
/* seconds: the part of the step in which the system emits. LIBERA_INVALID_ARGUMENT, and nothing has moved: capacity is 0, or the rate or the
   seconds are negative or give no number. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_spawn_clock_step(LiberaGpuSpawnClock* inOutClock, uint32_t capacity, double rate,
    double seconds, LiberaGpuSpawnStep* outStep);
/* A step whose births the engine gives. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_spawn_clock_place(LiberaGpuSpawnClock* inOutClock, uint32_t capacity, uint32_t start,
    uint32_t count, LiberaGpuSpawnStep* outStep);
/* The quality tier stops the system: the engine clears its particles. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_spawn_clock_stop(LiberaGpuSpawnClock* inOutClock);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_GPU_POOL_H */
