#ifndef LIBERAFX_INTEROP_GPU_PAYLOAD_H
#define LIBERAFX_INTEROP_GPU_PAYLOAD_H

/* #139 GPU payloads through the C ABI: the C view of liberafx/gpu/LbGpuPayload.h. Core reads one scope's packaged GPU
   JSON (libera_spawnable_host_copy_root_payload / copy_template_payload: GPU containers, GPU programs and the render
   configuration) once, applies every engine-neutral rule, and the host reads plain values back: validated LGPK
   packets, resources, renderers, topology draws, fluids and bindings. Textures, materials and meshes stay identity
   strings the engine resolves. Field meanings and rules are documented on the C++ structs.

   Structs that may grow start with structSize: set it to sizeof(...) before the call; Core writes only the fields
   that fit. Strings are copied as UTF-8 without a NUL: query with destination NULL / capacity 0 for the byte count
   (LIBERA_INSUFFICIENT_WORK when the buffer is too small, nothing written). Values lists count elements the same
   way. A payload is immutable and may be read from any thread; destroy it once. */

#include "liberafx/LbInterop.h"
#include "liberafx/LbInteropDrawDescription.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LiberaGpuPayload* LiberaGpuPayloadHandle;

enum { LIBERA_GPU_STAGE_SPAWN = 0, LIBERA_GPU_STAGE_UPDATE = 1 };
enum { LIBERA_GPU_RESOURCE_TEXTURE2D = 0, LIBERA_GPU_RESOURCE_FLOW_MAP2D = 1, LIBERA_GPU_RESOURCE_FIELD2D = 2,
    LIBERA_GPU_RESOURCE_SCENE_DEPTH = 3 };
/* The fluid output a generated resource or draw binding reads. */
enum { LIBERA_GPU_OUTPUT_NONE = 0, LIBERA_GPU_OUTPUT_DYE = 1, LIBERA_GPU_OUTPUT_COLOR = 2, LIBERA_GPU_OUTPUT_FIELD = 3,
    LIBERA_GPU_OUTPUT_VOLUME = 4 };
enum { LIBERA_GPU_RENDERER_SPRITE = 0, LIBERA_GPU_RENDERER_MODEL = 1, LIBERA_GPU_RENDERER_METABALL = 2,
    LIBERA_GPU_RENDERER_DECAL = 3 /* #175: Render Graph rows read back, one engine decal per live particle */ };
enum { LIBERA_GPU_TOPOLOGY_CHAIN = 0, LIBERA_GPU_TOPOLOGY_TRAIL = 1, LIBERA_GPU_TOPOLOGY_RADIAL = 2,
    LIBERA_GPU_TOPOLOGY_SPATIAL = 3, LIBERA_GPU_TOPOLOGY_SHORTEST_PATH = 4, LIBERA_GPU_TOPOLOGY_PROPAGATION = 5,
    LIBERA_GPU_TOPOLOGY_SEQUENTIAL = 6, LIBERA_GPU_TOPOLOGY_CUSTOM = 7 };
enum { LIBERA_GPU_PRODUCER_FLUID2D = 0, LIBERA_GPU_PRODUCER_FLUID3D = 1 };

