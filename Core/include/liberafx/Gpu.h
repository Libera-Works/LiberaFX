#ifndef LIBERAFX_GPU_H
#define LIBERAFX_GPU_H

/* LIBERA FX C interface: GPU simulation: payloads, batches, particle layouts and pure operations. */

#include "liberafx/Base.h"
#include "liberafx/renderer/Draw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
/* #231 (docs/design/quality-lod.md §8.1): *outStopped = 1 while the GPU Particle system systemId (its node id) of the
   scope containerId (null: the root) is set to Stop and its row is off at the host's quality tier. The engine then
   skips its simulation and clears its particles; when it turns back on the system starts empty. The same with the node id of a
   fluid that is off (#391): do not step or draw it, and begin it anew. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_system_stopped(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], const uint8_t systemId[16], uint8_t* outStopped);

/* ---- GPU particle layout ---- */

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuParticleLayout {
    uint32_t structSize;
    uint32_t particleStrideBytes;     /* an event copy: a particle with every row (LiberaGpuProgramInfo.particleLayout) */
    uint32_t uniformBufferBytes;
    uint32_t instructionBytes;        /* #225: one LGPK instruction (the header is 64 bytes) */
    uint32_t kernelThreadsX;
    uint32_t maxRegisterWords;        /* #225: register words per particle and kernel */
    uint32_t maxParticlesPerPlayer;
    uint32_t maxFlowSteps;
    uint32_t maxTextureSlots;         /* its own textures and Scene Depth: one each */
    uint32_t flowHeaderBytes;
    uint32_t fieldMappingRowsPerSlot; /* FieldMappings: rows per texture slot */
    uint32_t discontinuityRow;        /* then the Owner Discontinuity rows */
    uint32_t discontinuityRowCount;
    uint32_t fieldMappingRowCount;
    uint32_t packetVersion, metadataVersion;
    uint32_t attributeCount;          /* built-in LGPK slots */
    uint32_t attributeTypes[9];      /* the value type of each built-in slot */
    uint32_t uniformCount;
    uint32_t uniformByteOffsets[10];  /* capacity, count, spawnStart, spawnCount, deltaTime, time, emitterSeed,
                                         spawnTotal (#213), emitterPosition, padding */
    uint64_t maxWorkBytes;
    double maxSpawnRate;
    char packetMagic[4];              /* "LGPK", not NUL-terminated */
    uint32_t reserved2;
} LiberaGpuParticleLayout;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_layout(LiberaGpuParticleLayout* outLayout);
/* Bytes of capacity particles. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_storage_bytes(uint32_t capacity, uint32_t particleLayout,
    uint64_t* outBytes);
/* Whether an attribute slot (built-in, or a word of the particle after them) may hold a value type: a named one lies behind the fixed rows and
   not across a row. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_valid_attribute(uint32_t slot, uint32_t type,
    uint32_t particleLayout, uint32_t* outValid);
/* The presentation texture: texels a particle takes (stride) and particles a row (columns; 0 = does not fit in
   maxDimension x maxDimension). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_presentation(uint32_t capacity,
    uint32_t particleLayout, uint32_t maxDimension, uint32_t* outStride, uint32_t* outColumns);

/* ---- Particle Field: particles gathered into a grid ----
   A cell is 4 words: the weight sum and three value sums, fixed-point so the sum is order-independent (the GPU
   gather kernel runs the same arithmetic). Engines read the GPU grid back and hand it to
   libera_spawnable_host_set_particle_field_source. */

enum {
    LIBERA_PARTICLE_FIELD_WORDS_PER_CELL = 4, LIBERA_PARTICLE_FIELD_MAX_PARTICLES = 65536,
    LIBERA_PARTICLE_FIELD_MAX_AXIS_CELLS = 64, LIBERA_PARTICLE_FIELD_MAX_CELLS = 32768
};

typedef struct LiberaGpuPayload* LiberaGpuPayloadHandle;

enum { LIBERA_GPU_STAGE_SPAWN = 0, LIBERA_GPU_STAGE_UPDATE = 1 };
enum { LIBERA_GPU_RESOURCE_TEXTURE2D = 0, LIBERA_GPU_RESOURCE_SCENE_DEPTH = 1 };
/* The fluid output a generated resource or draw binding reads. */
enum { LIBERA_GPU_OUTPUT_NONE = 0, LIBERA_GPU_OUTPUT_DYE = 1, LIBERA_GPU_OUTPUT_COLOR = 2, LIBERA_GPU_OUTPUT_FIELD = 3 };
enum { LIBERA_GPU_RENDERER_SPRITE = 0, LIBERA_GPU_RENDERER_MODEL = 1, LIBERA_GPU_RENDERER_METABALL = 2,
    LIBERA_GPU_RENDERER_DECAL = 3, /* #175: Render Graph rows read back, one engine decal per live particle */
    LIBERA_GPU_RENDERER_LIGHT = 4 /* #150: position 3, color 4, brightness 1, radius 1 per live particle */ };
