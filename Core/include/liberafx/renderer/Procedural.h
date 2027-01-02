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
struct LiberaCoordinateBasis; /* Math.h */
typedef struct LiberaCpuParticleMaterialValues { float standard[4], color[4], custom[16]; } LiberaCpuParticleMaterialValues;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaCpuParticleMaterialValues values[],
    uint32_t capacity, uint32_t* outWritten);
/* customSlots is NULL (identity) or 16 source slot indices for renderer-local packing. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material_mapped(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t customSlots[16],
    LiberaCpuParticleMaterialValues values[], uint32_t capacity, uint32_t* outWritten);
/* Caller owns capacity * slotCount floats. Both count and capacity are explicit. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_custom_texture_layout(
    uint64_t particles, uint32_t channels, uint32_t maxDimension,
    uint32_t* outWidth, uint32_t* outHeight, uint64_t* outFloats);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material_custom(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t* slots, uint32_t slotCount,
    float values[], uint32_t capacity, uint32_t* outWritten);

enum LiberaProceduralShape {
    LIBERA_SHAPE_RIBBON, LIBERA_SHAPE_SLASH, LIBERA_SHAPE_SPIRAL, LIBERA_SHAPE_WAVE,
    LIBERA_SHAPE_RING, LIBERA_SHAPE_ARC, LIBERA_SHAPE_DISK, LIBERA_SHAPE_TORUS,
    LIBERA_SHAPE_CYLINDER, LIBERA_SHAPE_CONE, LIBERA_SHAPE_FLARE, LIBERA_SHAPE_SPHERE,
    LIBERA_SHAPE_HEMISPHERE, LIBERA_SHAPE_CAPSULE, LIBERA_SHAPE_PLANE, LIBERA_SHAPE_BOX,
    LIBERA_SHAPE_CROSS, LIBERA_SHAPE_SPIKE, LIBERA_SHAPE_LEAF, LIBERA_SHAPE_SWIRL,
    LIBERA_SHAPE_FLAME_RING, LIBERA_SHAPE_DOUBLE_HELIX, LIBERA_SHAPE_COIL, LIBERA_SHAPE_KNOT,
    LIBERA_SHAPE_EVEN_SPHERE, LIBERA_SHAPE_EVEN_HEMISPHERE,
    LIBERA_SHAPE_ROUNDED_BOX,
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
   Solidify: thickness/offset; smoothBelow: its side faces share their normal where the border turns by up to so many degrees,
   0 to 180, as the mesh is when it is built (0: no two do). 0 for every other kind. Disabled modifiers retain their authored order. */
