#ifndef LIBERAFX_GPU_WORK_H
#define LIBERAFX_GPU_WORK_H

/* LIBERA FX C interface: the GPU work of a frame as a plain list (docs/design/shared-plugin-code.md). Core decides what runs, in which
   order, on which buffers and with which constants. The engine has one executor: it makes the buffers and records the dispatches. It knows
   no feature. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

typedef uint64_t LiberaGpuWorkHandle;

#define LIBERA_GPU_WORK_UNBOUND UINT32_MAX

/* The shader modules (Core/Shared/Shaders). A kernel, a resource and a constant are named by their index in the module's *.shader.json, which
   the engine's shader manifest repeats. Numbers are only ever added at the end. */
enum { LIBERA_GPU_WORK_MODULE_PARTICLE_SORT = 0 };

/* A structured buffer. external is the index of a buffer the engine has, or UNBOUND: then the executor makes it. What it held before
   the list does not matter (unless clear asks for zeros), so the executor may keep it for the next list: owner, module and slot name it, and a list has only one such
   buffer for each of these names. A kept buffer may be larger than count. With dataSize it gets its contents again for every list. */
typedef struct LiberaGpuWorkResource {
    uint32_t external;
    uint32_t stride, count;
    uint32_t module, slot;         /* the module and its resource that it is made for */
    uint32_t dataOffset, dataSize; /* its first contents, in data; size 0: none */
    uint32_t clear;                /* 1: zeros at the start of every list */
    uint32_t owner;                /* the input that it belongs to (LiberaGpuWorkSort.owner) */
    uint32_t kind;                 /* 0: a buffer. 1 is kept for a texture. An executor refuses what it does not know */
} LiberaGpuWorkResource;

/* The dispatches run in the order of the list, and each may read what the ones before it wrote. Those with the same stage and step never
   read what another of them writes, so an executor may put the same step of several owners together. */
typedef struct LiberaGpuWorkDispatch {
    uint32_t module, kernel;
    uint32_t stage, step;
    uint32_t bindings;                 /* the first in the list's bindings; one for each resource of the module, UNBOUND when the kernel does not read it */
    uint32_t constants, constantsSize; /* in data: as in the module, a vector and an array at 16 bytes */
    uint32_t groups[3];
    /* A resource of the list with the three group counts at this byte, written on the GPU before, or UNBOUND. groups is the full number then
       and right by itself, only more work. An executor that has no indirect dispatch refuses the list: it says so and records nothing. */
    uint32_t indirect, indirectOffset;
} LiberaGpuWorkDispatch;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkList {
    uint32_t structSize;
    uint32_t resourceCount, bindingCount, dispatchCount;
    uint64_t dataSize;
    const LiberaGpuWorkResource* resources;
    const uint32_t* bindings;          /* indices of resources */
    const LiberaGpuWorkDispatch* dispatches;
    const uint8_t* data;
} LiberaGpuWorkList;

/* The draw order of one renderer's particles for one camera (#168, #226). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkSort {
    uint32_t structSize;
    uint32_t owner;                    /* the engine's number for this renderer and camera, once in a list */
    uint32_t particles, outputs;       /* external buffers: the particles, and the rows that the Render Graph wrote */
    uint32_t count;                    /* slots */
    uint32_t particleBase;             /* the first in its pool */
    uint32_t particleLayout;           /* 0, or the layout word of uploaded CPU particles */
    uint32_t outputStride, positionSlot;
    uint32_t mode, method, resolution; /* LiberaGpuRendererInfo.sortMode, sortMethod, sortResolution */
    uint32_t hasBox;                   /* boxCentre and boxExtent are the renderer's Fixed bounds; without them the sort is exact */
    float view[16];                    /* camera to effect space, row-major, columns Right, Up, Forward, Position */
    uint32_t order;                    /* out: the resource with (key, slot) for each rank; UNBOUND: nothing to sort, draw the slots as they are */
    double boxCentre[3], boxExtent[3];
    const uint32_t* plan;              /* NULL; tests: the 528 words of libera_gpu_particle_sort_plan to use */
} LiberaGpuWorkSort;

/* Everything that the engine asks for in one call. Zero the record first, so that parts added later stay empty. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkInputs {
    uint32_t structSize;
    uint32_t sortCount;
    LiberaGpuWorkSort* sorts;
} LiberaGpuWorkInputs;

/* A maker of lists. It keeps its memory, so a frame like the one before allocates nothing. Use one handle from one thread at a time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_create(LiberaGpuWorkHandle* outWork);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_release(LiberaGpuWorkHandle work);
/* One list for all inputs. It is valid until the next call with this handle. After an error the list is empty. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_make(LiberaGpuWorkHandle work,
    const LiberaGpuWorkInputs* inputs, LiberaGpuWorkList* outList);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_GPU_WORK_H */