enum { LIBERA_GPU_TOPOLOGY_CHAIN = 0, LIBERA_GPU_TOPOLOGY_TRAIL = 1, LIBERA_GPU_TOPOLOGY_RADIAL = 2,
    LIBERA_GPU_TOPOLOGY_SPATIAL = 3, LIBERA_GPU_TOPOLOGY_SHORTEST_PATH = 4, LIBERA_GPU_TOPOLOGY_PROPAGATION = 5,
    LIBERA_GPU_TOPOLOGY_SEQUENTIAL = 6, LIBERA_GPU_TOPOLOGY_CUSTOM = 7,
    LIBERA_GPU_TOPOLOGY_SURFACE_EDGES = 9 };
enum { LIBERA_GPU_PRODUCER_FLUID2D = 0, LIBERA_GPU_PRODUCER_FLUID3D = 1 };

/* Optional parts (the flags of the info structs). */
enum {
    LIBERA_GPU_PROGRAM_HAS_SPAWN_RATE = 1u << 0,
    LIBERA_GPU_PROGRAM_DYNAMIC_SPAWN_RATE = 1u << 1,
    /* 1u << 2 is free */
    LIBERA_GPU_PROGRAM_HAS_FIELD_SOURCE = 1u << 3,
    LIBERA_GPU_PROGRAM_HAS_DRAW_MATRIX = 1u << 4,
    LIBERA_GPU_PROGRAM_HAS_EMITTER_MATRIX = 1u << 5,
    LIBERA_GPU_PROGRAM_HAS_DISCONTINUITY = 1u << 6,
    LIBERA_GPU_PROGRAM_HAS_BURST_TRIGGER = 1u << 7,
    LIBERA_GPU_PROGRAM_HAS_EVENT_SPAWN = 1u << 8 /* #212: eventSpawnSet / eventSpawnPerEvent, the ring lives on the GPU */
};
enum {
    LIBERA_GPU_RESOURCE_GENERATED = 1u << 0
};
enum {
    LIBERA_GPU_RENDERER_FRAME_BLEND = 1u << 0,
    LIBERA_GPU_RENDERER_HAS_SPRITE_ANIMATION = 1u << 1,
    LIBERA_GPU_RENDERER_HAS_PROCEDURAL_MATERIAL = 1u << 2,
    LIBERA_GPU_RENDERER_CAST_SHADOWS = 1u << 3, /* as LIBERA_DRAW_CAST_SHADOWS */
    LIBERA_GPU_RENDERER_HAS_MODEL = 1u << 4,
    /* 1u << 5 is free */
    LIBERA_GPU_RENDERER_HAS_BOUNDS = 1u << 6,
    LIBERA_GPU_RENDERER_HAS_PROCEDURAL_MODEL = 1u << 7 /* #181: proceduralModel names the scope's Procedural Model */
};
enum {
    LIBERA_GPU_TOPOLOGY_INCLUDE_SELF = 1u << 0,
    LIBERA_GPU_TOPOLOGY_CAMERA_FACING = 1u << 1,
    LIBERA_GPU_TOPOLOGY_CROSS_RIBBON = 1u << 2,
    /* 1u << 3 is free */
    LIBERA_GPU_TOPOLOGY_HAS_CUSTOM = 1u << 4,
    LIBERA_GPU_TOPOLOGY_CUSTOM_WRAP = 1u << 5,
    LIBERA_GPU_TOPOLOGY_HAS_RENDER_GRAPH = 1u << 6,
    LIBERA_GPU_TOPOLOGY_HAS_DRAW_MATRIX = 1u << 7,
    LIBERA_GPU_TOPOLOGY_HAS_BOUNDS = 1u << 8,
    LIBERA_GPU_TOPOLOGY_PUBLISH_ONLY = 1u << 9, /* #140: built for GPU Topology Points, never drawn */
    LIBERA_GPU_TOPOLOGY_HAS_PROCEDURAL_MATERIAL = 1u << 10, /* #181: proceduralMaterial is set */
    LIBERA_GPU_TOPOLOGY_LOOP = 1u << 11, /* #186: the renderer's Loop: Build closes every strip of 3+ points */
    /* #193: a Constraint Solver link topology (publish-only): build it with the identify bit (GpuTopology Rule bit 15,
       GpuTopologyCustom Layout.w bit 1) and Gather its segments into the solver's Links buffer; LINKS_BEND: Bend links */
    LIBERA_GPU_TOPOLOGY_LINKS = 1u << 12,
    LIBERA_GPU_TOPOLOGY_LINKS_BEND = 1u << 13,
    /* #286: drawn by a Direct Draw's card: build it with the card's Draw Matrix (drawMatrixRows, identity without
       HAS_DRAW_MATRIX) alone, in place of the system's Draw Matrix (one Draw Matrix per point, the drawer's) */
    LIBERA_GPU_TOPOLOGY_DIRECT = 1u << 14,
    LIBERA_GPU_TOPOLOGY_HAS_LOOK = 1u << 15 /* #562: read lookNodes for width and tint in every frame */
};
enum {
    LIBERA_GPU_FLUID_HAS_DRAW_MATRIX = 1u << 0,
    LIBERA_GPU_FLUID_AUTOMATIC_PLANE = 1u << 1, /* Fluid 2D */
    LIBERA_GPU_FLUID_HAS_FIELD_SOURCE = 1u << 2 /* Fluid 3D */
};