typedef struct LiberaProceduralModelModifier {
    uint32_t kind, axis, flags, count;
    uint32_t seed, smoothBelow, reserved1, reserved2;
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

/* #394: a model as the buffers of an engine want it: its axes and units, moved by -pivot (then the draw transform does not), its winding and
   its tangent sign. The caller keeps `written`, all zero while its buffers are empty. */
typedef struct LiberaProceduralModelWritten {
    uint64_t vertexRevision, indexRevision;
    uint32_t vertexCount, indexCount;
    float pivot[3];
    uint32_t reserved;
} LiberaProceduralModelWritten;
/* Offsets are in bytes from the start of a vertex; LIBERA_PROCEDURAL_NO_PART: the vertices do not have it. */
#define LIBERA_PROCEDURAL_NO_PART 0xFFFFFFFFu
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaProceduralModelTarget {
    uint32_t structSize;
    uint32_t vertexStride;              /* bytes */
    void* vertices;                     /* room for view.vertexCount */
    uint32_t* indices;                  /* room for view.indexCount */
    uint32_t position, normal;          /* float3 */
    uint32_t tangent, color;            /* float4 */
    uint32_t uv, uv2;                   /* float2 */
    uint32_t frontAlongNormal;          /* 1: the front of a triangle a, b, c is where (b - a) x (c - a) points in effect space; 0: the other side */
    uint32_t reserved;
} LiberaProceduralModelTarget;
#define LIBERA_PROCEDURAL_WROTE_VERTICES 1u
#define LIBERA_PROCEDURAL_WROTE_TRIANGLES 2u
/* Writes only what differs from `inOutWritten` and says it in outWrote (LIBERA_PROCEDURAL_WROTE_*). outBox: the smallest and the largest corner of
   the model (six floats), always. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_write(const LiberaProceduralModelView* view,
    const struct LiberaCoordinateBasis* basis, const LiberaProceduralModelTarget* target, LiberaProceduralModelWritten* inOutWritten,
    uint32_t* outWrote, float outBox[6]);

/* #192: a model from its LFGP packet (docs/design/geometry-plan.md), for hosts without C++. C++ code uses
   liberafx/engine/Procedural/LbGeometryPlan.h. One thread at a time. */
typedef struct LiberaGeometryPlanInstance LiberaGeometryPlanInstance;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_create(
    const uint8_t* packet, uint32_t size, LiberaGeometryPlanInstance** outInstance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_evaluate(
    LiberaGeometryPlanInstance* instance, double time, uint32_t* outChanged);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_view(
    const LiberaGeometryPlanInstance* instance, LiberaProceduralModelView* outView);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_geometry_plan_release(LiberaGeometryPlanInstance* instance);

/* The pixel program of a Procedural Texture or Material: this header, then rows of four floats: two for each step, then the
   constant rows. liberafx/engine/Procedural/LbPixelProgram.h describes them, with every operation. A PFX1 packet is the
   header and the rows in one piece. rows below has 4 * rowCount floats, rowCount = 2 * stepCount + constantRows. */
typedef struct LiberaProceduralPixelProgram {
    uint32_t magic;          /* 0x31584650, PFX1 */
    uint32_t version;        /* 1 */
    uint32_t kind;           /* LIBERA_PROCEDURAL_KIND_TEXTURE or _MATERIAL */
    uint32_t resolution;     /* a power of two, 16 to 8192 */
    uint32_t blend;          /* LIBERA_PROCEDURAL_BLEND_* */
    uint32_t flags;          /* LIBERA_PROCEDURAL_DOUBLE_SIDED, _IGNORES_FOG */
    float emission;
    float cutoff;            /* masked materials only, otherwise 0 */
    uint32_t stepCount;
    uint32_t constantRows;
    int32_t output;          /* a register, or -1 - n for constant row n */
    uint32_t registerCount;  /* 1 to 8; a texture may have 128 */
} LiberaProceduralPixelProgram;

/* How many different textures a material reads, in every engine: the limit material-textures, which
   Tools/Write-LimitsHeader.py writes here. */
enum { LIBERA_PIXEL_MAX_TEXTURES = 12 };

/* Shared render ABI: standard = normalized age, age, life, normalized seed.
   Named attributes occupy four Float4 blocks; absent particle data is zero. */
typedef struct LiberaParticleMaterialValues {
    float standard[4];
    float color[4];
    float custom[16];
} LiberaParticleMaterialValues;

/* CPU sampling is a numerical reference/explicit preview path, not normal
   animated texture playback. Animated Texture2D evaluation belongs on GPU.
   It runs the text of the engines' shaders, compiled as C++.
   Material-only sample ops use a caller-supplied image sampler. */
typedef LiberaResult (LIBERA_INTEROP_CALL *LiberaProceduralPixelSampleTexture)(
    void* context, uint32_t slot, float u, float v, float rgba[4]);

/* Whether the program is right. Its texture slots may go to 31; an engine binds LIBERA_PIXEL_MAX_TEXTURES. usesTime (may be NULL): 1 when its picture changes with the local time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_validate(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, uint32_t* outUsesTime);

/* For a program that passed validate, whose constant rows may have new values since. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_uses_time(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount);
/* 1 when a wire may write the constant row: 0 for the rows that give a table its form (counts, sources, curve levels). */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_row_can_change(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, uint32_t constantRow);

/* #341: the particle values a pixel program reads besides the colour, counted as a GPU ribbon's value rows
   (Core/Shared/Shaders/GpuShared/RibbonMaterialValues.lsl): 0 none, 1 standard, 2 Custom as well. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_particle_rows(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount);

/* 1 when a step of the program is this operation (LbPixelProgram.h), of this variant or, with 0xffffffff, of any. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_has_operation(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, uint32_t operation, uint32_t variant);

/* A texture's bake: how many lines an engine draws in one dispatch, a multiple of 8. Less than the resolution when the whole
   texture could hold the GPU so long that the system resets the graphics driver. 0 for a broken program. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_bake_lines(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount,
    float u, float v, double time, LiberaProceduralPixelSampleTexture sampleTexture,
    void* context, float rgba[4]);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount,
    float u, float v, double time, LiberaProceduralPixelSampleTexture sampleTexture,
    void* context, const LiberaParticleMaterialValues* particle, float rgba[4]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle_custom(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount,
    float u, float v, double time, LiberaProceduralPixelSampleTexture sampleTexture,
    void* context, const LiberaParticleMaterialValues* particle, const float* extraCustom, uint32_t extraCount, float rgba[4]);

/* Lines of a texture's picture, for a host without compute shaders: the texel centres that the engines' bake draws, first
   line first. rgba has 4 * resolution * lineCount floats. One validation for all of them; threads may draw other lines of
   the same program. A program that samples a texture is LIBERA_INVALID_ARGUMENT without a sampler. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_draw_lines(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, double time,
    uint32_t firstLine, uint32_t lineCount, LiberaProceduralPixelSampleTexture sampleTexture, void* context, float rgba[]);
/* The same for a picture of width x height pixels (an editor's small picture, a tile of a sheet), and for a particle or null. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_draw_sized_lines(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, double time, uint32_t width, uint32_t height,
    uint32_t firstLine, uint32_t lineCount, LiberaProceduralPixelSampleTexture sampleTexture, void* context,
    const LiberaParticleMaterialValues* particle, float rgba[]);

/* A repeated picture, for the export and an editor (#542): `next` runs `steps` times over the picture of the step before, which it reads
   with Last Picture; the first step reads the picture of `start`. It ends early when a step changes nothing; outSteps is what ran.
   Who writes UINT32_MAX to outSteps, before or from another thread meanwhile, stops it before the next step: LIBERA_NOT_READY.
   size is the cells a side, 4 to 512, line by line. With sixFold the cells are hexagons, size is their number from the middle to a
   tip, and rgba gets one twelfth, which the rest mirrors: ring by ring from the middle, and in ring n the cells (n - k, k) for k from
   0 to n / 2, along two axes 60 degrees apart. keepsStart: around the picture is what `start` says there, else it repeats; sixFold
   needs it. rgba has 4 floats a cell; repeat_cells tells how many cells there are, or 0 for a wrong size. `threads` of
   them share each step, 0 or 1 for the caller's own; their number changes no bit. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_repeat_cells(uint32_t size, uint32_t sixFold);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_repeat(
    const LiberaProceduralPixelProgram* start, const float* startRows, uint32_t startRowCount,
    const LiberaProceduralPixelProgram* next, const float* nextRows, uint32_t nextRowCount,
    uint32_t size, uint32_t sixFold, uint32_t keepsStart, uint32_t steps, uint32_t threads, float rgba[], uint64_t capacity, uint32_t* outSteps);

/* ---- Procedural resources (Procedural Model, Texture and Material nodes) ---- */

typedef struct LiberaProceduralAdapter* LiberaProceduralAdapterHandle;

enum { LIBERA_PROCEDURAL_KIND_MODEL = 0, LIBERA_PROCEDURAL_KIND_TEXTURE = 1, LIBERA_PROCEDURAL_KIND_MATERIAL = 2,
    LIBERA_PROCEDURAL_KIND_VERTEX_ANIMATION = 3, LIBERA_PROCEDURAL_KIND_ENGINE_TEXTURE = 4 };
/* Opaque and masked materials write depth and belong to the opaque scene; opaque ignores opacity. */
enum { LIBERA_PROCEDURAL_BLEND_ALPHA = 0, LIBERA_PROCEDURAL_BLEND_ADDITIVE = 1, LIBERA_PROCEDURAL_BLEND_OPAQUE = 2,
    LIBERA_PROCEDURAL_BLEND_MASKED = 3 };
/* Without _IGNORES_FOG a material receives the fog of the scene: alpha, opaque and masked go towards its colour, additive light only gets weaker. */
enum { LIBERA_PROCEDURAL_DOUBLE_SIDED = 1, LIBERA_PROCEDURAL_IGNORES_FOG = 2 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaProceduralResource {
    uint32_t structSize;
    uint32_t kind;                 /* LIBERA_PROCEDURAL_KIND_* */
    uint8_t nodeId[16];
    uint32_t resolution, blend;    /* texture and material resolution; material blend: LIBERA_PROCEDURAL_BLEND_* */
    uint32_t flags;                /* of a material: LIBERA_PROCEDURAL_DOUBLE_SIDED, _IGNORES_FOG */
    float emission;
    uint32_t textureCount;         /* material texture slots, at most LIBERA_PIXEL_MAX_TEXTURES */
    uint32_t inputCount;
    const uint8_t (*textureProducers)[16]; /* textureCount node ids: the Procedural Texture or Engine Texture resource, or the Fluid 2D, feeding each slot.
                                      All zero: the program reads no texture there. It holds as long as the description */
    uint32_t constant;             /* 1: its output never changes (no connected input, no animation, constant
                                      textures): it has an identity and needs one update only */
    float cutoff;                  /* a masked material draws a pixel where its opacity is this or more */
    uint64_t retainedBytes;        /* what the evaluated model or the output texture keeps. A configuration's
                                      resources keep at most 64 MiB together, without the pixels of its
                                      textures (resolution x resolution x 8 bytes) */
    const uint32_t* textureOutputs; /* textureCount numbers: 0 (LIBERA_GPU_OUTPUT_NONE) for a resource, or which output of
                                      the Fluid 2D the slot shows: LIBERA_GPU_OUTPUT_DYE or LIBERA_GPU_OUTPUT_FIELD. Bind its live
                                      picture, clamped or not, and a black, transparent one where the fluid is off */
    const char* path; /* LIBERA_PROCEDURAL_KIND_ENGINE_TEXTURE: the texture in the project, UTF-8; empty for every other kind.
                                      It has no program and no adapter: load it and bind it in the slots that name it */
} LiberaProceduralResource;

/* The procedural resources of a render configuration, in order (Core reads and checks them in libera_render_describe:
   docs/design/custom-engine-core.md). Draws name them by node id (LiberaDrawInfo proceduralModel /
   proceduralMaterial); compare nodeId to find one. A Vertex Animation (#351) is a draw's proceduralModel too, but has no adapter:
   its identity is the 16 byte key for libera_spawnable_host_vertex_animation, and the draw's materialParameters have the place
   in the animation (0 to 1) in the third number of channel 20. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_count(
    LiberaRenderDescriptionHandle description, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural(
    LiberaRenderDescriptionHandle description, uint32_t index, LiberaProceduralResource* outResource);
/* A constant resource's identity: equal bytes mean equal output, so engines may share one GPU result between effects.
   A material's identity includes its textures'. Empty (count 0) when the resource reads a connected input. Usual copy
   rule: destination NULL / capacity 0 queries the byte count. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_identity(
    LiberaRenderDescriptionHandle description, uint32_t index, uint8_t destination[], uint64_t capacity,
    uint64_t* outByteCount);

/* #357: the name for an asset that an import makes from the resource, UTF-8 without a terminator, never empty: the name of its
   node with "_" for each character that a file system or an engine refuses, cut to 96 bytes. Two resources can have the same
   one: add a number, in the order of the resources. Usual copy rule. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_asset_name(
    LiberaRenderDescriptionHandle description, uint32_t index, uint8_t destination[], uint64_t capacity,
    uint64_t* outByteCount);

/* #645: this renderer cannot make the picture of a Procedural Texture, and no file shows it. Leave out the picture alone, bind a black,
   fully transparent one in its place, and play the effect. text receives the line for the log, which names the card, NUL-terminated and
   cut to capacity; *outBytes is its length without the NUL, 0 when this process has had it for this card. effect: its name there. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_left_out(
    LiberaRenderDescriptionHandle description, uint32_t index, const char* effect, char* text, uint32_t capacity, uint32_t* outBytes);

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
/* Texture and material resources: the pixel program and its rows (four floats each) with this update's values. The pointers
   hold until the next update. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_pixel(
    LiberaProceduralAdapterHandle adapter, const LiberaProceduralPixelProgram** outProgram,
    const float** outRows, uint32_t* outRowCount);
/* Why a device cannot make a Procedural Texture of resolution x resolution pixels (#647): *outBytes is the length of the message without its
   NUL, 0 when it can; text receives it, NUL-terminated and cut to capacity. deviceMaximum: its largest side. availableBytes: the graphics
   memory of this program, 0 when the engine does not know it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_texture_problem(
    uint32_t resolution, uint32_t deviceMaximum, uint64_t availableBytes, char* text, uint32_t capacity, uint32_t* outBytes);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuParticleMaterialValues) == 96 &&
    offsetof(LiberaCpuParticleMaterialValues, custom) == 32);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralModelDescriptor) == 80);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralModelModifier) == 96);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralModelVertex) == 72);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralModelWritten) == 40);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralPixelProgram) == 48);
LIBERA_INTEROP_ASSERT(sizeof(LiberaParticleMaterialValues) == 96);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_PROCEDURAL_H */
