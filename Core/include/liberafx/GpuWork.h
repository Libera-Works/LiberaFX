#ifndef LIBERAFX_GPU_WORK_H
#define LIBERAFX_GPU_WORK_H

/* LIBERA FX C interface: the GPU work of a frame as a plain list (docs/design/shared-plugin-code.md). Core decides what runs, in which
   order, on which buffers and with which constants. The engine has one executor: it makes the buffers and records the dispatches. It knows
   no feature. */

#include "liberafx/Base.h"
#include "liberafx/Fields.h"
#include "liberafx/Readbacks.h"
#include "liberafx/renderer/Draw.h"
#include "liberafx/renderer/Procedural.h"
#include "liberafx/renderer/Ribbon.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

typedef uint64_t LiberaGpuWorkHandle;

#define LIBERA_GPU_WORK_UNBOUND UINT32_MAX

/* The shader modules (Core/Shared/Shaders). A kernel, a resource and a constant are named by their index in the module's *.shader.json, which
   the engine's shader manifest repeats. Numbers are only ever added at the end. */
enum {
    LIBERA_GPU_WORK_MODULE_PARTICLE_SORT = 0, LIBERA_GPU_WORK_MODULE_INSTANCE_PARAMETERS = 1,
    LIBERA_GPU_WORK_MODULE_SPRITE_INSTANCES = 2, LIBERA_GPU_WORK_MODULE_MODEL_INSTANCES = 3,
    LIBERA_GPU_WORK_MODULE_RENDER_GRAPH = 4, LIBERA_GPU_WORK_MODULE_RENDER_GRAPH_BATCH = 5,
    LIBERA_GPU_WORK_MODULE_POINT_SET_PARTICLES = 6, LIBERA_GPU_WORK_MODULE_POINT_SET_TOPOLOGY = 7,
    LIBERA_GPU_WORK_MODULE_POINT_SET_INSTALL = 8,
    LIBERA_GPU_WORK_MODULE_DRAW_BOX = 9, LIBERA_GPU_WORK_MODULE_STRIP_BOX = 10,
    LIBERA_GPU_WORK_MODULE_CONSTRAINT = 11, LIBERA_GPU_WORK_MODULE_FIELD_REDUCE = 12, LIBERA_GPU_WORK_MODULE_FIELD_GATHER = 13,
    LIBERA_GPU_WORK_MODULE_TOPOLOGY = 14, LIBERA_GPU_WORK_MODULE_TOPOLOGY_CUSTOM = 15, LIBERA_GPU_WORK_MODULE_TOPOLOGY_INTERPOLATE = 16,
    LIBERA_GPU_WORK_MODULE_TOPOLOGY_RENDER = 17, LIBERA_GPU_WORK_MODULE_TOPOLOGY_SURFACE = 18,
    LIBERA_GPU_WORK_MODULE_METABALL = 19, LIBERA_GPU_WORK_MODULE_PARTICLE_BLEND = 20, LIBERA_GPU_WORK_MODULE_REACH = 21,
    LIBERA_GPU_WORK_MODULE_PARTICLES = 22, LIBERA_GPU_WORK_MODULE_FAKE_LIGHT_ROWS = 24,
    LIBERA_GPU_WORK_MODULE_TOPOLOGY_JOINED = 25,
    LIBERA_GPU_WORK_MODULE_MIRRORED_MODELS = 26,
    LIBERA_GPU_WORK_MODULE_MODEL_PLACES = 27,
    /* The fluids. */
    LIBERA_GPU_WORK_MODULE_FLUID3D = 32, LIBERA_GPU_WORK_MODULE_FLUID3D_SURFACE_EVENTS = 33, LIBERA_GPU_WORK_MODULE_FLUID3D_VOLUME_TEXTURE = 34,
    LIBERA_GPU_WORK_MODULE_FLUID2D = 35, LIBERA_GPU_WORK_MODULE_FLUID3D_LIGHT = 36,
    LIBERA_GPU_WORK_MODULE_PROCEDURAL = 37, LIBERA_GPU_WORK_MODULE_FLUID3D_LIGHT_POINTS = 38
};

/* A structured buffer. external is the index of a buffer the engine has, or UNBOUND: then the executor makes it. What it held before
   the list does not matter (unless clear asks for zeros), so the executor may keep it for the next list: owner, module, slot and number name it, and a list has only
   one such buffer for each of these names. A kept buffer may be larger than count. With dataSize it gets its contents again for every list. */
typedef struct LiberaGpuWorkResource {
    uint32_t external;
    uint32_t stride, count;
    uint32_t module, slot;         /* the module and its resource that it is made for */
    uint32_t dataOffset, dataSize; /* its first contents, in data; size 0: none */
    uint32_t clear;                /* 1: zeros once, before the first dispatch; an external resource too, whose stride and count then say how much */
    uint32_t owner;                /* the input that it belongs to (LiberaGpuWorkSort.owner) */
    uint32_t kind;                 /* 0: a buffer. 1: a texture, always external, mip 0, stride and count 0; the module says how it is used */
    uint32_t number;               /* counts the buffers of one owner, module and slot; 0 in all but the lists of `pooled` */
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

/* Dispatches that run rounds times: count of them from first on, all of a round before the next one. In round r a dispatch reads its
   constants r * constantsStride bytes further on (a multiple of 16; 0: the same ones). Between two rounds is always a barrier; step orders
   only within a round. The repeats are in ascending order and do not overlap, and none has an indirect dispatch. */
typedef struct LiberaGpuWorkRepeat {
    uint32_t first, count;
    uint32_t rounds, constantsStride;
} LiberaGpuWorkRepeat;

/* A copy for the CPU, which may arrive some frames later. It sees what the first `after` dispatches wrote and nothing after them. In
   ascending order; never strictly inside a Repeat, and at its end it means after all rounds. */
typedef struct LiberaGpuWorkReadback {
    uint32_t after, resource;
    uint32_t bytes;                    /* from its start; 0: the whole buffer */
    uint32_t tag;                      /* of whoever asked; the resource's owner says who */
} LiberaGpuWorkReadback;

/* An executor refuses the whole list, with a message, when it holds something that it does not know: a kind, a repeat, a read-back, a clear of
   an external resource. It never leaves it out silently. A list without dispatches may still have a clear or a read-back. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkList {
    uint32_t structSize;
    uint32_t resourceCount, bindingCount, dispatchCount;
    uint64_t dataSize;
    const LiberaGpuWorkResource* resources;
    const uint32_t* bindings;          /* indices of resources */
    const LiberaGpuWorkDispatch* dispatches;
    const uint8_t* data;
    uint32_t repeatCount, readbackCount;
    const LiberaGpuWorkRepeat* repeats;
    const LiberaGpuWorkReadback* readbacks;
} LiberaGpuWorkList;