/* Strings (libera_gpu_payload_string): which, then the owner / index / part they need. */
enum {
    LIBERA_GPU_STRING_RENDER_VIEW = 0,               /* - */
    LIBERA_GPU_STRING_PROGRAM_ID = 1,                /* program */
    LIBERA_GPU_STRING_CONTENT_HASH = 2,              /* program */
    LIBERA_GPU_STRING_KERNEL_ID = 4,                 /* program, index = stage */
    LIBERA_GPU_STRING_RESOURCE_ID = 6,               /* program, index = resource */
    LIBERA_GPU_STRING_RESOURCE_PATH = 7,             /* program, index = resource (empty when generated) */
    LIBERA_GPU_STRING_RENDERER_FLOW_ID = 9,          /* program, index = renderer */
    LIBERA_GPU_STRING_RENDERER_MATERIAL = 10,        /* program, index = renderer */
    LIBERA_GPU_STRING_RENDERER_TARGET_SLOT = 11,     /* program, index = renderer */
    LIBERA_GPU_STRING_RENDERER_MODEL_ASSET = 12,     /* program, index = renderer */
    LIBERA_GPU_STRING_TOPOLOGY_MATERIAL = 14,        /* program, index = topology draw: builtin:default-ribbon, builtin:engine-material or builtin:procedural-material */
    LIBERA_GPU_STRING_TOPOLOGY_TARGET_SLOT = 15,     /* program, index = topology draw */
    LIBERA_GPU_STRING_FIELD_SOURCE_TAG = 16,         /* program, part = tag */
    LIBERA_GPU_STRING_FLUID2D_MATERIAL = 17,         /* index = Fluid 2D */
    LIBERA_GPU_STRING_FLUID2D_FIELD_TAG = 18,        /* index = Fluid 2D, part = tag */
    LIBERA_GPU_STRING_FLUID3D_SOURCE_TAG = 19,       /* index = Fluid 3D, part = tag */
    LIBERA_GPU_STRING_FLUID3D_FIELD_TAG = 20,        /* index = Fluid 3D, part = tag */
    LIBERA_GPU_STRING_GENERATED_DRAW_NAME = 21,      /* index = generated draw binding */
    LIBERA_GPU_STRING_RENDERER_MATERIAL_PARAMETER = 22, /* #300 program, index = renderer, part = block: its full name or empty */
    /* #327 (docs/design/shared-contracts.md 8.8): program, index = node pack */
    LIBERA_GPU_STRING_NODE_PACK = 23,
    LIBERA_GPU_STRING_NODE_PACK_EXPORTED = 24,       /* its version when the effect was exported */
    LIBERA_GPU_STRING_NODE_PACK_RUNNING = 25,        /* its version in this game's shaders */
    LIBERA_GPU_STRING_FLUID2D_TEXTURE = 26           /* index = Fluid 2D: the asset that fills a Flow Map (#455), or empty */
};
/* Values (libera_gpu_payload_values), with their element type. */
enum {
    LIBERA_GPU_VALUES_CONTAINERS = 0,                /* uint8[16] per container id */
    LIBERA_GPU_VALUES_PARENT_SCOPES = 1,             /* uint8[16] per scope, nearest first; zero = the root */
    LIBERA_GPU_VALUES_KERNEL_PACKET = 2,             /* uint8: program, index = stage */
    LIBERA_GPU_VALUES_RENDERER_RENDER_GRAPH = 3,     /* uint8: program, index = renderer */
    LIBERA_GPU_VALUES_RENDERER_SPRITE_ANIMATION = 4, /* double: program, index = renderer */
    LIBERA_GPU_VALUES_TOPOLOGY_CUSTOM_PACKET = 5,    /* uint8: program, index = topology draw */
    LIBERA_GPU_VALUES_TOPOLOGY_CUSTOM_INPUTS = 6,    /* float, 4 per input: program, index = topology draw */
    LIBERA_GPU_VALUES_TOPOLOGY_RENDER_GRAPH = 7,     /* uint8: program, index = topology draw */
    LIBERA_GPU_VALUES_RENDERER_MATERIAL_PARAMETERS = 8, /* #300 LiberaMaterialParameterBlock: program, index = renderer */
    LIBERA_GPU_VALUES_TOPOLOGY_POINT_VALUES = 9      /* #225 uint32: program, index = topology draw */
};

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuPayloadInfo {
    uint32_t structSize;
    uint32_t containerCount, programCount, fluid2DCount, fluid3DCount;
    uint32_t generatedDrawBindingCount, ancestorProducerCount, parentScopeCount;
    uint32_t sortGroupCount;
    int32_t sortGroupGlobalOrder[16];
} LiberaGpuPayloadInfo;

