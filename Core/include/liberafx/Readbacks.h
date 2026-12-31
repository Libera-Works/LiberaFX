#ifndef LIBERAFX_READBACKS_H
#define LIBERAFX_READBACKS_H

/* LIBERA FX C interface: what the CPU reads back from the graphics card (docs/design/foundation-2.md section 2.2). Core writes a read-back into a
   work list, with a tag (LiberaGpuWorkReadback). You copy the buffer when you run the list, and some frames later give the bytes with the tag:

     libera_effect_world_give(world, tag, bytes, size);

   That is all that an engine does for any of them. Core knows what the bytes are. */

#include "liberafx/Base.h"
#include "liberafx/Gpu.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

/* What a read-back brought. Any thread, at any later time, once for each tag of a list that you ran or gave up. bytes NULL, or fewer than the
   list asked for: the copy was lost. world 0: the lists of hosts that no effect world advances. INVALID_ARGUMENT: nobody waits for the tag any
   more, which is no error: its effect may be gone. INVALID_HANDLE: the world is gone, as good.
   An engine whose lists have work of several worlds makes all its sources with world 0: tags are only unique within one world. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_give(LiberaEffectWorldHandle world, uint32_t tag,
    const void* bytes, uint64_t size);

/* ---- What the CPU reads of a GPU particle system or a fluid ----
   One source for each entry of the package below, in each instance. Core decides when it is wanted, records it, reads what came back and hands it to
   the host. You create it with the system, place it, put it into your lists (source in LiberaGpuWorkFieldReduce, FieldGather, PointSet, and the two
   fluids), publish once a frame and release it with the system.
   Releasing the world loses what is on its way, and its sources (and LiberaReadback) ask for nothing any more: make them anew for the next world.
   When the host is released, or goes back to its pool, its sources add nothing to a list any more.
   Threads: create, place and publish: the host's. Lists: the thread that makes them. The others: any. A handle may not be used after its release. */

typedef struct LiberaGpuSource* LiberaGpuSourceHandle;

enum {
    LIBERA_GPU_SOURCE_POINTS = 0,        /* the coarse cells of a program or a Fluid 3D as points of a World Field: its field source */
    LIBERA_GPU_SOURCE_FLUID_GRID = 1,    /* the coarse grid of a fluid with tags */
    LIBERA_GPU_SOURCE_PARTICLE_GRID = 2, /* entry of libera_gpu_payload_particle_field */
    LIBERA_GPU_SOURCE_POINT_SET = 3      /* entry of libera_gpu_payload_point_set_publish, or of libera_gpu_payload_fluid3d_events */
};
enum { LIBERA_GPU_SOURCE_OF_PROGRAM = 0, LIBERA_GPU_SOURCE_OF_FLUID2D = 1, LIBERA_GPU_SOURCE_OF_FLUID3D = 2 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuSourceInput {
    uint32_t structSize;
    uint32_t kind;                /* LIBERA_GPU_SOURCE_... */
    LiberaGpuPayloadHandle payload; /* read only by the call */
    uint32_t owner;               /* LIBERA_GPU_SOURCE_OF_... */
    uint32_t index;               /* of the program or fluid in the payload */
    uint32_t entry;               /* PARTICLE_GRID, POINT_SET; else 0 */
    uint32_t reserved;
    uint8_t containerId[16];      /* the scope: zeros and instance 0 for the effect itself */
    uint64_t instanceId;
} LiberaGpuSourceInput;

/* world: the one that advances the host, or 0 (see above). INVALID_ARGUMENT: the payload has no such entry. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_source_create(LiberaEffectWorldHandle world, LiberaSpawnableHostHandle host,
    const LiberaGpuSourceInput* input, LiberaGpuSourceHandle* outSource);
/* The next publish of its host takes it out. */
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_gpu_source_release(LiberaGpuSourceHandle source);
/* Simulation or domain space to effect world (row-major, for column vectors), before a publish whenever it has moved. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_source_place(LiberaGpuSourceHandle source, const double matrix[16]);
/* The system begins anew: what is on its way is dropped, and a Point Set is empty before its next points. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_source_forget(LiberaGpuSourceHandle source);
/* Once a frame, after the advance and the places, before the lists of its steps. The first failure of a source; the others are handed over. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_publish_gpu_sources(LiberaSpawnableHostHandle host);

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuSourceState {
    uint32_t structSize;
    uint32_t readers;             /* LIBERA_FLUID_READ_BY_*: who read it in the last advance */
    uint32_t grid;                /* of a fluid whose grid stays on the graphics card: its id (LiberaWorldFieldFluidGrid), 0 before the first publish */
    uint32_t deliveries, pending; /* what arrived so far, and what is on its way */
} LiberaGpuSourceState;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_source_state(LiberaGpuSourceHandle source, LiberaGpuSourceState* outState);
/* Whether a read-back was lost since the last call: `lost` of libera_gpu_work_fluid2d_needs_step. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_source_take_lost(LiberaGpuSourceHandle source, uint32_t* outLost);
/* Tests: the speed of the fastest cell of the fluid's grid that came last, m/s. */
LIBERA_INTEROP_API float LIBERA_INTEROP_CALL libera_gpu_source_fastest(LiberaGpuSourceHandle source);

/* ---- A read-back of your own, of a buffer of one size: the rows of decals and engine lights, for which you make the objects ----
   At most three are on their way, and nothing waits. Any thread. */

typedef struct LiberaReadback* LiberaReadbackHandle;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_readback_create(LiberaEffectWorldHandle world, uint64_t bytes, LiberaReadbackHandle* outReadback);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_readback_release(LiberaReadbackHandle readback);
/* Once a frame, wanted (1) or not (0). *outTag: copy the buffer now and give the bytes with this tag, or 0: not this frame. stamp: 16 numbers that come
   back with the bytes (a matrix, a time), or NULL. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_readback_ask(LiberaReadbackHandle readback, uint32_t wanted, const double* stamp, uint32_t* outTag);
/* What is on its way is dropped. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_readback_forget(LiberaReadbackHandle readback);
/* The youngest bytes, once: *outFresh = 1. capacity: of bytes, at least the size of the read-back. latency: in calls of ask. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_readback_consume(LiberaReadbackHandle readback, void* bytes, uint64_t capacity,
    double stamp[16], uint32_t* outLatency, uint32_t* outFresh);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_READBACKS_H */