/* The Render Graph of a renderer for one camera: a row of outputStride floats for every particle. All graphs come before all sorts. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkGraph {
    uint32_t structSize;
    uint32_t owner;                    /* the engine's number for this renderer and camera, once in a list */
    uint32_t particles, program;       /* external buffers: the particles, and the program (the words of the renderer's packet) */
    uint32_t segments, segmentOf;      /* external, both or UNBOUND: a batch of several effects' draws (#265). Then view, draw and the values
                                          of one effect are in the segments */
    uint32_t count;                    /* particles */
    uint32_t particleBase;             /* the first in its pool */
    uint32_t particleLayout;           /* which rows a particle has: LiberaGpuProgramInfo.particleLayout, or that of uploaded CPU particles */
    uint32_t outputStride, positionSlot;
    uint32_t registers;                /* of the program, for a particle: LiberaGpuRendererInfo.renderRegisters */
    uint32_t qualityTier;              /* tier + 1; 0: not given */
    float time, sizeScale, finishTime, finishProgress;
    float clock[5];                    /* #562: LiberaScopeClock without the age, which is time */
    float view[16], draw[16];          /* row-major: camera to effect space as in LiberaGpuWorkSort; simulation to effect space */
    float projection[4];
    uint32_t rows;                     /* out: the resource with the rows; UNBOUND: no particles, or the registers need more than 1 GiB */
} LiberaGpuWorkGraph;

/* Where a record names the rows of a Render Graph: LIBERA_GPU_WORK_ROWS_OF | the index in graphs, in place of an external buffer. */
#define LIBERA_GPU_WORK_ROWS_OF 0x80000000u

/* The draw order of one renderer's particles for one camera (#168, #226). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkSort {
    uint32_t structSize;
    uint32_t owner;                    /* the engine's number for this renderer and camera, once in a list */
    uint32_t particles, outputs;       /* external buffers: the particles, and the rows that the Render Graph wrote (or ROWS_OF) */
    uint32_t count;                    /* slots */
    uint32_t particleBase;             /* the first in its pool */
    uint32_t particleLayout;           /* which rows a particle has: LiberaGpuProgramInfo.particleLayout, or that of uploaded CPU particles */
    uint32_t outputStride, positionSlot;
    uint32_t mode, method, resolution; /* LiberaGpuRendererInfo.sortMode, sortMethod, sortResolution */
    uint32_t hasBox;                   /* boxCentre and boxExtent are the renderer's Fixed bounds; without them the sort is exact */
    float view[16];                    /* camera to effect space, row-major, columns Right, Up, Forward, Position */
    uint32_t order;                    /* out: the resource with (key, slot) for each rank; UNBOUND: nothing to sort, draw the slots as they are */
    double boxCentre[3], boxExtent[3];
    const uint32_t* plan;              /* NULL; tests: the 528 words of libera_gpu_particle_sort_plan to use */
} LiberaGpuWorkSort;

/* The instances of a sprite or model renderer for one camera, from the rows that its Render Graph wrote. They come after all sorts. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkInstances {
    uint32_t structSize;
    uint32_t owner;                    /* as in LiberaGpuWorkSort; the same number for the same renderer and camera */
    uint32_t model;                    /* 0: a sprite, 1: a model */
    uint32_t sort;                     /* the index in sorts of the sort whose order is drawn, or UNBOUND */
    uint32_t particles, outputs;       /* external buffers, as in LiberaGpuWorkSort */
    uint32_t instances;                /* external: four float4 for each instance are written here, three rows and the colour */
    uint32_t timeline;                 /* external, sprites: the records of its animation; UNBOUND: none */
    uint32_t count;                    /* particles */
    uint32_t particleBase, particleLayout, outputStride; /* as in LiberaGpuWorkSort */
    int32_t position, right, up, color; /* places in the output row; negative: the renderer does not have it */
    int32_t size;                      /* sprites */
    int32_t zAxis, scale;              /* models */
    uint32_t parts;                    /* instances of a particle; a model: 1 */
    uint32_t cpuSprite, frameBlend, animation; /* sprites, 0 or 1: uploaded CPU particles, part by part; blend the pictures; the timeline has records */
    uint32_t groups, groupsOffset;     /* external: three group counts at this byte that the GPU wrote before, or UNBOUND: every instance */
    float rows[24];                    /* effect to host, 3 x 4 row-major; then for models the inverse of its basis, for sprites the quad's axes */
    uint32_t channels, drawnSlots;     /* out, sprites: the resources with four float4 and one uint for each instance; else UNBOUND */
} LiberaGpuWorkInstances;