/* #274: liberafx/engine/Gpu/LbGpuBatch.h gpu_batch::Fallback. */
#define LIBERA_GPU_BATCH_FALLBACK_NONE 0u
#define LIBERA_GPU_BATCH_FALLBACK_SINGLE 1u
#define LIBERA_GPU_BATCH_FALLBACK_DISABLED 2u
#define LIBERA_GPU_BATCH_FALLBACK_TOPOLOGY 3u
#define LIBERA_GPU_BATCH_FALLBACK_CONSTRAINTS 4u
#define LIBERA_GPU_BATCH_FALLBACK_EVENTS 5u
#define LIBERA_GPU_BATCH_FALLBACK_POINT_SET_PUBLISH 6u
#define LIBERA_GPU_BATCH_FALLBACK_PARTICLE_FIELDS 7u
#define LIBERA_GPU_BATCH_FALLBACK_INSTANCE_FLUID 8u
#define LIBERA_GPU_BATCH_FALLBACK_WORLD_FIELDS 9u

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuProgramInfo {
    uint32_t structSize;
    uint32_t flags; /* LIBERA_GPU_PROGRAM_* */
    uint8_t nodeId[16];
    uint32_t capacity;
    /* #225: which rows a particle has: their number in the lowest 6 bits (16 bytes each, those of its named attributes last), then a bit for
       each row of the fixed attributes that can be absent. Core works it out from what the kernels write; every record of GpuWork.h that names
       particles wants it. */
    uint32_t particleLayout;
    double spawnRate;
    uint8_t spawnRateSource[16];
    uint32_t spawnRateComponent;
    uint32_t resourceCount, rendererCount, topologyDrawCount, particleFieldCount;
    uint32_t fieldSourceTagCount, fieldSourceSlots;
    /* #274 (docs/design/gpu-children.md): why this program's instances cannot run in one dispatch per step
       (LIBERA_GPU_BATCH_FALLBACK_*; 0 = they can). Core's gpu_batch::programFallback; names: libera_gpu_batch_fallback_name. */
    uint32_t batchFallback;
    double fieldSourceCell;
    uint8_t drawMatrixRows[4][16];
    uint8_t emitterMatrixRows[4][16];
    uint8_t discontinuityRows[6][16];
    uint8_t burstCountNode[16], burstValueNode[16];
    uint32_t pointSetPublishCount; /* #140 */
    uint32_t nodePackCount; /* #327: the project's node packs whose shader functions this program runs */
    /* #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): K children per event of the Event Points set at scope
       index eventSpawnSet. The engine creates SpawnState (16 words) and runs PrepareSpawn before the Spawn packet. */
    uint32_t eventSpawnSet, eventSpawnPerEvent;
    uint32_t constraintCount; /* libera_gpu_payload_constraints, in the order they run */
} LiberaGpuProgramInfo;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuKernelInfo {
    uint32_t structSize;
    uint32_t instructions, registers, threadsX, dispatchGroupsX;
    uint32_t packetBytes;
} LiberaGpuKernelInfo;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuResourceInfo {
    uint32_t structSize;
    uint32_t kind, slot, flags; /* LIBERA_GPU_RESOURCE_* */
    uint32_t stages;            /* bit 0 Spawn, bit 1 Update */
    uint32_t output;            /* LIBERA_GPU_OUTPUT_* of a generated resource */
    uint8_t producer[16];
} LiberaGpuResourceInfo;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuRendererInfo {
    uint32_t structSize;
    uint32_t kind;  /* LIBERA_GPU_RENDERER_* */
    uint32_t flags; /* LIBERA_GPU_RENDERER_* */
    uint32_t reserved0;
    double sizeScale;
    /* Target and draw order (LIBERA_DRAW_TARGET_*, LIBERA_DRAW_SLOT_BLEND_*) */
    uint32_t targetKind, slotBlend, sortGroup;
    int32_t globalOrder;
    uint32_t order;
    /* Bounds (LIBERA_DRAW_BOUNDS_*; when LIBERA_GPU_RENDERER_HAS_BOUNDS) */
    uint32_t boundsMode;
    double boundsPadding, boundsCenter[3], boundsExtent[3];
    /* Render Graph (stage 2 LGPK; LIBERA_GPU_VALUES_RENDERER_RENDER_GRAPH) */
    uint32_t renderStride, renderInstructions, renderRegisters;
    int32_t renderSlots[6];
    /* Metaball */
    uint32_t metaballMaxGridResolution;
    double metaballIsoLevel, metaballVoxelSize;
    uint32_t spriteAnimationVersion, spriteAnimationPartCount;
    uint8_t proceduralMaterial[16], proceduralModel[16];
    /* List lengths (LIBERA_DRAW_LIST_MATERIALS .. MODEL_INPUTS) */
    uint32_t materialCount, textureCount, inputCount, modelMaterialCount, modelTextureCount, modelInputCount;
    uint32_t sortMode; /* #168 0 none, 1 view depth, 2 distance, 3 oldest first, 4 youngest first */
    uint32_t reserved;
    /* #175 Decal: surfaces tilted further (degrees) from the box's Y Axis get no decal; 180 = all. */
    double decalMaxAngle;
    /* #226 the sort method (0 exact, 1 cells, 2 buckets over the Fixed bounds box) and its resolution. */
    uint32_t sortMethod, sortResolution;
    /* #285 why the renderer depends on the camera (LIBERA_VIEW_DEPENDENT_* bits, Renderer.h); 0 = evaluate
       once and share between cameras. */
    uint32_t viewDependent, reserved1;
    /* #150 Light: LIBERA_LIGHT_* and how many particles may be engine lights at once. */
    uint32_t lightType, lightMaximum;
} LiberaGpuRendererInfo;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuTopologyInfo {
    uint32_t structSize;
    uint32_t rule;  /* LIBERA_GPU_TOPOLOGY_* */
    uint32_t flags; /* LIBERA_GPU_TOPOLOGY_* */
    uint8_t nodeId[16];
    uint32_t trailPoints, subdivisions, maxNeighbors, metric, falloff, aggregate, passes, uvMode;
    float radius, maxDistance, blendWeight, filterLength;
    float maxAge, maxSegment, tailWidth, tailAlpha, minDistance, width, sizeScale;
    float maxLength; /* #149 Trail: 0 off; the gpu-topology kernels read it as Center.w */
    float uv[4], center[3], up[3], tint[4];
    /* Custom Topology (LIBERA_GPU_VALUES_TOPOLOGY_CUSTOM_*) */
    uint32_t customStride, customLinkTo, customWidth, customColor, customInstructions, customRegisters, customInputCount;
    /* Ribbon Render Graph (LIBERA_GPU_VALUES_TOPOLOGY_RENDER_GRAPH) */
    uint32_t renderInstructions, renderRegisters;
    uint8_t drawMatrixRows[4][16];
    uint8_t lookNodes[2][16]; /* #562 the nodes of width (Float) and tint (FloatX4), with HAS_LOOK */
    uint32_t targetKind, slotBlend, sortGroup;
    int32_t globalOrder;
    uint32_t order, boundsMode;
    double boundsPadding, boundsCenter[3], boundsExtent[3];
    /* #181 the Material pin (LIBERA_GPU_STRING_TOPOLOGY_MATERIAL): a Procedural Material's id, or an Engine Material's
       LIBERA_DRAW_LIST_MATERIALS / TEXTURES / INPUTS lengths (libera_gpu_payload_topology_input / _resource /
       _list_string); surfaceVertices is the triangle vertex capacity of an Engine Material ribbon (0 otherwise). */
    uint8_t proceduralMaterial[16];
    uint32_t materialCount, textureCount, inputCount, surfaceVertices;
    /* #285 why the ribbon depends on the camera (LIBERA_VIEW_DEPENDENT_* bits); 0 = evaluate once and share between
       cameras, else evaluate once per camera that draws it (docs/design/camera-views.md). */
    uint32_t viewDependent;
    /* Without a material: how much of the camera's exposure is taken out again, 0..1 (0 follows the exposure). */
    float exposureCompensation;
    /* #409 Interpolate: LIBERA_RIBBON_CURVE_* of the points between two points (subdivisions pieces a link). */
    uint32_t curve;
    uint32_t renderStride; /* floats of a point's Render Graph output row: 12, or 15 with a Width Direction (#494) */
    /* #469 a link topology: the Constraint it feeds, and how many Constraints run before it is built (0: before Update). */
    uint32_t constraint, group;
    /* #479 Surface Edges: the Point Set (its index in the scope) whose edges join the particles; -1 for the other rules. */
    int32_t surfaceSet;
    /* The float4 rows of particle values behind each point and trail point (#341, #225; LIBERA_GPU_VALUES_TOPOLOGY_POINT_VALUES). */
    uint32_t valueRows;
} LiberaGpuTopologyInfo;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuParticleField {
    uint32_t structSize;
    uint32_t field, channel, customOffset, customWidth;
    uint32_t dims[3];
    double boxMin[3], cell;
} LiberaGpuParticleField;