/* Optional parts (the flags of the info structs). */
enum {
    LIBERA_GPU_PROGRAM_HAS_SPAWN_RATE = 1u << 0,
    LIBERA_GPU_PROGRAM_DYNAMIC_SPAWN_RATE = 1u << 1,
    LIBERA_GPU_PROGRAM_HAS_CONSTRAINTS = 1u << 2,
    LIBERA_GPU_PROGRAM_HAS_FIELD_SOURCE = 1u << 3,
    LIBERA_GPU_PROGRAM_HAS_DRAW_MATRIX = 1u << 4,
    LIBERA_GPU_PROGRAM_HAS_EMITTER_MATRIX = 1u << 5,
    LIBERA_GPU_PROGRAM_HAS_DISCONTINUITY = 1u << 6,
    LIBERA_GPU_PROGRAM_HAS_BURST_TRIGGER = 1u << 7,
    LIBERA_GPU_PROGRAM_HAS_EVENT_SPAWN = 1u << 8 /* #212: eventSpawnSet / eventSpawnPerEvent, the ring lives on the GPU */
};
enum {
    LIBERA_GPU_RESOURCE_GENERATED = 1u << 0,
    LIBERA_GPU_RESOURCE_HAS_FLOW_MAP = 1u << 1,
    LIBERA_GPU_RESOURCE_HAS_FIELD = 1u << 2,
    LIBERA_GPU_RESOURCE_FIELD_VOLUME = 1u << 3
};
enum {
    LIBERA_GPU_RENDERER_FRAME_BLEND = 1u << 0,
    LIBERA_GPU_RENDERER_HAS_SPRITE_ANIMATION = 1u << 1,
    LIBERA_GPU_RENDERER_HAS_PROCEDURAL_MATERIAL = 1u << 2,
    LIBERA_GPU_RENDERER_HAS_PROCEDURAL_TEXTURE = 1u << 3,
    LIBERA_GPU_RENDERER_HAS_MODEL = 1u << 4,
    LIBERA_GPU_RENDERER_MODEL_BILLBOARD = 1u << 5,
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
    LIBERA_GPU_TOPOLOGY_DIRECT = 1u << 14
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
    LIBERA_GPU_STRING_CANONICAL_JSON = 3,            /* program */
    LIBERA_GPU_STRING_KERNEL_ID = 4,                 /* program, index = stage */
    LIBERA_GPU_STRING_KERNEL_FLOW_MAP_RESOURCE = 5,  /* program, index = stage, part = entry */
    LIBERA_GPU_STRING_RESOURCE_ID = 6,               /* program, index = resource */
    LIBERA_GPU_STRING_RESOURCE_PATH = 7,             /* program, index = resource (empty when generated) */
    LIBERA_GPU_STRING_RESOURCE_PROVIDER_OUTPUT = 8,  /* program, index = resource (Field2D) */
    LIBERA_GPU_STRING_RENDERER_FLOW_ID = 9,          /* program, index = renderer */
    LIBERA_GPU_STRING_RENDERER_MATERIAL = 10,        /* program, index = renderer */
    LIBERA_GPU_STRING_RENDERER_TARGET_SLOT = 11,     /* program, index = renderer */
    LIBERA_GPU_STRING_RENDERER_MODEL_ASSET = 12,     /* program, index = renderer */
    LIBERA_GPU_STRING_RENDERER_JSON = 13,            /* program, index = renderer: the binding object as JSON */
    LIBERA_GPU_STRING_TOPOLOGY_MATERIAL = 14,        /* program, index = topology draw: builtin:default-ribbon, builtin:engine-material or builtin:procedural-material */
    LIBERA_GPU_STRING_TOPOLOGY_TARGET_SLOT = 15,     /* program, index = topology draw */
    LIBERA_GPU_STRING_FIELD_SOURCE_TAG = 16,         /* program, part = tag */
    LIBERA_GPU_STRING_FLUID2D_MATERIAL = 17,         /* index = Fluid 2D */
    LIBERA_GPU_STRING_FLUID2D_FIELD_TAG = 18,        /* index = Fluid 2D, part = tag */
    LIBERA_GPU_STRING_FLUID3D_SOURCE_TAG = 19,       /* index = Fluid 3D, part = tag */
    LIBERA_GPU_STRING_FLUID3D_FIELD_TAG = 20,        /* index = Fluid 3D, part = tag */
    LIBERA_GPU_STRING_GENERATED_DRAW_NAME = 21,      /* index = generated draw binding */
    LIBERA_GPU_STRING_RENDERER_MATERIAL_PARAMETER = 22 /* #300 program, index = renderer, part = block: its full name or empty */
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
    LIBERA_GPU_VALUES_RENDERER_MATERIAL_PARAMETERS = 8 /* #300 LiberaMaterialParameterBlock: program, index = renderer */
};

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuPayloadInfo {
    uint32_t structSize;
    uint32_t containerCount, programCount, fluid2DCount, fluid3DCount;
    uint32_t generatedDrawBindingCount, ancestorProducerCount, parentScopeCount;
    uint32_t sortGroupCount;
    int32_t sortGroupGlobalOrder[16];
} LiberaGpuPayloadInfo;