/* Where a draw of models was in the frame before. The engine keeps it, zero at first and after new tables, and does not read it. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkModelPlacesState {
    uint64_t frame;
    uint32_t started, follows, table, reserved;
    double origin[6];
} LiberaGpuWorkModelPlacesState;

/* Where each model of a draw was in the frame before, for motion vectors (#573). Ask for it only while a camera wants them, and never for a draw
   whose materials all blend. They come after all instances. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkModelPlaces {
    uint32_t structSize;
    uint32_t owner;                    /* as in LiberaGpuWorkInstances */
    uint32_t sort;                     /* as in LiberaGpuWorkInstances */
    uint32_t particles, instances;     /* external, as in LiberaGpuWorkInstances */
    uint32_t placeEntries;             /* external, CPU particles: a LiberaCpuParticlePlaceEntry for each; GPU particles: UNBOUND */
    uint32_t tables[2];                /* external: four uint4 for each entry. The draw keeps both; they have the same size */
    uint32_t places;                   /* external: three float4 for each instance are written here, the rows of its matrix in the frame before */
    uint32_t count, particleBase, particleLayout; /* as in LiberaGpuWorkInstances */
    uint32_t entries;                  /* in each table: no particle has a slot past them */
    uint32_t discontinuity;            /* 1: the draw was put somewhere else, or began again: nothing has moved in this frame */
    uint32_t groups, groupsOffset;     /* as in LiberaGpuWorkInstances */
    uint64_t frame;                    /* of the engine: one more for each */
    double origin[3];                  /* that the instances are relative to */
    LiberaGpuWorkModelPlacesState* state; /* in and out */
} LiberaGpuWorkModelPlaces;

/* The material parameters of every instance of a draw. They come after all instances. */
typedef struct LiberaGpuWorkParameters {
    uint32_t structSize;
    uint32_t owner;                    /* as in LiberaGpuWorkInstances */
    uint32_t sort, outputs;            /* as in LiberaGpuWorkInstances */
    uint32_t groups, groupsOffset;
    uint32_t blockCount;
    uint32_t channels;                 /* out: the resource with the draw's blocks, a float4 each, for every instance */
    const LiberaMaterialParameterBlock* blocks;
    LiberaMaterialParameterPass pass;  /* ordered is not read: sort says it */
} LiberaGpuWorkParameters;

/* The particles of a fixed-step effect between its last two steps (#250), into drawn. They come before all graphs. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkBlend {
    uint32_t structSize;
    uint32_t owner;
    uint32_t particles, previous, drawn; /* external: after the last step, before it, and the result. The last two start at the first particle */
    uint32_t capacity;
    uint32_t particleBase;             /* of particles: the first in its pool */
    uint32_t particleLayout;           /* of all three, as in LiberaGpuWorkSort */
    float alpha;                       /* 0: previous, 1: particles */
} LiberaGpuWorkBlend;

/* The fused surface of a renderer's particles, as a list of triangles. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkMetaballs {
    uint32_t structSize;
    uint32_t owner;
    uint32_t particles, outputs;       /* as in LiberaGpuWorkSort */
    uint32_t triangleTable;            /* external: libera_metaball_tri_table */
    uint32_t count;                    /* particles */
    uint32_t particleBase, particleLayout, outputStride; /* as in LiberaGpuWorkSort */
    uint32_t position, right, up, color; /* places in the output row */
    uint32_t shape;                    /* where the 14 floats of a shape start in it (renderSlots[4]); 0: all are balls */
    uint32_t maxGridResolution;        /* taken as 8 to 96 */
    uint32_t maxVertices;              /* 1 or more; the surface is cut off there */
    float isoLevel, voxelSize;
    float rows[12];                    /* effect to host, 3 x 4 row-major */
    uint32_t vertices, drawArgs;       /* out: 64 bytes a vertex; four words, the number of vertices first. UNBOUND: no particles */
} LiberaGpuWorkMetaballs;

/* The box that a draw really covers (#413), for libera_drawn_box_add: of instances, or of the strips of a ribbon. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkBox {
    uint32_t structSize;
    uint32_t owner;
    uint32_t instances;                /* external: four float4 each; UNBOUND: the strips in the next three */
    uint32_t points, segments, counters; /* external, strips */
    uint32_t count;                    /* instances, or the segments that the buffer holds */
    float halfWidth;                   /* strips: of one of width 1, in the box's space */
    float meshCentre[3], meshExtent[3]; /* instances: of the drawn shape */
    float toBox[12];                   /* 3 x 4 row-major: from the space of the instances or points to the box's */
    uint32_t words;                    /* out: the resource with the words to read back; UNBOUND: count is 0 */
} LiberaGpuWorkBox;

/* How far instances reach out of the box of their positions, and with outputs the longest World Offset (#375). */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkReach {
    uint32_t structSize;
    uint32_t owner;
    uint32_t instances;                /* external: four float4 each */
    uint32_t outputs;                  /* as in LiberaGpuWorkSort, or UNBOUND: no World Offset */
    uint32_t count;                    /* instances */
    uint32_t particles, outputStride, offsetSlot; /* of outputs */
    float unitsPerMetre;
    float boxMin[3], boxMax[3];        /* of the positions, in the space of the instances */
    float meshCentre[3], meshExtent[3];
    uint32_t words;                    /* out: two words to read back. The first is 0 when nothing was drawn, else the bits of the reach + 1; the
                                          second has the bits of the longest offset. UNBOUND: count is 0 */
} LiberaGpuWorkReach;

/* The models of a draw that mirror their mesh (#631). All instances of a draw have one front side, and only the GPU knows which ones are mirrored:
   until the first one is seen a list looks for it, and then they are moved to a second draw with the other front side. They come after all boxes and
   reaches, which want every instance. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkMirrored {
    uint32_t structSize;
    uint32_t owner;
    uint32_t instances;                /* external: four float4 each */
    uint32_t mirrored;                 /* external: as many for the second draw, zeros at first; UNBOUND: only look */
    uint32_t count;                    /* instances */
    uint32_t turn;                     /* looking: counts the lists of this draw from 0 on; most of them do not look */
    float firstRow;                    /* 1, or -1 when the second draw stands in a space that is mirrored along its x axis */
    uint32_t seen;                     /* out: one word to read back, 1 when a model is mirrored; UNBOUND: this list does not look */
} LiberaGpuWorkMirrored;

/* A Point Set source of the GPU (#140): the particles, or the points and segments of a topology, written into the source's region. region and
   scratch are zeros at first, live as long as the source and have LiberaGpuPointSetPublish.regionWords and scratchWords. */