/* A force graph node of a fluid (z is 0 for Fluid 2D). */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuFluidForce {
    uint32_t kind;
    float x, y, z, strength, frequency;
    uint32_t seed, octaves, inputA, inputB;
    float roughness, animationSpeed;
} LiberaGpuFluidForce;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuFluid2DSettings {
    uint32_t structSize;
    uint32_t version, width, height, pressureIterations, maximumSubsteps, sourceEnabled;
    uint32_t sourceSetsSpeed; /* 1: what is inside the source has its velocity; 0: it only pours */
    uint32_t model;
    float domainWidth, domainHeight, maximumStep, velocityDissipation, densityDissipation;
    float sourceX, sourceY, sourceRadius, sourceDensity, sourceVelocityX, sourceVelocityY, buoyancy, vorticity;
    float gravity, initialWaterDepth, maximumWaterSpeed, fuelBurnRate, ignitionTemperature, heatYield, coolingRate,
        sourceTemperature;
    float colorR, colorG, colorB, colorA;
    float exposureCompensation; /* 0..1: how much of the camera's exposure is taken out again (0 follows it) */
    float fieldDepth; /* as a Field: how thick across its plane, in domain metres (0: any distance) */
    float sourceRing; /* the source pours on a ring with this radius, in domain metres, sourceRadius to both sides of it (0: in a circle) */
    float drainX, drainY, drainRadius, drainStrength; /* the drain: so much of the fluid in its middle goes away in a second (0: none) */
    uint32_t forceCount;
    int32_t pushedBy;   /* the Field that pushes it: Field table index, -1 for none */
    uint32_t stepOrder; /* the fluids of an effect step by this number, 0..255 */
    uint32_t inLoop;    /* 1: it pushes itself, also through others, and reads the fluids of the frame before */
    LiberaGpuFluidForce forces[8];
} LiberaGpuFluid2DSettings;

