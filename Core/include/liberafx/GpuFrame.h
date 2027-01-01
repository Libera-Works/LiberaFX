#ifndef LIBERAFX_GPU_FRAME_H
#define LIBERAFX_GPU_FRAME_H

/* LIBERA FX C interface: what the GPU systems of an effect do in a frame (docs/design/foundation-2.md section 2.2, step F2). You make a system for
   each GPU program and fluid of an instance. After an advance Core writes one frame: the steps in the order in which they run, each with its
   finished values, and what drawing needs. Nothing in it is a question to you, and nothing of it goes back into Core:

     libera_gpu_frames_begin(frames);
     libera_spawnable_host_add_gpu_frame(host, frames, &input, message, sizeof message);     each host that advanced
     libera_gpu_frames_end(frames);
     libera_gpu_frames_take(frames, &frame);                                                  the thread that makes your lists
     ... read it in place ...
     libera_gpu_frames_give(frames, frame, frame->number);

   Threads. Systems, begin, add and end: the thread of the hosts. take and give: any thread. A frame that you took is yours, and Core does not touch
   it until you give it back; the next one is made meanwhile in other memory. Frames come in the order in which they were made, and each one has to
   run: the births of a frame that you leave out are lost.

   A host that goes back to its pool forgets its systems: release them, and make new ones when it plays again. */

#include "liberafx/Base.h"
#include "liberafx/Gpu.h"
#include "liberafx/GpuWork.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

/* ---- A GPU particle program or a fluid of one instance ---- */

typedef struct LiberaGpuSystem* LiberaGpuSystemHandle;
typedef struct LiberaEffectMemory* LiberaEffectMemoryHandle;

enum { LIBERA_GPU_SYSTEM_PARTICLES = 0, LIBERA_GPU_SYSTEM_FLUID2D = 1, LIBERA_GPU_SYSTEM_FLUID3D = 2 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuSystemInput {
    uint32_t structSize;
    uint32_t kind;                /* LIBERA_GPU_SYSTEM_... */
    LiberaGpuPayloadHandle payload; /* of libera_spawnable_host_gpu_payload, for the scope below. The system keeps what it needs of it: you may
                                       release the handle */
    uint32_t index;               /* of the program or fluid in the payload */
    uint32_t reserved;
    uint8_t containerId[16];      /* the scope: zeros and instance 0 for the effect itself */
    uint64_t instanceId;
    uint64_t user;                /* any number of yours; it comes back in LiberaGpuFrameSystem */
} LiberaGpuSystemInput;

/* Before you make its buffers. INSUFFICIENT_WORK: there is no room for it, and message says why: the GPU systems, fluids and procedural resources of an
   effect may hold 512 MiB together. What you released counts no longer. The message is another one when the computer has no memory left
   (OUT_OF_MEMORY, or INSUFFICIENT_WORK, too). INVALID_HANDLE: the instance is over already, as one that began and ended within one advance is; its
   end is among the events of the host. INVALID_ARGUMENT, too: the payload is that of another scope or effect. effect: its name for the message
   (UTF-8), or NULL. message: NULL, or messageCapacity bytes for a text that ends with 0. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_system_create(LiberaSpawnableHostHandle host, const LiberaGpuSystemInput* input,
    const char* effect, LiberaGpuSystemHandle* outSystem, char* message, uint64_t messageCapacity);
/* With the instance. The next frame is without it. */
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_gpu_system_release(LiberaGpuSystemHandle system);
/* The same 512 MiB for what is no GPU system: a fluid, a procedural resource. bytes: without the pixels of textures. resource: 0, or a number for
   something that several scopes of the effect show; it counts once. INSUFFICIENT_WORK: there is no room for it, and message says why, as above.
   Release the share with the thing; it may outlive the host. The thread of the host. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_memory_take(LiberaSpawnableHostHandle host, uint64_t bytes, uint64_t resource,
    const char* effect, LiberaEffectMemoryHandle* outShare, char* message, uint64_t messageCapacity);
/* What one fluid of a payload needs, for an engine that does not give this fluid to Core as a GPU system (a system counts by itself). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_memory_take_fluid(LiberaSpawnableHostHandle host, LiberaGpuPayloadHandle payload,
    uint32_t kind, uint32_t index, const char* effect, LiberaEffectMemoryHandle* outShare, char* message, uint64_t messageCapacity);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_effect_memory_release(LiberaEffectMemoryHandle share);
/* The graphics memory that the GPU systems of a scope need, as the limit counts it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_bytes(LiberaGpuPayloadHandle payload, uint64_t* outBytes);

/* ---- The frame ---- */

/* An instance that has GPU systems: what a Render Graph reads beside the particles (LiberaGpuWorkGraph). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuFrameScope {
    uint8_t containerId[16];
    uint64_t instanceId;
    uint32_t views, viewCount;    /* one for each camera of the input, in its order; without cameras one */
    float finishTime, finishProgress;
    float clock[5];               /* LiberaScopeClock without the age */
    float time;                   /* its age */
    float blend;                  /* draw between the copy (LIBERA_GPU_FRAME_COPY) and the particles, 0 to 1; negative: draw the particles */
    uint32_t qualityTier;         /* tier + 1; 0: not given */
    uint32_t over;                /* 1: the instance is gone: release its systems. They have no steps, and their matrices are identity */
    uint32_t reserved;
} LiberaGpuFrameScope;