typedef struct LiberaGpuWorkPointSet {
    uint32_t structSize;
    uint32_t owner;
    uint32_t particles;                /* external: the particles, or the copies of an events buffer; UNBOUND: the topology in the next three */
    uint32_t points, segments, counters; /* external, a topology */
    uint32_t region, scratch;          /* external */
    uint32_t slots;                    /* of the publish, as the next three: what the kernels walk */
    uint32_t pointCapacity, primitiveCapacity;
    uint32_t events;                   /* particles */
    uint32_t particleLayout;           /* particles, as in LiberaGpuWorkSort; the copies of an events buffer have every row, and it is not read */
    uint32_t last;                     /* with source, 1: the last step of the frame, the one that is read back */
    LiberaGpuSourceHandle source;      /* POINT_SET; not NULL: slots to events are not read. The list has the read-back when the CPU wants it. While the
                                          system is stopped it clears the region once and does nothing else */
} LiberaGpuWorkPointSet;

/* Copies the region of a source into the World Field data of a reader. They come after all point sets. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkInstall {
    uint32_t structSize;
    uint32_t owner;
    uint32_t region, worldFields;      /* external */
    uint32_t set;                      /* its index in the scope's table */
    uint32_t regionWords;
} LiberaGpuWorkInstall;

/* Zeros in the recorded events of a system, after the point sets have read them. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkEventsClear {
    uint32_t structSize;
    uint32_t owner;
    uint32_t events;                   /* external */
    uint32_t copies;                   /* particles in it, an even number */
} LiberaGpuWorkEventsClear;

/* The external buffers and the texture of a step. particles and events have elements of 16 bytes, however many rows a particle keeps. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkStepBuffers {
    uint32_t particles;
    uint32_t registers;                /* as many words as the program has registers, for each particle; UNBOUND in a batch: made */
    uint32_t worldFields;              /* zeros without any */
    uint32_t spawnProgram, updateProgram; /* the words of the two packets */
    uint32_t sceneDepth;               /* a texture, a black one when the program does not read Scene Depth. Linear and clamped */
    uint32_t events, spawnState;       /* UNBOUND: made, with zeros that nobody reads */
    uint32_t fieldMappings;            /* UNBOUND: made from the values */
} LiberaGpuWorkStepBuffers;

/* What one system does in one step. */
typedef struct LiberaGpuWorkStepValues {
    uint32_t structSize;
    uint32_t capacity;                 /* particles; 0: nothing runs. Of a batch the first four after structSize are not read, but qualityTier is */
    uint32_t particleBase;             /* the first in its pool */
    uint32_t worldFieldWords;
    uint32_t qualityTier;              /* tier + 1; 0: not given */
    uint32_t spawnStart, spawnCount;   /* the births as a range of the ring, not wrapped */
    uint32_t spawnTotal, emitterSeed;  /* the births before this step */
    uint32_t eventSpawn, takeEvents;   /* 0 or 1 (#212): the GPU decides the range; this step takes the installed events */
    uint32_t clearEvents;              /* 1: the events begin as zeros (LiberaGpuWorkResource.clear) */
    uint32_t spawnPerSlot;             /* tests: 1: Spawn has a thread for each slot and not for each birth */
    uint32_t remembers;                /* bit 0 the Spawn, bit 1 the Update packet reads other particles by their ID: bit 1 of its header word 14 */
    float deltaTime, time;             /* time: after the step */
    float emitterPosition[3], emitterRows[16]; /* 4 x 4 row-major */
    const float* fieldMappings;        /* 28 rows of four floats; NULL: zeros */
} LiberaGpuWorkStepValues;

enum { LIBERA_GPU_WORK_STEP_ALL = 0, LIBERA_GPU_WORK_STEP_SPAWN = 1, LIBERA_GPU_WORK_STEP_UPDATE = 2 };

/* A step of one GPU particle system. Spawn and Update come in two lists when constraints stand between them. */
typedef struct LiberaGpuWorkStep {
    uint32_t structSize;
    uint32_t owner;
    uint32_t part;                     /* LIBERA_GPU_WORK_STEP_... */
    LiberaGpuWorkStepBuffers buffers;
    uint32_t reserved;
    LiberaGpuWorkStepValues values;
} LiberaGpuWorkStep;

/* What a system in a pool (GpuPool.h) does with its particles. Put it off until all effects of a frame have stepped, and give all of it to one
   list, in the order in which it happened: Core keeps the order of each system and steps those of one chunk together (docs/design/gpu-children.md
   8.2). Before anything else reads or writes the particles of a system that waits, run what waits. */
enum {
    LIBERA_GPU_WORK_POOLED_STEP = 0,
    LIBERA_GPU_WORK_POOLED_COPY = 1,   /* LIBERA_GPU_FRAME_COPY, before the step: `drawn` gets the particles as they are then */
    LIBERA_GPU_WORK_POOLED_BLEND = 2   /* after the steps: `drawn` gets the mix of `previous` and the particles by alpha */
};
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkPooled {
    uint32_t structSize;
    uint32_t owner;                    /* one for a chunk */
    uint32_t kind;                     /* LIBERA_GPU_WORK_POOLED_... */
    uint32_t chunk, slot, slots;       /* of LiberaGpuPoolSlot */
    uint32_t registerWords;            /* of a particle */
    uint32_t particleLayout;           /* as in LiberaGpuWorkSort */
    float alpha;                       /* BLEND: 1 or more: a copy of the particles, and previous is not read */
    uint32_t previous, drawn;          /* external, COPY and BLEND: buffers of the system alone */
    LiberaGpuWorkStepBuffers buffers;  /* STEP: registers and fieldMappings are not read, the list makes them. Else particles alone */
    uint64_t shows;                    /* STEP: a number of the Scene Depth texture: systems step together when theirs is the same */
    LiberaGpuWorkStepValues step;      /* COPY and BLEND: capacity alone. particleBase is not read */
} LiberaGpuWorkPooled;

/* What the kernels of a topology run: a whole step; or, with a fixed step (#277), Step after each step and Frame once for each drawn frame. */
enum { LIBERA_GPU_WORK_TOPOLOGY_ALL = 0, LIBERA_GPU_WORK_TOPOLOGY_STEP = 1, LIBERA_GPU_WORK_TOPOLOGY_FRAME = 2 };