/* The light on smoke and fire. Colours are linear, 0..1. */
typedef struct LiberaFluid3DLight {
    uint32_t source; /* 0 not lit, 1 the scene's light, 2 its own light */
    uint32_t coarse; /* 1: half the cells per axis in the light grid */
    float directionX, directionY, directionZ; /* its own light: towards it, along the axes of the box */
    float colorR, colorG, colorB, strength;
    float ambientR, ambientG, ambientB;
    float shadowStrength;                     /* 0..4 */
    float shadowR, shadowG, shadowB;          /* the part of the light that every shadow keeps */
    float through;                            /* 0..1: brighter with the light behind it */
    float smokeR, smokeG, smokeB;             /* the smoke of a fire */
    float fireStrength, fireReach;            /* reach: part of the shortest side of the box */
    uint32_t effectLights;                    /* 1: the lights of Light Renderers near it light it too (renderer/Light.h) */
} LiberaFluid3DLight;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuFluid3DSettings {
    uint32_t structSize;
    uint32_t version, model, width, height, depth, pressureIterations, maximumSubsteps, sourceEnabled;
    uint32_t sourceSetsSpeed; /* 1: what is inside the source has its velocity; 0: it only pours */
    uint32_t marchSteps;
    float domainWidth, domainHeight, domainDepth, maximumStep, velocityDissipation, densityDissipation, buoyancy, vorticity;
    float sourceX, sourceY, sourceZ, sourceRadius, sourceAmount, sourceVelocityX, sourceVelocityY, sourceVelocityZ;
    float fuelBurnRate, ignitionTemperature, heatYield, coolingRate, sourceTemperature;
    float gravity, initialWaterLevel, maximumWaterSpeed;
    float colorR, colorG, colorB, colorA, absorption, emission, foam, publishThreshold;
    float exposureCompensation; /* 0..1: how much of the camera's exposure is taken out again (0 follows it) */
    uint32_t forceCount;
    int32_t pushedBy;   /* the Field that pushes it: Field table index, -1 for none */
    uint32_t stepOrder; /* the fluids of an effect step by this number, 0..255 */
    uint32_t inLoop;    /* 1: it pushes itself, also through others, and reads the fluids of the frame before */
    LiberaGpuFluidForce forces[8];
    LiberaFluid3DLight light;
    float sourceSeconds; /* the source stops after this time of the simulation; 0: never */
    int32_t filledBy;    /* the Field that gives a smoke its shape: Field table index, -1 for none */
    float fillAmount, fillErosion, fillErosionSize; /* the density where that Field is 1; how much noise eats from the edge (0..1); its size in metres */
    uint32_t still;      /* 1: only that shape. Nothing moves, and it is made again only when the shape changes */
} LiberaGpuFluid3DSettings;

