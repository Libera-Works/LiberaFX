#ifndef LIBERAFX_PROCEDURAL_MODEL_H
#define LIBERAFX_PROCEDURAL_MODEL_H

#include "liberafx/LbInterop.h"

#if !defined(LIBERA_PROCEDURAL_API) && defined(LIBERA_PROCEDURAL_STATIC)
#define LIBERA_PROCEDURAL_API
#elif !defined(LIBERA_PROCEDURAL_API)
#define LIBERA_PROCEDURAL_API LIBERA_INTEROP_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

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

#pragma pack(push, 8)
/* Canonical local coordinates are Y-up. Angles in recipes are degrees.
   Topology fields (shape, segment counts, flags, modifier kind/count/flags)
   cannot change through evaluate: create a new definition for those edits.
   ANIMATED_BASE and per-modifier ANIMATED mark continuous input owners.
   Other recipe values are immutable until a new create. Pure draw-pivot
   changes may be evaluated without rewriting unaffected geometry. */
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

typedef struct LiberaProceduralModelCounts {
    uint32_t vertices, indices;
    uint64_t retainedBytes;
} LiberaProceduralModelCounts;

typedef struct LiberaProceduralModelView {
    const LiberaProceduralModelVertex* vertices;
    const uint32_t* indices;
    uint32_t vertexCount, indexCount;
    uint64_t definitionId, vertexRevision, indexRevision;
    float boundsMin[3], boundsMax[3], pivot[3];
} LiberaProceduralModelView;

typedef struct LiberaProceduralModelStats {
    uint64_t topologyBuilds, vertexEvaluations, skippedEvaluations;
    uint64_t capacityGrowths, retainedBytes, sharedDefinitionBytes;
    double lastEvaluationMicroseconds, maximumEvaluationMicroseconds;
} LiberaProceduralModelStats;
#pragma pack(pop)

typedef struct LiberaProceduralModelInstance LiberaProceduralModelInstance;

/* Validation/prediction has no engine dependency and never allocates geometry.
   Counts are safe upper bounds (UV seams can reduce physical solidify borders).
   It rejects excessive intermediate growth as well as the final result. */
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_predict(
    const LiberaProceduralModelDescriptor* descriptor,
    const LiberaProceduralModelModifier* modifiers, uint32_t modifierCount,
    LiberaProceduralModelCounts* counts);

LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_create(
    const LiberaProceduralModelDescriptor* descriptor,
    const LiberaProceduralModelModifier* modifiers, uint32_t modifierCount,
    LiberaProceduralModelInstance** instance);

/* Clones share immutable definitions/static data. Mutable evaluation state is
   private to the clone, so stopping one scope cannot invalidate another. */
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_clone(
    const LiberaProceduralModelInstance* source, LiberaProceduralModelInstance** instance);

/* No topology/buffer growth on successful warm evaluation. Time is finite
   effect-local seconds, preserving pause/seek behavior. changed is a bitmask.
   Failure is atomic: previously published geometry remains valid. */
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_evaluate(
    LiberaProceduralModelInstance* instance,
    const LiberaProceduralModelDescriptor* descriptor,
    const LiberaProceduralModelModifier* modifiers, uint32_t modifierCount,
    double time, uint32_t* changed);

/* Borrowed arrays are valid until this instance's next evaluate/release.
   The host must consume/copy them before submitting asynchronous engine work.
   Positions remain in source coordinates; apply -view.pivot exactly once in
   the draw transform. Do not subtract it again from the uploaded vertices. */
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_view(
    const LiberaProceduralModelInstance* instance, LiberaProceduralModelView* view);

LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_stats(
    const LiberaProceduralModelInstance* instance, LiberaProceduralModelStats* stats);

/* Blittable-array copies for managed adapters that cannot borrow native arrays.
   No recomputation/allocation occurs. Insufficient capacity changes no output. */
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_copy_vertices(
    const LiberaProceduralModelInstance* instance,
    LiberaProceduralModelVertex* vertices, uint32_t vertexCapacity);
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_copy_indices(
    const LiberaProceduralModelInstance* instance, uint32_t* indices, uint32_t indexCapacity);

LIBERA_PROCEDURAL_API void LIBERA_INTEROP_CALL libera_procedural_model_release(
    LiberaProceduralModelInstance* instance);

/* #192: a model from its LFGP packet (docs/design/geometry-plan.md), for hosts without C++. C++ code uses
   liberafx/LbGeometryPlan.h. The view is valid until the next evaluate or release. One thread at a time. */
typedef struct LiberaGeometryPlanInstance LiberaGeometryPlanInstance;
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_create(
    const uint8_t* packet, uint32_t size, LiberaGeometryPlanInstance** instance);
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_evaluate(
    LiberaGeometryPlanInstance* instance, double time, uint32_t* changed);
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_view(
    const LiberaGeometryPlanInstance* instance, LiberaProceduralModelView* view);
LIBERA_PROCEDURAL_API void LIBERA_INTEROP_CALL libera_geometry_plan_release(LiberaGeometryPlanInstance* instance);

#ifdef __cplusplus
}
static_assert(sizeof(LiberaProceduralModelDescriptor) == 80, "Procedural model descriptor ABI");
static_assert(sizeof(LiberaProceduralModelModifier) == 96, "Procedural modifier ABI");
static_assert(sizeof(LiberaProceduralModelVertex) == 72, "Procedural vertex ABI");
#endif
#endif