/* #274: liberafx/gpu/LbGpuBatch.h gpu_batch::Fallback. */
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
    uint32_t capacity, customFloatStride;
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
    uint32_t pointSetPublishCount, reserved1; /* #140 */
    /* #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): K children per event of the Event Points set at scope
       index eventSpawnSet. The engine creates SpawnState (16 words) and runs PrepareSpawn before the Spawn packet. */
    uint32_t eventSpawnSet, eventSpawnPerEvent;
} LiberaGpuProgramInfo;

/* #193: links come from the program's link topologies (LIBERA_GPU_TOPOLOGY_LINKS); restScaleOffset and tensionOffset
   are 0xffffffff when the program has no RestScale or Tension attribute. shapes: shapeCount Constraint
   Shapes of eight floats as GpuConstraint.lsl reads them (center and kind, size and 0); collideRadius (metres) and
   collideFriction (the share of the sliding a substep takes) count for all of them. linkWordsPerParticle: the Links buffer holds 4 header words, then this many a slot. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuConstraints {
    uint32_t structSize;
    uint32_t iterations, substeps;
    float compliance, bendCompliance, damping, breakStretch;
    float collideRadius, collideFriction;
    uint32_t shapeCount;
    float shapes[64];
    uint32_t idOffset, prevOffset, linkOffset, restOffset, invMassOffset, restScaleOffset, tensionOffset;
    uint32_t scratchFloat4PerParticle, linkWordsPerParticle;
} LiberaGpuConstraints;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuKernelInfo {
    uint32_t structSize;
    uint32_t instructions, registers, threadsX, dispatchGroupsX, flowMapResourceCount;
    uint32_t packetBytes;
} LiberaGpuKernelInfo;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuResourceInfo {
    uint32_t structSize;
    uint32_t kind, slot, flags; /* LIBERA_GPU_RESOURCE_* */
    uint32_t stages;            /* bit 0 Spawn, bit 1 Update */
    uint32_t output;            /* LIBERA_GPU_OUTPUT_* of a generated resource */
    uint8_t producer[16];
    /* FlowMap2D: axes 0 X, 1 Y, 2 Z */
    uint32_t axisU, axisV;
    double worldMinimumU, worldMaximumU, worldMinimumV, worldMaximumV;
    /* Field2D: liberafx::field enums */
    uint32_t semantic, valueType, unit, sampling, outOfBounds, channel, components, encoding;
    double defaultValue[4];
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
    uint8_t proceduralMaterial[16], proceduralTexture[16], proceduralModel[16];
    /* List lengths (LIBERA_DRAW_LIST_MATERIALS .. MODEL_INPUTS) */
    uint32_t materialCount, textureCount, inputCount, modelMaterialCount, modelTextureCount, modelInputCount;
    uint32_t sortMode; /* #168 0 none, 1 view depth, 2 distance, 3 oldest first, 4 youngest first */
    uint32_t reserved;
    /* #175 Decal: surfaces tilted further (degrees) from the box's Y Axis get no decal; 180 = all. */
    double decalMaxAngle;
    /* #219 Sprite with the built-in default material: soft particle distance, camera fade start and length (metres). */
    double softDistance, cameraFadeStart, cameraFadeLength;
    /* #226 the sort method (0 exact, 1 cells, 2 buckets over the Fixed bounds box) and its resolution. */
    uint32_t sortMethod, sortResolution;
    /* #285 why the renderer depends on the camera (LIBERA_VIEW_DEPENDENT_* bits, LbInteropDrawDescription.h); 0 = evaluate
       once and share between cameras. */
    uint32_t viewDependent, reserved1;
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
    uint32_t viewDependent, reserved1;
} LiberaGpuTopologyInfo;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuParticleField {
    uint32_t structSize;
    uint32_t field, channel, customOffset, customWidth;
    uint32_t dims[3];
    double boxMin[3], cell;
} LiberaGpuParticleField;