enum {
    LIBERA_GPU_FRAME_STOPPED = 1, /* its quality tier stops it: it has no steps and shows nothing */
    LIBERA_GPU_FRAME_CLEAR = 2    /* since this frame: before the steps, clear its particles and their events, or start the fluid anew when it steps again */
};
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuFrameSystem {
    uint64_t user;                /* of LiberaGpuSystemInput */
    uint32_t kind, scope;         /* LIBERA_GPU_SYSTEM_..., index in scopes */
    uint32_t flags;               /* LIBERA_GPU_FRAME_STOPPED, CLEAR */
    uint32_t stepCount;           /* in this frame */
    uint32_t topologies, topologyCount; /* one for each topology draw of the program, in its order */
    float time;                   /* of its particles after the frame, for a Render Graph */
    float draw[16];               /* its Draw Matrix: simulation space, or the space of the fluid, to effect space; row-major, for column vectors */
    uint32_t reserved;
} LiberaGpuFrameSystem;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuFrameTopology {
    float pointsToEffect[12];     /* 3 x 4 row-major: the points of the ribbon to effect space */
    float width, tint[4];
} LiberaGpuFrameTopology;

enum {
    LIBERA_GPU_FRAME_LAST = 1,    /* the last step of its system in this frame: read back after this one only */
    LIBERA_GPU_FRAME_COPY = 2,    /* copy the particles before it: LiberaGpuFrameScope.blend */
    LIBERA_GPU_FRAME_SNAPSHOT = 4 /* before the first step of its round, record the Point Sets that this system publishes */
};
/* The steps are in the order in which they run. All of a round are for the same time. In each round the fluids come first, by their step order, then
   the particles; there the systems of a round do not wait for each other. */
typedef struct LiberaGpuFrameStep {
    uint32_t system;              /* index in systems */
    uint32_t round;
    uint32_t flags;               /* LIBERA_GPU_FRAME_LAST, COPY, SNAPSHOT */
    uint32_t constraintTotal;     /* `spawnTotal` of the constraints and of Surface Edges, after this step's births */
    uint32_t worldFields;         /* first in words. Steps of one system with the same number have the same words: upload them once */
    uint32_t worldFieldWords;     /* 0: it reads no World Fields */
    uint32_t worldFieldUpload;    /* only so many change: the graphics card writes those behind them. A new buffer takes all */
    uint32_t mappings;            /* first in mappings: 35 rows of four. The first 16 are zeros for you to fill in: the scene depth of each
                                     texture slot, which only you have (libera_gpu_frame_depth). A fluid has none */
    LiberaGpuWorkStepValues values; /* for LiberaGpuWorkStep: only particleBase is yours. A fluid: deltaTime, time and
                                     worldFieldWords, and emitterSeed for LiberaGpuWorkFluid3D.seed. worldFieldWords is the size of the buffer,
                                     with the places of the fluid grids */
} LiberaGpuFrameStep;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuFrameView {
    float view[16];               /* camera to effect space: columns Right, Up, Forward, Position; row-major */
    float projection[4];
} LiberaGpuFrameView;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuFrame {
    uint32_t structSize;
    uint32_t scopeCount, systemCount, stepCount, topologyCount, viewCount;
    uint64_t wordCount, mappingCount;
    uint64_t number;              /* counts the frames */
    const LiberaGpuFrameScope* scopes;
    const LiberaGpuFrameSystem* systems;
    const LiberaGpuFrameStep* steps;
    const LiberaGpuFrameTopology* topologies;
    const LiberaGpuFrameView* views;
    uint32_t* words;              /* you may write into both while the frame is yours */
    float* mappings;
} LiberaGpuFrame;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuFrameCamera {
    double cameraToWorld[16];     /* host space, row-major: columns Right, Up, Forward, Position. Its scale does not matter */
    double projection[4];         /* 0 perspective or 1 orthographic; the vertical angle in radians or the height; width / height; near. Host units */
} LiberaGpuFrameCamera;