/* A Fluid 2D or Fluid 3D program (libera_gpu_payload_fluid). The coarse Fluid Field grids (for the CPU, and the finer one
   for GPU readers) are set when its tag count is above 0. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuFluidInfo {
    uint32_t structSize;
    uint32_t flags; /* LIBERA_GPU_FLUID_* */
    uint8_t nodeId[16];
    double sizeScale; /* Fluid 2D */
    uint8_t drawMatrixRows[4][16];
    uint32_t fieldTagCount, fieldFactor, fieldDims[3];
    uint32_t fieldSourceTagCount, fieldSourceSlots, reserved0; /* Fluid 3D */
    double fieldBoxMin[3], fieldBoxSize[3];
    double fieldSourceCell;
    double fieldGpuBoxMin[3], fieldGpuBoxSize[3];
    uint32_t fieldGpuDims[3];
    uint32_t surfaceEventCount; /* Fluid 3D: Point Sets that its water fills (libera_gpu_payload_fluid3d_events) */
} LiberaGpuFluidInfo;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuGeneratedDrawBinding {
    uint32_t structSize;
    uint8_t nodeId[16], producer[16];
    int32_t slot, association, index;
    uint32_t output; /* LIBERA_GPU_OUTPUT_* */
} LiberaGpuGeneratedDrawBinding;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuAncestorProducer {
    uint32_t structSize;
    uint8_t nodeId[16];
    uint32_t kind; /* LIBERA_GPU_PRODUCER_* */
    uint32_t hasContainer;
    uint8_t container[16];
} LiberaGpuAncestorProducer;

/* Reads one scope: gpu is its LFGE block (LIBERA_SPAWNABLE_GPU). Either span may be empty (NULL with 0 bytes). On failure *outPayload is 0 and, when message is given,
   the reason (UTF-8, NUL-terminated, truncated to capacity) is written there. featureLevel: as in libera_render_describe. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_read(
    const uint8_t* gpu, uint64_t gpuBytes, const uint8_t* renderConfiguration, uint64_t renderConfigurationBytes, uint32_t featureLevel,
    LiberaGpuPayloadHandle* outPayload, char* message, uint64_t messageCapacity);
/* #394: the same for a scope of the package that a host plays, as libera_spawnable_host_render_description. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_payload(
    LiberaSpawnableHostHandle host, uint32_t scope, uint32_t featureLevel, LiberaGpuPayloadHandle* outPayload,
    char* message, uint64_t messageCapacity);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_gpu_payload_destroy(LiberaGpuPayloadHandle payload);
/* #579: the compute programs that the effect of a host needs, in all of its scopes, to compile them while the game loads. outKernels has
   one word for each module (GpuWork.h, LIBERA_GPU_WORK_MODULE_...), with a bit for each kernel; 0: not needed. It may have bits for more
   kernels than there are. Draw shaders are the engine's. */
enum {
    LIBERA_GPU_PROGRAMS_CPU_DRAWS = 1,     /* the Render Graphs of CPU sprites and models run on the GPU */
    LIBERA_GPU_PROGRAMS_BATCHES = 2,       /* and those of several effects in one dispatch */
    LIBERA_GPU_PROGRAMS_CPU_TOPOLOGIES = 4, /* the ribbons of CPU particles are built on the GPU */
    LIBERA_GPU_PROGRAMS_STRIP_PIXELS = 8   /* a Procedural Material runs in the pixels of a GPU ribbon's strip, not on a surface made of it */
};
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_programs(
    LiberaSpawnableHostHandle host, uint32_t featureLevel, uint32_t options, uint32_t outKernels[], uint32_t count);