/* #140 a Point Set the program publishes (docs/design/gpu-point-set-sources.md): scope table index `set`, from the
   particles (topology = 0xffffffff) or topology draw `topology` (publish-only); the region's point and primitive
   capacities, the element count the publish kernels walk (slots) and the snapshot's region and scratch words.
   #175 events: Event Points kinds (1 deaths | 2 Emit Event; 0 = the live particles). With events the kernels walk the
   system's Events buffer (2 x capacity particle copies; slots = 2 x capacity) with Source.w = events. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuPointSetPublish {
    uint32_t structSize;
    uint32_t set, topology, points, primitives, slots, regionWords, scratchWords, events;
} LiberaGpuPointSetPublish;

/* A force graph node of a fluid (z is 0 for Fluid 2D). */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuFluidForce {
    uint32_t kind;
    float x, y, z, strength, frequency;
    uint32_t seed, octaves, inputA, inputB;
    float roughness, animationSpeed;
} LiberaGpuFluidForce;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuFluidWorldForce {
    int32_t fieldIndex;
    uint32_t output;
    float strength;
} LiberaGpuFluidWorldForce;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuFluid2DSettings {
    uint32_t structSize;
    uint32_t version, width, height, pressureIterations, maximumSubsteps, sourceEnabled, model;
    float domainWidth, domainHeight, maximumStep, velocityDissipation, densityDissipation;
    float sourceX, sourceY, sourceRadius, sourceDensity, sourceVelocityX, sourceVelocityY, buoyancy, vorticity;
    float gravity, initialWaterDepth, maximumWaterSpeed, fuelBurnRate, ignitionTemperature, heatYield, coolingRate,
        sourceTemperature;
    float colorR, colorG, colorB, colorA;
    uint32_t forceCount, worldForceCount;
    LiberaGpuFluidForce forces[8];
    LiberaGpuFluidWorldForce worldForces[4];
} LiberaGpuFluid2DSettings;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuFluid3DSettings {
    uint32_t structSize;
    uint32_t version, model, width, height, depth, pressureIterations, maximumSubsteps, sourceEnabled, marchSteps;
    float domainWidth, domainHeight, domainDepth, maximumStep, velocityDissipation, densityDissipation, buoyancy, vorticity;
    float sourceX, sourceY, sourceZ, sourceRadius, sourceAmount, sourceVelocityX, sourceVelocityY, sourceVelocityZ;
    float fuelBurnRate, ignitionTemperature, heatYield, coolingRate, sourceTemperature;
    float gravity, initialWaterLevel, maximumWaterSpeed;
    float colorR, colorG, colorB, colorA, absorption, emission, foam, publishThreshold;
    uint32_t forceCount, worldForceCount;
    LiberaGpuFluidForce forces[8];
    LiberaGpuFluidWorldForce worldForces[4];
} LiberaGpuFluid3DSettings;

/* A Fluid 2D or Fluid 3D program (libera_gpu_payload_fluid). The coarse Fluid Field grid is set when its tag count
   is above 0. */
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
} LiberaGpuFluidInfo;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuGeneratedDrawBinding {
    uint32_t structSize;
    uint8_t nodeId[16], producer[16];
    int32_t slot, association, index;
    uint32_t output; /* LIBERA_GPU_OUTPUT_* */
    uint32_t mainTexture;
} LiberaGpuGeneratedDrawBinding;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuAncestorProducer {
    uint32_t structSize;
    uint8_t nodeId[16];
    uint32_t kind; /* LIBERA_GPU_PRODUCER_* */
    uint32_t hasContainer;
    uint8_t container[16];
} LiberaGpuAncestorProducer;