enum { LIBERA_GPU_FRAME_MOST_CAMERAS = 1024 };
typedef struct LiberaGpuFrameInput {
    uint32_t structSize;
    uint32_t cameraCount;         /* at most LIBERA_GPU_FRAME_MOST_CAMERAS */
    const LiberaGpuFrameCamera* cameras; /* may be NULL when there are none */
    uint32_t onlyDraw;            /* 1: nothing steps, what waits for a step waits on */
    uint32_t reserved;            /* 0 */
} LiberaGpuFrameInput;

typedef struct LiberaGpuFrames* LiberaGpuFramesHandle;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_frames_create(LiberaGpuFramesHandle* outFrames);
/* The thread of the hosts. At any time: a frame that somebody has taken stays as it is until it is given back, and the last give frees the memory.
   After this call the handle is good for nothing but these gives; no thread may call take any more. What nobody has taken is dropped. A frame that
   is never given back keeps its memory until the process ends, so a program that is unloaded with frames out loses at most eight frames, and a
   thread that still reads one reads no freed memory. */
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_gpu_frames_release(LiberaGpuFramesHandle frames);
/* BUSY: eight frames wait or are taken; take and give. NOT_READY: the frame before has no end yet; call end. In both cases no system has moved. After
   BUSY the next frame makes up for the time, but not for the steps of a fixed step, which the host records for one advance only. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_frames_begin(LiberaGpuFramesHandle frames);
/* After the advance of the host, and before you publish its GPU sources: it places those of the particle systems (libera_gpu_source_place). A
   failure leaves nothing of the host in the frame, and its systems and sources as they were before; message says which system it was. The frame goes
   on without that host: other hosts may follow, and end has to follow in any case. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_add_gpu_frame(LiberaSpawnableHostHandle host, LiberaGpuFramesHandle frames,
    const LiberaGpuFrameInput* input, char* message, uint64_t messageCapacity);
/* For each begin that was OK, also when no host could be added. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_frames_end(LiberaGpuFramesHandle frames);
/* The oldest frame that nobody took. NOT_READY and NULL: there is none. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_frames_take(LiberaGpuFramesHandle frames, const LiberaGpuFrame** outFrame);
/* Once for each take. number: frame->number, read while the frame is yours; keep it if your give may come late or twice, because the same memory gets
   the next frames. INVALID_ARGUMENT: nobody has this frame with this number, and nothing happens. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_frames_give(LiberaGpuFramesHandle frames, const LiberaGpuFrame* frame, uint64_t number);

/* One camera as a scope has it, for an engine that knows its cameras only while it draws. Any thread. basis NULL: effect space. effectOrigin: three
   numbers in effect space (libera_spawnable_host_get_origin), or NULL. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_frame_view(const LiberaCoordinateBasis* basis, const double* effectOrigin,
    const LiberaGpuFrameCamera* camera, LiberaGpuFrameView* outView);
/* The picture of the scene depth: the distance along Forward in host units, row 0 at the top. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuFrameDepth {
    double worldToView[16];   /* host world to Right, Up, Forward of its camera, row-major, for column vectors */
    double projection[2];     /* the first two numbers on the diagonal of the projection that it was drawn with; the sign does not matter */
    uint32_t orthographic;    /* 1: without perspective */
    uint32_t width;           /* in texels */
} LiberaGpuFrameDepth;
/* The four rows of a texture slot that shows it, for LiberaGpuFrameStep.mappings (row slot * 4). draw: LiberaGpuFrameSystem.draw.
   INVALID_ARGUMENT: that is no picture, and the rows are zeros, with which nothing collides. Any thread. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_frame_depth(const LiberaCoordinateBasis* basis, const double* effectOrigin,
    const float* draw, const LiberaGpuFrameDepth* picture, float* outRows);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_GPU_FRAME_H */
