#ifndef LIBERAFX_RENDERER_PROCEDURAL_H
#define LIBERAFX_RENDERER_PROCEDURAL_H

/* LIBERA FX C interface: Procedural models and pixels, their resources and adapters, and particle material values. */

#include "liberafx/Base.h"
#include "liberafx/renderer/Draw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

struct LiberaProceduralModelVertex; /* Renderer.h */
typedef struct LiberaCpuParticleMaterialValues { float standard[4], color[4], custom[16]; } LiberaCpuParticleMaterialValues;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaCpuParticleMaterialValues* values,
    uint32_t capacity, uint32_t* written);
/* customSlots is NULL (identity) or 16 source slot indices for renderer-local packing. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material_mapped(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t customSlots[16],
    LiberaCpuParticleMaterialValues* values, uint32_t capacity, uint32_t* written);
/* Caller owns capacity * slotCount floats. Both count and capacity are explicit. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_custom_texture_layout(
    uint64_t particles, uint32_t channels, uint32_t maxDimension,
    uint32_t* width, uint32_t* height, uint64_t* floats);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material_custom(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t* slots, uint32_t slotCount,
    float* values, uint32_t capacity, uint32_t* written);

enum LiberaProceduralShape {
    LIBERA_SHAPE_RIBBON, LIBERA_SHAPE_SLASH, LIBERA_SHAPE_SPIRAL, LIBERA_SHAPE_WAVE,
    LIBERA_SHAPE_RING, LIBERA_SHAPE_ARC, LIBERA_SHAPE_DISK, LIBERA_SHAPE_TORUS,
    LIBERA_SHAPE_CYLINDER, LIBERA_SHAPE_CONE, LIBERA_SHAPE_FLARE, LIBERA_SHAPE_SPHERE,
    LIBERA_SHAPE_HEMISPHERE, LIBERA_SHAPE_CAPSULE, LIBERA_SHAPE_PLANE, LIBERA_SHAPE_BOX,
    LIBERA_SHAPE_CROSS, LIBERA_SHAPE_SPIKE, LIBERA_SHAPE_LEAF, LIBERA_SHAPE_SWIRL,
    LIBERA_SHAPE_FLAME_RING, LIBERA_SHAPE_DOUBLE_HELIX, LIBERA_SHAPE_COIL, LIBERA_SHAPE_KNOT,
    LIBERA_SHAPE_COUNT
};

enum LiberaProceduralModifierKind {
    LIBERA_MOD_TWIST, LIBERA_MOD_BEND, LIBERA_MOD_TAPER, LIBERA_MOD_WAVE,
    LIBERA_MOD_SWIRL, LIBERA_MOD_NOISE, LIBERA_MOD_ROUND, LIBERA_MOD_INFLATE,
    LIBERA_MOD_TRANSFORM, LIBERA_MOD_MIRROR, LIBERA_MOD_ARRAY, LIBERA_MOD_SUBDIVIDE,
    LIBERA_MOD_SOLIDIFY, LIBERA_MOD_COUNT
};

enum LiberaProceduralPivot {
    LIBERA_PIVOT_CENTER, LIBERA_PIVOT_BASE, LIBERA_PIVOT_TIP, LIBERA_PIVOT_ORIGIN,
    LIBERA_PIVOT_CUSTOM, LIBERA_PIVOT_START, LIBERA_PIVOT_END, LIBERA_PIVOT_VERTEX
};

enum {
    LIBERA_PROCEDURAL_VERSION = 1,
    LIBERA_PROCEDURAL_MAX_MODIFIERS = 16,
    LIBERA_PROCEDURAL_MAX_VERTICES = 65536,
    LIBERA_PROCEDURAL_MAX_TRIANGLES = 131072,
    LIBERA_PROCEDURAL_MAX_ANIMATED_VERTICES = 16384,
    LIBERA_PROCEDURAL_MAX_ANIMATED_TRIANGLES = 32768,
    LIBERA_PROCEDURAL_MAX_COPIES = 64,
    LIBERA_PROCEDURAL_MAX_SUBDIVISION = 3,
    LIBERA_PROCEDURAL_MAX_WORK_BYTES = 32 * 1024 * 1024,
    LIBERA_PROCEDURAL_CAPPED = 1,
    LIBERA_PROCEDURAL_TANGENTS = 2,
    LIBERA_PROCEDURAL_ANIMATED = 4,
    LIBERA_PROCEDURAL_ANIMATED_BASE = 8,
    LIBERA_MOD_ENABLED = 1,
    LIBERA_MOD_CUSTOM_PIVOT = 2,
    LIBERA_MOD_RADIAL_ARRAY = 4,
    LIBERA_MOD_MIRROR_KEEP_ORIGINAL = 8,
    LIBERA_MOD_ANIMATED = 16,
    LIBERA_PROCEDURAL_CHANGED_VERTICES = 1,
    LIBERA_PROCEDURAL_CHANGED_INDICES = 2,
    LIBERA_PROCEDURAL_CHANGED_BOUNDS = 4,
    LIBERA_PROCEDURAL_CHANGED_PIVOT = 8
};
/* Canonical local coordinates are Y-up. Angles in recipes are degrees.
   Shape, segment counts, flags and a modifier's kind and count are fixed when
   a plan is created. ANIMATED_BASE and a modifier's ANIMATED mark the numbers
   that may change while playing (liberafx/engine/Procedural/LbGeometryPlan.h). */