/* The strips between particles (#82, #409): the settings of LiberaGpuTopologyInfo with the values of this step, and the buffers of
   LiberaGpuWorkTopologySizes. */
typedef struct LiberaGpuWorkTopology {
    uint32_t structSize;
    uint32_t owner;
    uint32_t stage;                    /* LIBERA_GPU_WORK_TOPOLOGY_... */
    uint32_t capacity;                 /* particles */
    uint32_t particleLayout;           /* as in LiberaGpuWorkSort */
    uint32_t builtCapacity;            /* the most points that the rule makes */
    uint32_t reset;                    /* 1: history and meta are new */
    uint32_t rule, metric, falloff, aggregate, passes, includeSelf, links, trailPoints, maxNeighbors;
    uint32_t subdivisions, curve;      /* 1 or more: the pieces of a link (Interpolate) */
    uint32_t crossRibbon, loop, valueRows, uvMode;
    uint32_t joinGroup;                /* rules 3 to 5 (#524): 0 all; else slot | type << 16 of a scalar attribute | LIBERA_RIBBON_JOIN_... << 18 */
    /* External. drawn: the particles that the points show. pointRows: the rows of toEffect, then the surface of rule 9. counters are all zero
       before a step, and the first two before a frame. */
    uint32_t particles, drawn, pointRows, history, meta, points, segments, counters;
    uint32_t drawnPoints, drawnSegments, drawnCounters, starts; /* subdivisions above 1: the set that is drawn, else UNBOUND */
    uint32_t ranks, outputs;           /* rule 7, as the rest of these lines; else UNBOUND */
    uint32_t customProgram;            /* external: the words of the rule graph's packet */
    uint32_t customRegisters, customStride, customLinkTo, customWidth, customColor, customWrap;
    uint32_t customInputCount;         /* at most 32 */
    /* #225 LIBERA_GPU_VALUES_TOPOLOGY_POINT_VALUES, for valueRows above 1. */
    uint32_t pointValueCount;
    float time, maxAge, minDistance, maxSegment, maxLength, tailWidth, tailAlpha, width;
    float radius, maxDistance, blendWeight, filterLength;
    float uv[4], tint[4], center[3];
    float toEffect[12];                /* 3 x 4 row-major: simulation space to effect world */
    const float* customInputs;         /* four each */
    const uint32_t* pointValues;
    LiberaGpuPayloadHandle payload;    /* not NULL: Core reads this topology draw of the program in the payload. Of the fields above only the buffers,
                                          stage, capacity, particleLayout, reset, time, width, tint and toEffect are then read */
    uint32_t program, draw;
} LiberaGpuWorkTopology;

/* The strips between CPU particles (#88): the kernels that a frame of libera_ribbon_topology_compute_prepare lists, and its buffers. Core
   binds whatever else the kernels want. The counters are all zero before it, and so are history and meta without frame->keepState. */
typedef struct LiberaGpuWorkTopologyFrame {
    uint32_t structSize;
    uint32_t owner;
    const LiberaTopologyComputeFrame* frame;
    uint32_t particles;                /* external: frame->particles; the points show the same ones */
    uint32_t pointRows;                /* external: frame->pointRows */
    uint32_t history, meta, points, segments, counters; /* external: as large as the frame says */
    uint32_t reserved;
} LiberaGpuWorkTopologyFrame;

/* The elements of a topology's buffers: history and points float4, meta uint4, the rest words. 0: there is no such buffer. The draw arguments
   are words 4 to 7 of the counters that are drawn. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkTopologySizes {
    uint32_t structSize;
    uint32_t history, meta, points, segments, counters;
    uint32_t drawnPoints, drawnSegments, drawnCounters, starts;
    uint32_t ranks, outputs;           /* 0 with rule 7: its registers need more than 1 GiB, and it does not run */
} LiberaGpuWorkTopologySizes;

/* The Render Graph of a ribbon for one camera, evaluated in place (#128). They come after all topologies. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkTopologyRender {
    uint32_t structSize;
    uint32_t owner;
    uint32_t points, counters;         /* external: the points that were built, or a camera's copy of them */
    uint32_t program, registers;       /* external: the words of the packet; the registers of a point */
    uint32_t pointCapacity, outputStride;
    uint32_t qualityTier;              /* tier + 1; 0: not given */
    uint32_t curvePieces;              /* subdivisions with Catmull-Rom, else 1 */
    uint32_t valueRows;                /* of the topology: they lie behind the points, in a camera's copy too */
    float time, finishTime, finishProgress;
    float clock[5];                    /* as in LiberaGpuWorkGraph */
    float view[16];                    /* as in LiberaGpuWorkGraph */
    float projection[4];
} LiberaGpuWorkTopologyRender;

/* The strips as triangles that face a camera (#181). They come after all metaballs. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkTopologySurface {
    uint32_t structSize;
    uint32_t owner;
    uint32_t points, segments, counters; /* external: what is drawn */
    uint32_t segmentCapacity;
    uint32_t facing, crossRibbon, curvePieces;
    uint32_t maxVertices;              /* a multiple of 6 */
    float widthToHost;
    float simToHost[16];               /* 4 x 4 row-major, for column vectors */
    float camera[4];                   /* w 1: its place, w 0: the direction to it */
    float up[3];
    uint32_t vertices, drawArgs;       /* out: as in LiberaGpuWorkMetaballs */
} LiberaGpuWorkTopologySurface;

/* A built topology whose segments are links of a Constraint. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkLinks {
    uint32_t points, segments, counters; /* external */
    uint32_t segmentCapacity, pointCapacity;
    uint32_t kind;                     /* 0: Stretch links, 1: Bend links, 2: Tethers */
} LiberaGpuWorkLinks;

enum { LIBERA_GPU_WORK_CONSTRAINT_BEGIN = 0, LIBERA_GPU_WORK_CONSTRAINT_LINKS = 1, LIBERA_GPU_WORK_CONSTRAINT_SOLVE = 2 };