/* Reads one scope. Any span may be empty (NULL with 0 bytes). On failure *outPayload is 0 and, when message is given,
   the reason (UTF-8, NUL-terminated, truncated to capacity) is written there. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_read(
    const uint8_t* containers, uint64_t containerBytes, const uint8_t* programs, uint64_t programBytes,
    const uint8_t* renderConfiguration, uint64_t renderConfigurationBytes, LiberaGpuPayloadHandle* outPayload,
    char* message, uint64_t messageCapacity);
/* Reads one GPU program delivery on its own (a programs[i].delivery object or a standalone .lfxgpu bundle;
   gpu_payload::readGpuProgram): the payload holds that program only, without containers, fluids or bindings. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_read_program(
    const uint8_t* delivery, uint64_t deliveryBytes, LiberaGpuPayloadHandle* outPayload, char* message,
    uint64_t messageCapacity);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_gpu_payload_destroy(LiberaGpuPayloadHandle payload);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_info(
    LiberaGpuPayloadHandle payload, LiberaGpuPayloadInfo* info);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_program(
    LiberaGpuPayloadHandle payload, uint32_t program, LiberaGpuProgramInfo* info);
/* #274: the stable name of a LIBERA_GPU_BATCH_FALLBACK_* value ("batch", "topology", ...; "unknown" otherwise). */
LIBERA_INTEROP_API const char* LIBERA_INTEROP_CALL libera_gpu_batch_fallback_name(uint32_t fallback);
/* LIBERA_INVALID_ARGUMENT when the program has no constraints. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_constraints(
    LiberaGpuPayloadHandle payload, uint32_t program, LiberaGpuConstraints* constraints);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_kernel(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t stage, LiberaGpuKernelInfo* info);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_resource(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t resource, LiberaGpuResourceInfo* info);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t renderer, LiberaGpuRendererInfo* info);
/* A renderer's LIBERA_DRAW_LIST_*INPUTS / *MATERIALS / *TEXTURES entries and their strings, as
   libera_render_description_draw_input / _resource / _list_string. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer_input(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t renderer, uint32_t list, uint32_t index, LiberaDrawInput* input);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer_resource(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t renderer, uint32_t list, uint32_t index,
    LiberaDrawResource* resource);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer_list_string(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t renderer, uint32_t list, uint32_t index, uint32_t part,
    uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t draw, LiberaGpuTopologyInfo* info);
/* #146/#185 the quality / LOD entry a GPU renderer (kind 0) or topology draw (kind 1) names in its target (the scope's
   drawLevels, read with libera_render_description_level on the scope's render description); LIBERA_LOD_NO_LEVELS
   (-1) = every tier and band. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_draw_levels_entry(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t kind, uint32_t index, int32_t* outEntry);
/* #181: a topology draw's Engine Material entries (LIBERA_DRAW_LIST_INPUTS / MATERIALS / TEXTURES only), as the renderer_*
   functions. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology_input(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t draw, uint32_t list, uint32_t index, LiberaDrawInput* input);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology_resource(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t draw, uint32_t list, uint32_t index,
    LiberaDrawResource* resource);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology_list_string(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t draw, uint32_t list, uint32_t index, uint32_t part,
    uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_particle_field(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t index, LiberaGpuParticleField* field);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_point_set_publish(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t index, LiberaGpuPointSetPublish* publish);
/* volume 0: Fluid 2D, 1: Fluid 3D. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_fluid(
    LiberaGpuPayloadHandle payload, uint32_t volume, uint32_t fluid, LiberaGpuFluidInfo* info);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_fluid2d_settings(
    LiberaGpuPayloadHandle payload, uint32_t fluid, LiberaGpuFluid2DSettings* settings);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_fluid3d_settings(
    LiberaGpuPayloadHandle payload, uint32_t fluid, LiberaGpuFluid3DSettings* settings);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_generated_draw_binding(
    LiberaGpuPayloadHandle payload, uint32_t index, LiberaGpuGeneratedDrawBinding* binding);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_ancestor_producer(
    LiberaGpuPayloadHandle payload, uint32_t index, LiberaGpuAncestorProducer* producer);
/* A LIBERA_GPU_STRING_*: owner is the program (or 0), index and part as the enum says. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_string(
    LiberaGpuPayloadHandle payload, uint32_t which, uint32_t owner, uint32_t index, uint32_t part, uint8_t* destination,
    uint64_t capacity, uint64_t* outByteCount);
/* A LIBERA_GPU_VALUES_* list: capacity counts elements of its type; *outCount is the list length. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_values(
    LiberaGpuPayloadHandle payload, uint32_t which, uint32_t owner, uint32_t index, void* destination, uint64_t capacity,
    uint64_t* outCount);

#ifdef __cplusplus
}
#endif
#endif