typedef struct LiberaProceduralModelDescriptor {
    uint32_t version, shape, segmentsU, segmentsV;
    float size[3];
    float innerRadius, sweepDegrees, turns, tubeRadius;
    uint32_t pivotMode, flags;
    float pivot[3];
    uint32_t maxVertices, maxTriangles, pivotVertex, reserved;
} LiberaProceduralModelDescriptor;

/* values[0..11] are kind-specific, values[12..14] are the optional local
   modifier pivot, and values[15] is reserved (zero). axis: 0=X, 1=Y, 2=Z.
   count is the fixed copy/subdivision/octave count. seed is an exact UInt32.
   Twist/Bend: angle. Taper: end scale. Wave: amplitude/frequency/phase/speed.
   Swirl: angle/radius. Noise: amplitude/frequency/phase/speed/roughness.
   Round: blend/radius. Inflate: distance.
   Transform/Array: translation.xyz, rotation.xyz, scale.xyz.
   Solidify: thickness/offset. Disabled modifiers retain their authored order. */
typedef struct LiberaProceduralModelModifier {
    uint32_t kind, axis, flags, count;
    uint32_t seed, reserved0, reserved1, reserved2;
    float values[16];
} LiberaProceduralModelModifier;

typedef struct LiberaProceduralModelVertex {
    float position[3], normal[3], tangent[4], uv[2], uv2[2], color[4];
} LiberaProceduralModelVertex;

/* The arrays belong to the instance and are valid until its next evaluate or
   release: copy them before giving them to asynchronous engine work. Positions
   are in source coordinates; apply -pivot exactly once, in the draw transform. */
typedef struct LiberaProceduralModelView {
    const LiberaProceduralModelVertex* vertices;
    const uint32_t* indices;
    uint32_t vertexCount, indexCount;
    uint64_t definitionId, vertexRevision, indexRevision;
    float boundsMin[3], boundsMax[3], pivot[3];
} LiberaProceduralModelView;

/* #192: a model from its LFGP packet (docs/design/geometry-plan.md), for hosts without C++. C++ code uses
   liberafx/engine/Procedural/LbGeometryPlan.h. One thread at a time. */
typedef struct LiberaGeometryPlanInstance LiberaGeometryPlanInstance;
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_create(
    const uint8_t* packet, uint32_t size, LiberaGeometryPlanInstance** instance);
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_evaluate(
    LiberaGeometryPlanInstance* instance, double time, uint32_t* changed);
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_view(
    const LiberaGeometryPlanInstance* instance, LiberaProceduralModelView* view);
LIBERA_PROCEDURAL_API void LIBERA_INTEROP_CALL libera_geometry_plan_release(LiberaGeometryPlanInstance* instance);