/* One pass of the constraint solver (#108, #193, #469). In a step: Spawn, Begin, the Links of the first Constraint, Update, its Solve, then
   Links and Solve of each further one. The topologies of a Constraint are built before its Links. They run in the order they are given. */
typedef struct LiberaGpuWorkConstraint {
    uint32_t structSize;
    uint32_t owner;
    uint32_t pass;                     /* LIBERA_GPU_WORK_CONSTRAINT_... */
    uint32_t constraint;               /* its place among those of the system */
    /* External. positions: five float4 a particle, for the step only. links: 4 + 9 * capacity words, kept, zeros at first. noPoints (one
       float4) and noWords (two words) are zeros. shapes: two float4 for each Constraint Shape, or UNBOUND. */
    uint32_t particles, positions, links, noPoints, noWords, events, shapes;
    uint32_t capacity;
    uint32_t spawnTotal, spawnCount;   /* the particles born since the start, with this step's, and how many those are */
    uint32_t breakEvents;              /* the first copy in events for the links that break; 0: nobody reads them */
    float deltaTime;
    /* Of LiberaGpuConstraints: the offsets are words of the particle. */
    uint32_t iterations, substeps;
    uint32_t idOffset, prevOffset, restOffset, invMassOffset, linkOffset, restScaleOffset, tensionOffset;
    uint32_t shapeCount;
    float compliance, bendCompliance, damping, breakStretch, collideRadius, collideFriction, tetherLength;
    uint32_t topologyCount;            /* Links */
    uint32_t particleLayout, unused;   /* particleLayout as in LiberaGpuWorkSort */
    const LiberaGpuWorkLinks* topologies;
    LiberaGpuPayloadHandle payload;    /* not NULL: Core reads this Constraint of the program in the payload. breakEvents, everything from iterations to
                                          tetherLength are then not read */
    uint32_t program, reserved;
} LiberaGpuWorkConstraint;

/* GPU particles as a source of a World Field (#82): their coarse cells. cells is all zero before. */
typedef struct LiberaGpuWorkFieldReduce {
    uint32_t structSize;
    uint32_t owner;
    uint32_t particles, cells;         /* external */
    uint32_t count;                    /* particles */
    uint32_t slots;                    /* of the table: cells has 4 + 5 * slots words */
    float cell;                        /* metres */
    uint32_t particleLayout;           /* as in LiberaGpuWorkSort */
    LiberaGpuSourceHandle source;      /* POINTS; not NULL: cells, slots and cell are not read. The list has the table and its read-back, or nothing while
                                          nobody reads it */
} LiberaGpuWorkFieldReduce;

/* GPU particles gathered into the grid of a Particle Field (#120). */
typedef struct LiberaGpuWorkFieldGather {
    uint32_t structSize;
    uint32_t owner;
    uint32_t particles;                /* external */
    uint32_t count;                    /* particles */
    uint32_t particleLayout;           /* as in LiberaGpuWorkSort */
    uint32_t channel, customOffset, customWidth; /* 0 density, 1 velocity, 2 the named attribute at this word of the particle, 1 to 3 numbers */
    uint32_t dims[3];
    float cell;                        /* metres */
    float gridRows[12];                /* 3 x 4 row-major: simulation to grid */
    uint32_t cells;                    /* out: the resource with four words a cell to read back; UNBOUND: no particles, or a source */
    LiberaGpuSourceHandle source;      /* PARTICLE_GRID; not NULL: only the first five fields are read. The list has the read-back, or nothing while nobody
                                          reads it */
} LiberaGpuWorkFieldGather;

/* The memory of a Fluid 3D between frames. The engine keeps it and does not write into it; all zero: a fluid that has not started. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkFluid3DState {
    uint32_t started;
    uint32_t steppedFrames;            /* that threw spray */
    uint32_t sprayed;                  /* the records hold points: the next frame writes them again */
    uint32_t filled;                   /* the Field that fills it was read */
    double time;                       /* of the simulation, seconds */
    double discarded;                  /* time that was longer than the steps of a frame may take, in all */
    double owed;                       /* seconds that wait for room on the graphics card (libera_fluid2d_pace, libera_fluid3d_pace) */
    uint64_t ticket;                   /* its place among those that wait */
} LiberaGpuWorkFluid3DState;

/* A Point Set that takes the spray (foam 0) or the foam (1) of the water (#399). records: external, a particle for each block of cells. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkFluid3DSpray {
    uint32_t set;
    float amount, fromSpeed;
    uint32_t foam;
    uint32_t records;
} LiberaGpuWorkFluid3DSpray;

/* The frame of a Fluid 3D (docs/design/fluid-lists.md): its first start, the substeps, spray, the table and the grids for its readers, the
   volume textures. Buffers and textures are external; UNBOUND: not wanted. The fluids come before everything else in the list, so a point set
   of the same call may read the records of a spray. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkFluid3D {
    uint32_t structSize;
    uint32_t owner;                    /* the engine's number; the read-backs of the list name resources of this owner */
    uint32_t stop;                     /* 1: the fluid stops, and the next step starts it anew. Then only its spray is cleared */
    uint32_t sprayCount;
    const LiberaFluid3DSettings* settings;
    LiberaGpuWorkFluid3DState* state;
    const LiberaGpuWorkFluid3DSpray* sprays;
    double delta;                      /* 0 starts a fluid that has not started, and else only clears the spray of the frame before */
    float domainToEffect[16];          /* row-major, for column vectors */
    uint32_t fields[8];                /* by LIBERA_FLUID_FIELD_* */
    uint32_t nodes;                    /* libera_fluid3d_nodes */
    uint32_t worldFields, worldFieldWords; /* of the Fields that push it, with the grids behind them */
    uint32_t seed;                     /* of the instance */
    uint32_t cells, cellSlots;         /* the table for World Fields, which the list clears, fills and reads back */
    float cellSize;                    /* metres */
    uint32_t cellsTag;
    uint32_t cpuGrid, cpuGridTag;      /* 1: the coarse grid for the CPU, which is read back */
    uint32_t gpuGrid;                  /* 1: the coarse grid for the GPU; the Divergence field holds it after the list */
    uint32_t volumeFields, volumeHeat; /* textures, both or none */
    uint32_t valid;                    /* out: 0: the settings, the delta or the matrix are not usable. Nothing is in the list for it */
    uint32_t recorded;                 /* out: 1: it wrote its fields, and what was asked for is made */
    uint32_t substeps;                 /* out */
    LiberaGpuSourceHandle cellsSource; /* POINTS; not NULL: cells to cellsTag are not read, and the list has a table of its own */
    LiberaGpuSourceHandle gridSource;  /* FLUID_GRID; not NULL: cpuGrid and cpuGridTag are not read */
} LiberaGpuWorkFluid3D;