/* #579: what a development build writes once for an effect asset that plays before its shaders were prepared. asset and call (what prepares
   it in your engine) are UTF-8 with a NUL. outByteCount gets the size without a terminator, 0: the effect has nothing to compile;
   destination null asks for the size only. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_unprepared_text(
    LiberaSpawnableHostHandle host, uint32_t featureLevel, const char* asset, const char* call,
    uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_info(
    LiberaGpuPayloadHandle payload, LiberaGpuPayloadInfo* outInfo);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_program(
    LiberaGpuPayloadHandle payload, uint32_t program, LiberaGpuProgramInfo* outInfo);
/* #274: the stable name of a LIBERA_GPU_BATCH_FALLBACK_* value ("batch", "topology", ...; "unknown" otherwise). */
LIBERA_INTEROP_API const char* LIBERA_INTEROP_CALL libera_gpu_batch_fallback_name(uint32_t fallback);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_kernel(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t stage, LiberaGpuKernelInfo* outInfo);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_resource(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t resource, LiberaGpuResourceInfo* outInfo);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t renderer, LiberaGpuRendererInfo* outInfo);
/* A renderer's LIBERA_DRAW_LIST_*INPUTS / *MATERIALS / *TEXTURES entries and their strings, as
   libera_render_description_draw_input / _resource / _list_string. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer_input(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t renderer, uint32_t list, uint32_t index, LiberaDrawInput* outInput);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer_resource(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t renderer, uint32_t list, uint32_t index,
    LiberaDrawResource* outResource);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer_list_string(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t renderer, uint32_t list, uint32_t index, uint32_t part,
    uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t draw, LiberaGpuTopologyInfo* outInfo);
/* #146/#185 the quality / LOD entry a GPU renderer (kind 0) or topology draw (kind 1) names in its target (the scope's
   drawLevels, asked with libera_lod_* of renderer/Draw.h); LIBERA_LOD_NO_LEVELS
   (-1) = every tier and band. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_draw_levels_entry(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t kind, uint32_t index, int32_t* outEntry);
/* #181: a topology draw's Engine Material entries (LIBERA_DRAW_LIST_INPUTS / MATERIALS / TEXTURES only), as the renderer_*
   functions. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology_input(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t draw, uint32_t list, uint32_t index, LiberaDrawInput* outInput);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology_resource(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t draw, uint32_t list, uint32_t index,
    LiberaDrawResource* outResource);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology_list_string(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t draw, uint32_t list, uint32_t index, uint32_t part,
    uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
/* volume 0: Fluid 2D, 1: Fluid 3D. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_fluid(
    LiberaGpuPayloadHandle payload, uint32_t volume, uint32_t fluid, LiberaGpuFluidInfo* outInfo);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_fluid2d_settings(
    LiberaGpuPayloadHandle payload, uint32_t fluid, LiberaGpuFluid2DSettings* outSettings);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_fluid3d_settings(
    LiberaGpuPayloadHandle payload, uint32_t fluid, LiberaGpuFluid3DSettings* outSettings);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_generated_draw_binding(
    LiberaGpuPayloadHandle payload, uint32_t index, LiberaGpuGeneratedDrawBinding* outBinding);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_ancestor_producer(
    LiberaGpuPayloadHandle payload, uint32_t index, LiberaGpuAncestorProducer* outProducer);
/* A LIBERA_GPU_STRING_*: owner is the program (or 0), index and part as the enum says. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_string(
    LiberaGpuPayloadHandle payload, uint32_t which, uint32_t owner, uint32_t index, uint32_t part, uint8_t destination[],
    uint64_t capacity, uint64_t* outByteCount);
/* A LIBERA_GPU_VALUES_* list: capacity counts elements of its type; *outCount is the list length. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_values(
    LiberaGpuPayloadHandle payload, uint32_t which, uint32_t owner, uint32_t index, void* destination, uint64_t capacity,
    uint64_t* outCount);

/* The same text (UTF-8, ends with NUL) and the same list where they lie: they stay as they are until you release the payload, and any thread may read
   them. So keep the handle and copy neither (docs/design/foundation-2.md section 2.2, step F1). A list that is empty has no address.
   LIBERA_GPU_VALUES_RENDERER_MATERIAL_PARAMETERS is put together by libera_gpu_payload_values and lies nowhere: INVALID_ARGUMENT. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_text(
    LiberaGpuPayloadHandle payload, uint32_t which, uint32_t owner, uint32_t index, uint32_t part, const uint8_t** outText,
    uint64_t* outByteCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_list(
    LiberaGpuPayloadHandle payload, uint32_t which, uint32_t owner, uint32_t index, const void** outValues, uint64_t* outCount);

/* #327: the operators of the project's own shaders, from the list that "LiberaFxConverter shaders --project" writes beside
   them. For the whole process: payloads read afterwards may use them, and a payload read before keeps the numbers it got.
   NULL with 0 bytes: none, only the shipped shaders run. On failure nothing changes and message says why, as above. No JSON is read (#589). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_set_project_operators(
    const uint8_t* block, uint64_t byteCount, char* message, uint64_t messageCapacity);
/* What the same list was made from, to know that it fits before it is used: the hash of the shipped shader's text, and the hash of the
   list itself. Texts end with NUL; 65 and 9 bytes are enough. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_project_shaders_identity(
    const uint8_t* block, uint64_t byteCount, char* shipped, uint64_t shippedCapacity, char* table, uint64_t tableCapacity,
    char* message, uint64_t messageCapacity);
/* #327: the log line for a program that runs functions of a node pack which changed since its export (gpu_payload::
   nodePackNotice), with the name the engine gives the effect; empty when they did not change. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_node_pack_notice(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t index, const char* effect, uint8_t destination[],
    uint64_t capacity, uint64_t* outByteCount);

/* #291: one operation of the GPU interpreter that reads only its operands, computed by the shader source itself
   (GpuShared/GpuInterpreterCore.lsl LiberaGpuPureOperation with GpuSupport.lsl, LiberaMath.lsl and Random.lsl, compiled
   into this library): the GPU's value, which the tools and the engine GPU references compare with. instruction: the
   packet's eight words (op | type << 16, destination, a, b, c, d, aux, integer); an operand reference carries its
   value type in bits 24-27. operands: a, b, c and d, four words each. constants: the packet's constant pool (Curve LUT
   reads its table there). LIBERA_INVALID_ARGUMENT for an operation that needs the particle, the globals, the outputs
   or a resource. A GPU may round differently (fused multiply-add, approximate reciprocal square root), so compare
   with a tolerance, not bits. A tools-only export: built when the library is built from a checkout (the .lsl sources
   are there); an engine SDK's copy of Core does not export it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pure_operation(const uint32_t instruction[8],
    const uint32_t operands[16], const uint32_t* constants, uint32_t constantWords, uint32_t result[4]);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_GPU_H */