enum LiberaProceduralPixelKind {
    LIBERA_PIXEL_UV, LIBERA_PIXEL_CONSTANT, LIBERA_PIXEL_TIME, LIBERA_PIXEL_TRANSFORM_UV,
    LIBERA_PIXEL_LINEAR, LIBERA_PIXEL_RADIAL, LIBERA_PIXEL_RING, LIBERA_PIXEL_STRIPES,
    LIBERA_PIXEL_CHECKER, LIBERA_PIXEL_VALUE_NOISE, LIBERA_PIXEL_GRADIENT_NOISE,
    LIBERA_PIXEL_CELLULAR, LIBERA_PIXEL_CELL_EDGES, LIBERA_PIXEL_FRACTAL,
    LIBERA_PIXEL_RIDGED, LIBERA_PIXEL_CURL, LIBERA_PIXEL_WARP_UV, LIBERA_PIXEL_ADD,
    LIBERA_PIXEL_MULTIPLY, LIBERA_PIXEL_SUBTRACT, LIBERA_PIXEL_MIN, LIBERA_PIXEL_MAX,
    LIBERA_PIXEL_LERP, LIBERA_PIXEL_POWER, LIBERA_PIXEL_SATURATE, LIBERA_PIXEL_INVERT,
    LIBERA_PIXEL_SMOOTHSTEP, LIBERA_PIXEL_COLOR_RAMP, LIBERA_PIXEL_CHANNEL,
    LIBERA_PIXEL_ALPHA_MASK, LIBERA_PIXEL_TEXTURE_SAMPLE, LIBERA_PIXEL_OUTPUT,
    LIBERA_PIXEL_NORMAL_MAP,
    LIBERA_PIXEL_PARTICLE_NORMALIZED_AGE, LIBERA_PIXEL_PARTICLE_AGE,
    LIBERA_PIXEL_PARTICLE_LIFE, LIBERA_PIXEL_PARTICLE_SEED, LIBERA_PIXEL_PARTICLE_COLOR,
    LIBERA_PIXEL_PARTICLE_PARAM, LIBERA_PIXEL_FLIPBOOK_UV,
    LIBERA_PIXEL_COMPOSE_VECTOR2, LIBERA_PIXEL_COMPOSE_VECTOR3, LIBERA_PIXEL_COMPOSE_VECTOR4,
    /* The sprite renderer's flipbook (docs/design/sprite-materials.md), material only. SPRITE_FLIPBOOK samples
       texture slot values[0] at the current cell of input A's UV, crossfaded with the next cell by the blend;
       SPRITE_FLIPBOOK_UV gives one cell's UV (values[0]: 0 current, 1 next); SPRITE_TIME gives values[0]:
       0 phase, 1 frame position, 2 frame count, 3 blend. Without sprite data (the CPU reference, models) a
       cell is the whole texture and the values are zero. */
    LIBERA_PIXEL_SPRITE_FLIPBOOK, LIBERA_PIXEL_SPRITE_FLIPBOOK_UV, LIBERA_PIXEL_SPRITE_TIME,
    /* 46: a Procedural Material's RGBA output mapping (post-process.md section 1.4), generated by the compiler as
       the program's last operation: per channel c, values[c] is the source register (-1: constant), values[4 + c]
       its component (0..3) and values[8 + c] the constant. inputA and inputB are 0. */
    LIBERA_PIXEL_OUTPUT_CHANNELS,
    /* 47: builtin:distortion-ring's shock-wave ring offset (Shader SDK module Distortion) at inputA's UV:
       xy = the offset in the quad's UV directions times values[2] (strength), for a ring at values[0] (radius,
       0..2 of the quad's half size) with half width values[1] (> 0); zw = 0. */
    LIBERA_PIXEL_DISTORTION_RING,
    /* 48-49: the scene around a material pixel (docs/design/soft-particles.md), material only, scalar results.
       DEPTH_FADE (soft particle) is saturate(d / values[0]), d = how far the scene's depth lies behind the pixel
       along the view axis in metres, values[0] the fade distance (0 < values[0] <= 100). CAMERA_FADE is
       saturate((c - values[0]) / values[1]), c = the pixel's distance from the camera in metres, values[0] where
       the fade starts (0..10000), values[1] its length (0 < values[1] <= 10000). Where the scene depth or the camera
       is unknown (the CPU reference, texture bakes, render-target passes, an engine without a depth texture) the
       distance counts as far and the result is 1. */
    LIBERA_PIXEL_DEPTH_FADE, LIBERA_PIXEL_CAMERA_FADE,
    // The draw's LOD transition in the view it is drawn in (quality-lod.md 8.2.9): fade, progress, direction, 0.
    LIBERA_PIXEL_LOD_FADE,
    LIBERA_PIXEL_KIND_COUNT
};