/* The memory of a Fluid 2D between frames. The engine keeps it; all zero: a fluid that has not started, and so is one that begins anew. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkFluid2DState {
    uint32_t started;
    uint32_t served;                   /* a Flow Map: the readers that have its grid */
    double time;                       /* of the simulation, seconds */
    double discarded;                  /* time that was longer than the steps of a frame may take, in all */
    double owed;                       /* seconds that wait for room on the graphics card (libera_fluid2d_pace, libera_fluid3d_pace) */
    uint64_t ticket;                   /* its place among those that wait */
    uint32_t partly;                   /* a Flow Map: the readers that have a grid of a texture of which some was missing */
    uint32_t waited;                   /* steps in which it waited for the rest of its texture (libera_gpu_work_fluid2d_waits) */
} LiberaGpuWorkFluid2DState;

/* The frame of a Fluid 2D, as LiberaGpuWorkFluid3D. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuWorkFluid2D {
    uint32_t structSize;
    uint32_t owner;
    const LiberaFluid2DSettings* settings;
    LiberaGpuWorkFluid2DState* state;
    double delta;                      /* 0 starts a fluid that has not started, and else adds nothing */
    float domainToEffect[16];          /* row-major, for column vectors */
    uint32_t fields[7];                /* by LIBERA_FLUID_FIELD_* */
    uint32_t dye, raw, color;          /* textures to write: rgba16f premultiplied; rgba32f velocity, density, temperature; rgba16f straight */
    uint32_t worldFields, worldFieldWords; /* of the Fields that push it, with the grids behind them */
    uint32_t sourceMap;                /* the texture of a Flow Map */
    uint32_t sourceMapWhole;           /* 0: some of it comes in later (libera_gpu_work_fluid2d_waits) */
    uint32_t sourceMapFromBottom;      /* 1: the first row of the texture is the last of the picture */
    uint32_t cpuGrid, cpuGridTag;      /* 1: the coarse grid for the CPU, which is read back */
    uint32_t gpuGrid;                  /* 1: the coarse grid for the GPU; the Divergence field holds it after the list */
    uint32_t valid, recorded, substeps; /* out, as LiberaGpuWorkFluid3D */
    uint32_t reserved;
    LiberaGpuSourceHandle gridSource;  /* as in LiberaGpuWorkFluid3D */
} LiberaGpuWorkFluid2D;

/* The particles of one GPU Light Renderer as fake lights. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkLightCard {
    uint32_t structSize;
    uint32_t outputs;                  /* external: the rows of its Render Graph */
    uint32_t count, outputStride;      /* particles, and floats of a row; count 0: it gives none */
    uint32_t position, color, brightness, radius; /* places in the output row */
    float toCamera[12];                /* the rows' space to the camera's (x right, y up, z forward, host units), 3 x 4 row-major */
    float unitsPerMetre;               /* host units in a metre of the rows */
} LiberaGpuWorkLightCard;

/* The fake lights of one camera that come from GPU particles, behind those of the CPU (libera_fake_light_rows). */
typedef struct LiberaGpuWorkLights {
    uint32_t structSize;
    uint32_t lights;                   /* external: two float4 a light, room for `room` of them */
    uint32_t counts;                   /* external: LIBERA_GPU_WORK_LIGHT_COUNT_WORDS words, which the list clears. Afterwards the arguments of two
                                          indirect draws (vertices, instances, 0, 0): at byte 16 the balls, at byte 32 the triangle of a whole picture */
    uint32_t cpuLights, room;          /* room: libera_fake_light_room */
    uint32_t cardCount;                /* 0: nothing runs, and counts stays as it is */
    const LiberaGpuWorkLightCard* cards;
} LiberaGpuWorkLights;
#define LIBERA_GPU_WORK_LIGHT_COUNT_WORDS 12

/* What fills the light grid of a lit Fluid 3D: ask when the plan's version is not the one that the grid was made from, or the smoke moved.
   All are external textures. No dispatch reads and writes the same one. */
typedef struct LiberaGpuWorkFluid3DLight {
    uint32_t structSize;
    uint32_t reserved;
    const LiberaFluid3DLightPlan* plan; /* of libera_fluid3d_light, for a fluid that is lit */
    uint32_t fields, heat;             /* the volume textures of the draw */
    uint32_t embers;                   /* written, then read; UNBOUND: the plan has none */
    uint32_t grid;                     /* written */
    uint32_t unread;                   /* one black texel, a volume, for what a kernel declares and does not read */
    uint32_t unwritten;                /* the same to write, or UNBOUND when the engine needs none; nobody reads it */
} LiberaGpuWorkFluid3DLight;

/* A band of lines of a Procedural Texture's picture. A long bake is several bands (libera_procedural_pixel_bake_lines): one call and one
   submission for each, so that none holds the GPU too long. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuWorkProcedural {
    uint32_t structSize;
    uint32_t stepCount;                /* of the pixel program, as LiberaProceduralPixelProgram */
    int32_t result;                    /* its output */
    uint32_t resolution;
    float localTime;
    uint32_t firstLine, lines;         /* lines may reach past the end of the picture */
    uint32_t rows;                     /* external: the rows of the program */
    uint32_t output;                   /* external: the texture to write */
    uint32_t textures[LIBERA_PIXEL_MAX_TEXTURES]; /* external: every slot has one, white when the program has none there */
} LiberaGpuWorkProcedural;