enum {
    LIBERA_PIXEL_VERSION = 1,
    LIBERA_PIXEL_MAX_OPERATIONS = 32,
    LIBERA_PIXEL_MAX_OCTAVES = 8,
    LIBERA_PIXEL_MAX_TEXTURES = 4,
    LIBERA_PIXEL_MAX_RESOLUTION = 1024,
    LIBERA_PIXEL_DOMAIN_TEXTURE = 0,
    LIBERA_PIXEL_DOMAIN_MATERIAL = 1
};
/* A/B are zero (the incoming UV register) or one-based earlier op registers.
   Bounded opcodes select trusted shader behavior, never delivered shader text.
   values are three Float4 vectors, shared by HLSL, GLSL and the CPU oracle.
   ComposeVector3/4 use values[0/1] for Z/W's earlier source registers; each
   selected source contributes its X component. Unused output components are zero. */
typedef struct LiberaProceduralPixelOperation {
    uint32_t kind, inputA, inputB, seed;
    float values[12];
} LiberaProceduralPixelOperation;

typedef struct LiberaProceduralPixelProgram {
    uint32_t version, operationCount, outputRegister, domain;
} LiberaProceduralPixelProgram;

/* Shared render ABI: standard = normalized age, age, life, normalized seed.
   Named attributes occupy four Float4 blocks; absent particle data is zero. */
typedef struct LiberaParticleMaterialValues {
    float standard[4];
    float color[4];
    float custom[16];
} LiberaParticleMaterialValues;

/* CPU sampling is a numerical reference/explicit preview path, not normal
   animated texture playback. Animated Texture2D evaluation belongs on GPU.
   Material-only sample ops use a caller-supplied image sampler. */
typedef LiberaResult (LIBERA_INTEROP_CALL *LiberaProceduralPixelSampleTexture)(
    void* context, uint32_t slot, float u, float v, float rgba[4]);

LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_validate(
    const LiberaProceduralPixelProgram* program,
    const LiberaProceduralPixelOperation* operations, uint32_t operationCount,
    uint32_t* usesTime);

/* #341: the particle values a pixel program reads besides the colour, counted as a GPU ribbon's value rows
   (Core/Shared/Shaders/GpuShared/RibbonMaterialValues.lsl): 0 none, 1 standard, 2 Custom as well. */
LIBERA_PROCEDURAL_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_particle_rows(
    const LiberaProceduralPixelOperation* operations, uint32_t operationCount);

LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample(
    const LiberaProceduralPixelProgram* program,
    const LiberaProceduralPixelOperation* operations, uint32_t operationCount,
    float u, float v, double time, LiberaProceduralPixelSampleTexture sampleTexture,
    void* context, float rgba[4]);

LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle(
    const LiberaProceduralPixelProgram* program,
    const LiberaProceduralPixelOperation* operations, uint32_t operationCount,
    float u, float v, double time, LiberaProceduralPixelSampleTexture sampleTexture,
    void* context, const LiberaParticleMaterialValues* particle, float rgba[4]);
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle_custom(
    const LiberaProceduralPixelProgram* program,
    const LiberaProceduralPixelOperation* operations, uint32_t operationCount,
    float u, float v, double time, LiberaProceduralPixelSampleTexture sampleTexture,
    void* context, const LiberaParticleMaterialValues* particle, const float* extraCustom, uint32_t extraCount, float rgba[4]);

/* ---- Procedural resources (Procedural Model, Texture and Material nodes) ---- */

typedef struct LiberaProceduralAdapter* LiberaProceduralAdapterHandle;

enum { LIBERA_PROCEDURAL_KIND_MODEL = 0, LIBERA_PROCEDURAL_KIND_TEXTURE = 1, LIBERA_PROCEDURAL_KIND_MATERIAL = 2 };
/* Opaque and masked materials write depth and belong to the opaque scene; opaque ignores opacity. */
enum { LIBERA_PROCEDURAL_BLEND_ALPHA = 0, LIBERA_PROCEDURAL_BLEND_ADDITIVE = 1, LIBERA_PROCEDURAL_BLEND_OPAQUE = 2,
    LIBERA_PROCEDURAL_BLEND_MASKED = 3 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaProceduralResource {
    uint32_t structSize;
    uint32_t kind;                 /* LIBERA_PROCEDURAL_KIND_* */
    uint8_t nodeId[16];
    uint32_t resolution, blend;    /* texture and material resolution; material blend: LIBERA_PROCEDURAL_BLEND_* */
    uint32_t doubleSided;
    float emission;
    uint32_t textureMask;          /* material texture slots in use */
    uint32_t inputCount;
    uint8_t textureProducers[4][16]; /* the Procedural Texture resource feeding each material slot */
    uint32_t constant;             /* 1: its output never changes (no connected input, no animation, constant
                                      textures): it has an identity and needs one update only */
    float cutoff;                  /* a masked material draws a pixel where its opacity is this or more */
    uint64_t retainedBytes;        /* what the evaluated model or the output texture keeps; a configuration's
                                      resources keep at most 64 MiB together */
} LiberaProceduralResource;

/* The procedural resources of a render configuration, in order (Core reads and checks them in libera_render_describe:
   docs/design/custom-engine-core.md). Draws name them by node id (LiberaDrawInfo proceduralModel / proceduralTexture /
   proceduralMaterial); compare nodeId to find one. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_count(
    LiberaRenderDescriptionHandle description, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural(
    LiberaRenderDescriptionHandle description, uint32_t index, LiberaProceduralResource* outResource);
/* A constant resource's identity: equal bytes mean equal output, so engines may share one GPU result between effects.
   A material's identity includes its textures'. Empty (count 0) when the resource reads a connected input. Usual copy
   rule: destination NULL / capacity 0 queries the byte count. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_identity(
    LiberaRenderDescriptionHandle description, uint32_t index, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_create(
    LiberaRenderDescriptionHandle description, uint32_t index, LiberaProceduralAdapterHandle* outAdapter);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_procedural_adapter_destroy(LiberaProceduralAdapterHandle adapter);
/* Reads the resource's inputs from the host's scope; *outDirty is 1 when the output changed (always on the first
   update): re-upload the model or re-render the texture then. host 0 / scope NULL: inputs keep their defaults. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_update(
    LiberaProceduralAdapterHandle adapter, LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, double time,
    uint32_t* outDirty);
/* Model resources: the evaluated mesh. A model that reads a Point Set is empty (0 vertices,
   LIBERA_OK) until the host's scope has its points; then an update says dirty once and the mesh has its size. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_model(
    LiberaProceduralAdapterHandle adapter, LiberaProceduralModelView* outView);
/* Why a model is not drawn, as UTF-8 text without a terminator for the engine's log: its Point Set has no points yet, or
   too many, or it is no spline. Each text is given once; *outByteCount is 0 when there is none. Usual copy rule: capacity 0 queries. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_message(
    LiberaProceduralAdapterHandle adapter, char* destination, uint64_t capacity, uint64_t* outByteCount);
/* Texture and material resources: the pixel program and its operations with this update's values. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_pixel(
    LiberaProceduralAdapterHandle adapter, const LiberaProceduralPixelProgram** outProgram,
    const LiberaProceduralPixelOperation** outOperations, uint32_t* outOperationCount);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuParticleMaterialValues) == 96 &&
    offsetof(LiberaCpuParticleMaterialValues, custom) == 32);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralModelDescriptor) == 80);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralModelModifier) == 96);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralModelVertex) == 72);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralPixelOperation) == 64);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralPixelProgram) == 16);
LIBERA_INTEROP_ASSERT(sizeof(LiberaParticleMaterialValues) == 96);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_PROCEDURAL_H */