/* Everything that the engine asks for in one call. The kinds that belong to a step of the particles come first in the list, in this order:
   point sets, installs, events clears, steps, pooled, topologies, topology frames, topology renders, constraints, reduces, gathers. Zero the record first, so that parts added later stay empty. */
typedef struct LiberaGpuWorkInputs {
    uint32_t structSize;
    uint32_t sortCount;
    LiberaGpuWorkSort* sorts;
    uint32_t instancesCount, parametersCount;
    LiberaGpuWorkInstances* instances;
    LiberaGpuWorkParameters* parameters;
    uint32_t graphCount, blendCount;
    LiberaGpuWorkGraph* graphs;
    LiberaGpuWorkBlend* blends;
    uint32_t metaballsCount, boxCount;
    LiberaGpuWorkMetaballs* metaballs;
    LiberaGpuWorkBox* boxes;
    uint32_t reachCount, pointSetCount;
    LiberaGpuWorkReach* reaches;
    const LiberaGpuWorkPointSet* pointSets;
    uint32_t installCount, constraintCount;
    const LiberaGpuWorkInstall* installs;
    const LiberaGpuWorkConstraint* constraints;
    uint32_t reduceCount, gatherCount;
    const LiberaGpuWorkFieldReduce* reduces;
    LiberaGpuWorkFieldGather* gathers;
    uint32_t topologyCount, topologyRenderCount;
    const LiberaGpuWorkTopology* topologies;
    const LiberaGpuWorkTopologyRender* topologyRenders;
    uint32_t topologySurfaceCount;
    LiberaGpuWorkTopologySurface* topologySurfaces;
    uint32_t eventsClearCount, stepCount;
    const LiberaGpuWorkEventsClear* eventsClears;
    const LiberaGpuWorkStep* steps;
    uint32_t pooledCount;
    const LiberaGpuWorkPooled* pooled;
    uint32_t fluid3DCount, fluid2DCount;
    LiberaGpuWorkFluid3D* fluid3Ds;
    LiberaGpuWorkFluid2D* fluid2Ds;
    uint32_t lightsCount, topologyFrameCount;
    const LiberaGpuWorkLights* lights; /* after everything else */
    const LiberaGpuWorkTopologyFrame* topologyFrames;
    uint32_t fluid3DLightCount, proceduralCount;
    const LiberaGpuWorkFluid3DLight* fluid3DLights; /* these two last */
    const LiberaGpuWorkProcedural* procedurals;
    uint32_t mirroredCount, modelPlacesCount;
    LiberaGpuWorkMirrored* mirrored;
    const LiberaGpuWorkModelPlaces* modelPlaces; /* after all instances */
} LiberaGpuWorkInputs;

/* Of the record only what decides the sizes is read: no buffers and no values of the step. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_topology_sizes(const LiberaGpuWorkTopology* topology,
    LiberaGpuWorkTopologySizes* outSizes);

/* Before a frame of a Fluid 2D takes a read-back or keeps a grid for it. *outNeeds 0: a Flow Map stands still, and every reader has its grid; the
   frame needs no step. readers: now (LIBERA_FLUID_READ_BY_*); lost: 1: a read-back for the CPU did not arrive. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_fluid2d_needs_step(const LiberaFluid2DSettings* settings,
    LiberaGpuWorkFluid2DState* inOutState, uint32_t readers, uint32_t lost, uint32_t* outNeeds);

/* After that said 1, for an engine that brings the large copies of a texture in later. *outWaits 1: the frame makes no step. Each reader of a Flow Map
   gets its grid once, from the whole texture. When the rest of it does not come, the readers get, once, the flow of what there is after
   120 steps. whole: 1: all of the texture is there now; ask the engine for it as long as you call this. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_fluid2d_waits(const LiberaFluid2DSettings* settings,
    LiberaGpuWorkFluid2DState* inOutState, uint32_t readers, uint32_t whole, uint32_t* outWaits);

/* Before the step of a fluid: how far it goes for this picture (#622). All fluids of the process share one limit for the work of a picture, so that a
   slow graphics card is not taken away by the operating system; below it nothing changes. inOutDelta: in, the seconds since the last call; out,
   the delta of the step, which is 0 while the fluid waits for room. Its time is kept in the state, and a later picture makes up for it. picture: any
   number that is another one for each picture that you show; 0: nothing is limited, as for a sequence of pictures that is not shown in real time. It must
   always be the same, so wait for the graphics card after each of its steps. outHeld 1: the limit took effect; tell it once
   (libera_spawnable_host_fluid_held_back). Any thread, and each state from one at a time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_pace(const LiberaFluid2DSettings* settings, LiberaGpuWorkFluid2DState* inOutState,
    uint64_t picture, double* inOutDelta, uint32_t* outHeld);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_pace(const LiberaFluid3DSettings* settings, LiberaGpuWorkFluid3DState* inOutState,
    uint64_t picture, double* inOutDelta, uint32_t* outHeld);
/* You waited until the graphics card had done all that was sent: the picture has its full room again. */
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_fluids_finished(void);

/* Before a step of a Fluid 3D that has a delta. *outNeeds 0: a smoke that stands still (LiberaFluid3DSettings.still) has its shape already, so the
   frame needs no step, no words and no light. words: of libera_spawnable_host_world_field_gpu_data for its scope; domainToEffect: row-major.
   inOutShape: the engine keeps it with the fluid, 0 for one that has not started. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_fluid3d_needs_step(const LiberaFluid3DSettings* settings,
    const uint32_t words[], uint32_t wordCount, const float domainToEffect[16], uint64_t* inOutShape, uint32_t* outNeeds);

/* A maker of lists. It keeps its memory, so a frame like the one before allocates nothing. Use one handle from one thread at a time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_create(LiberaGpuWorkHandle* outWork);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_release(LiberaGpuWorkHandle work);
/* One list for all inputs. It is valid until the next call with this handle. After an error the list is empty. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_make(LiberaGpuWorkHandle work,
    const LiberaGpuWorkInputs* inputs, LiberaGpuWorkList outList[]);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_GPU_WORK_H */
