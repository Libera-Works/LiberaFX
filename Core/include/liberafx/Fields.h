#ifndef LIBERAFX_FIELDS_H
#define LIBERAFX_FIELDS_H

/* LIBERA FX C interface: Fields: world fields, external shapes, field queries, particle fields and fluids. */

#include "liberafx/Base.h"
#include "liberafx/Math.h"
#include "liberafx/Particles.h"
#include "liberafx/Gpu.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
/* World Field glue (world-layers.md §8), on the world's owner thread between
   advances, in the basis' host coordinates. W7a: shapes stay registered until
   removed (type 0 sphere: extent[0] radius; 1 capsule: extent[0] radius,
   extent[2] half length along axes[6..8]; 2 box: half size per axis). W7b: read
   the published Fields of the last advance (mode 0 any/1 all/2 none, combine
   0 add/1 max/2 min). §8 part 3: the physics events of the last advance.
   #100 (actor-field.md): strength multiplies the reader's push strength (1 = as
   the node says); channels are four values readers get from the nearest shape;
   ignoredHosts (at most 64, live host handles) are effects that never see it. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaExternalFieldShape {
    uint32_t type, reserved;
    double center[3], axes[9], extent[3], velocity[3];
    double strength, channels[4];
} LiberaExternalFieldShape;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFieldQueryResult {
    double influence, inside, distance, count;
    double direction[3], nearest[3], force[3];
} LiberaFieldQueryResult;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFieldPhysicsEvent {
    double position[3], direction[3];
    double radius, strength;
    uint32_t forceMode, impulse; /* forceMode 0 attract, 1 along direction, 2 vortex */
} LiberaFieldPhysicsEvent;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_external_shape(
    LiberaEffectWorldHandle world, uint64_t id, const char* const* tags, uint32_t tagCount,
    const LiberaExternalFieldShape* shape, const LiberaCoordinateBasis* basis,
    const LiberaSpawnableHostHandle* ignoredHosts, uint32_t ignoredHostCount);
/* The calls with tags of this header by number, for a call of every frame: tags holds tagCount numbers of libera_shared_name.
   Each does what the one by text does. INVALID_ARGUMENT for a number that no name was registered for; a query finds
   nothing for it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_external_shape_by_id(
    LiberaEffectWorldHandle world, uint64_t id, const uint64_t* tags, uint32_t tagCount,
    const LiberaExternalFieldShape* shape, const LiberaCoordinateBasis* basis,
    const LiberaSpawnableHostHandle* ignoredHosts, uint32_t ignoredHostCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_query_fields_by_id(
    LiberaEffectWorldHandle world, const uint64_t* tags, uint32_t tagCount, uint32_t mode, uint32_t combine,
    const double position[3], const LiberaCoordinateBasis* basis, LiberaFieldQueryResult* result);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_field_source_by_id(
    LiberaSpawnableHostHandle host, uint32_t source, const uint64_t* tags, uint32_t tagCount,
    const double* points, const uint64_t* ids, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_fluid_field_source_by_id(
    LiberaSpawnableHostHandle host, uint32_t source, const uint64_t* tags, uint32_t tagCount,
    const double* domainToEffect, const double* boxMin, const double* boxSize, const uint32_t* dims,
    const float* cells);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_remove_external_shape(
    LiberaEffectWorldHandle world, uint64_t id);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_query_fields(
    LiberaEffectWorldHandle world, const char* const* tags, uint32_t tagCount, uint32_t mode, uint32_t combine,
    const double position[3], const LiberaCoordinateBasis* basis, LiberaFieldQueryResult* result);
/* #144 stage 5: the World Field origin F, host coordinates (double). Effects exchange Field data relative to F;
   unset, F is the first effect's origin at the first advance. Moving it clears the lingering wind. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_field_origin(
    LiberaEffectWorldHandle world, const double position[3], const LiberaCoordinateBasis* basis);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_get_field_origin(
    LiberaEffectWorldHandle world, const LiberaCoordinateBasis* basis, double position[3]);
/* outCount = all events; at most capacity are written. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_physics_events(
    LiberaEffectWorldHandle world, const LiberaCoordinateBasis* basis, LiberaFieldPhysicsEvent* events,
    uint32_t capacity, uint32_t* outCount);
/* #110 Bake: the root effect's Simulation Field `field` (World Field table row) velocity grid: dims, cubic cell
   size (m) and xyz floats per cell, x fastest. Call with values = NULL to get the count. */
/* #110 Bake (Flow Map): samples the root effect's World Field `field` at `count` effect-space positions (xyz
   doubles each) after the last advance; out receives force xyz, influence, distance and direction xyz (8 doubles
   per position; for an SDF Field the signed distance and the outward normal, #111). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_sample(
    LiberaSpawnableHostHandle host, uint32_t field, const double* positions, uint64_t count, double* out);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_grid(
    LiberaSpawnableHostHandle host, uint32_t field, uint32_t outDims[3], double* outCell,
    float* values, uint64_t capacity, uint64_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_field_read(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t field, uint32_t first, LiberaCpuParticleSnapshot* out, uint32_t capacity, uint32_t* written);
/* W6-1: the scope's World Field bindings packed for GPU particles
   (world_field::pack layout) as of the last advance. Copies min(capacity, words)
   words to out (out may be null when capacity is 0); *words is the full size,
   0 when no Field is read by GPU particles or the scope has no CPU world.
   A zero container UUID and instanceId=0 select the root effect. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_gpu_data(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t* out, uint32_t capacity, uint32_t* words);
/* #479: the edges of the scope's Point Set `set` as the gpu-topology kernels read them (point_set::packSurface), for a GPU ribbon
   whose rule is Surface Edges: *points corners and *count floats, of which min(capacity, *count) go to out. While *revision is
   still `known` (0: none yet), nothing is copied and *points and *count are 0. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_surface_rows(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, uint32_t set, uint64_t known,
    float* out, uint32_t capacity, uint64_t* revision, uint32_t* points, uint32_t* count);
/* W6-3 / W8-5: GPU particle system `source` (engine-chosen id) as a World Field source with
   tagCount UTF-8 tags; points are count xyz triples in effect space (one per occupied cell of the
   engine's GPU reduction) and ids one stable cell key per point. tagCount 0 removes the source.
   Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, const char* const* tags, uint32_t tagCount,
    const double* points, const uint64_t* ids, uint32_t count);
/* *collected = 1 when a Collect Libera Particles Field took GPU source `source` in the last
   advance (engines reduce and read back only then). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* collected);
/* Fluid Field (docs/design/field-kinds.md 7.1): engine fluid `source` (engine-chosen id) as a World
   Field source with tagCount UTF-8 tags. domainToEffect: 16 doubles, row-major with column vectors,
   the fluid's domain metres to effect world. The grid fills [boxMin, boxMin + boxSize] (3 doubles
   each, domain metres) with dims[3] cells (each 1..64, at most 32768 in all); cells holds 4 floats a
   cell as the pass FIELD_GRID writes them (velocity along the domain axes in m/s, then density and temperature
   packed), x fastest, for readers on the CPU; NULL: it stands still. tagCount 0 removes the source. Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_fluid_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, const char* const* tags, uint32_t tagCount,
    const double* domainToEffect, const double* boxMin, const double* boxSize, const uint32_t* dims,
    const float* cells);
/* Who read fluid source `source` through a Collect Libera Fluids Field in the last advance: *readers = 0 for nobody, else
   LIBERA_FLUID_READ_BY_CPU and LIBERA_FLUID_READ_BY_GPU. Engines reduce it only while somebody does, and read it back only
   for the CPU. */
enum { LIBERA_FLUID_READ_BY_CPU = 1, LIBERA_FLUID_READ_BY_GPU = 2 };
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fluid_field_source_readers(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* readers);
/* The engine keeps the grid of fluid source `source` on the GPU, with dims[3] cells, and copies it to its GPU readers (World
   Fields on the GPU, below). *grid names it in their words; the readers may be in other effects. Without this call the fluid
   stands still for GPU readers. Once, right after the source is registered (NOT_READY before that). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_fluid_grid(
    LiberaSpawnableHostHandle host, uint32_t source, const uint32_t dims[3], uint32_t* grid);
/* Particle Field (docs/design/field-kinds.md 10.6): GPU particle system grid `source` (engine-chosen id) for Field
   table row `field` (the program's particleFields entry), gathered by the GPU pass (shader module GpuFieldGather) and
   read back: dims[3] cells (each 1..64, at most 32768 in all), 4 fixed-point words a cell, x fastest
   (liberafx/engine/Fields/LbParticleField.h). Null dims or cells remove the source. Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_particle_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t field, const uint32_t* dims, const uint32_t* cells);
/* *collected = 1 when a Particle Field took source `source` in the last advance (engines gather and read back only
   then; register once with a zero grid to find out). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_particle_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* collected);
// World Field (#92): GPU source `source`'s Draw Matrix (simulation space -> effect world, row-major,
// translation at 3, 7, 11, effect space; null = identity). Its points are captured through it.
// Call every frame the matrix may change; it is kept until the source is removed.
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_field_source_draw_matrix(
    LiberaSpawnableHostHandle host, uint32_t source, const double values[16]);
/* The three lists of Field sources; each has its own source ids. */
enum { LIBERA_FIELD_SOURCE_GPU_POINTS = 0, LIBERA_FIELD_SOURCE_FLUID = 1, LIBERA_FIELD_SOURCE_PARTICLE_GRID = 2 };
/* #377: the scope that source `source` plays in. In a placed effect with Fields of its own, the source then belongs
   to that effect ("this effect", its Collects, its Field table row). Without this call it belongs to the effect that
   the host plays. Call it once, right after the source is registered (NotReady before that); it is kept until the
   source is removed. A zero container UUID and instanceId = 0 select the root effect. InvalidHandle: the instance is
   not alive. Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_field_source_scope(
    LiberaSpawnableHostHandle host, uint32_t kind, uint32_t source, const uint8_t containerId[16], uint64_t instanceId);
/* #377: where the Fields that this scope reads stand (3 doubles), relative to the effect's origin, as a Draw Matrix
   is: 0,0,0 for the root effect and its groups, the place of the start for a placed effect
   with Fields of its own. The box of a Particle Field counts from here: subtract it from the Draw Matrix that the gather
   pass gets. This is the only shift of that box: the Draw Matrix holds the place of a placed effect (#396), and the box in
   the program stays as the Field defines it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_field_origin(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, double outOrigin[3]);

/* Grids a pass reads or writes (LIBERA_FLUID_FIELD_NONE = unused). */
enum {
    LIBERA_FLUID_FIELD_NONE = -1, LIBERA_FLUID_FIELD_VELOCITY = 0, LIBERA_FLUID_FIELD_VELOCITY_SCRATCH = 1,
    LIBERA_FLUID_FIELD_STATE = 2, /* Fluid 2D: the dye */
    LIBERA_FLUID_FIELD_STATE_SCRATCH = 3, LIBERA_FLUID_FIELD_DIVERGENCE = 4, LIBERA_FLUID_FIELD_PRESSURE = 5,
    LIBERA_FLUID_FIELD_PRESSURE_SCRATCH = 6, LIBERA_FLUID_FIELD_PUBLISHED = 7 /* Fluid 3D only */
};
/* Fluid 2D pass ids (the kernel each dispatch runs). */
enum {
    LIBERA_FLUID2D_PASS_CLEAR = 0, LIBERA_FLUID2D_PASS_ADVECT_VELOCITY = 1, LIBERA_FLUID2D_PASS_APPLY_FORCES = 2,
    LIBERA_FLUID2D_PASS_DIVERGENCE = 3, LIBERA_FLUID2D_PASS_JACOBI = 4, LIBERA_FLUID2D_PASS_PROJECT_VELOCITY = 5,
    LIBERA_FLUID2D_PASS_ADVECT_DYE = 6, LIBERA_FLUID2D_PASS_PUBLISH = 7, LIBERA_FLUID2D_PASS_RENDER_DYE = 8,
    LIBERA_FLUID2D_PASS_INITIALIZE_WATER = 9, LIBERA_FLUID2D_PASS_SHALLOW_WATER = 10,
    LIBERA_FLUID2D_PASS_RENDER_FIELDS = 11, LIBERA_FLUID2D_PASS_RENDER_COLOR = 12, LIBERA_FLUID2D_PASS_FIELD_GRID = 13,
    LIBERA_FLUID2D_PASS_FIELD_GRID_GPU = 14, LIBERA_FLUID2D_PASS_FLOW_MAP = 15,
    LIBERA_FLUID2D_PASS_MOVE_WATER = 16, LIBERA_FLUID2D_PASS_WATER_NORMAL = 17, LIBERA_FLUID2D_PASS_SHARPEN_WATER = 18
};
/* Fluid 3D pass ids (kernel indices; 10 is Collect, which engines dispatch themselves). */
enum {
    LIBERA_FLUID3D_PASS_CLEAR = 0, LIBERA_FLUID3D_PASS_INITIALIZE_WATER = 1, LIBERA_FLUID3D_PASS_ADVECT_VELOCITY = 2,
    LIBERA_FLUID3D_PASS_APPLY_FORCES = 3, LIBERA_FLUID3D_PASS_DIVERGENCE = 4, LIBERA_FLUID3D_PASS_JACOBI = 5,
    LIBERA_FLUID3D_PASS_PROJECT_VELOCITY = 6, LIBERA_FLUID3D_PASS_ADVECT_STATE = 7, LIBERA_FLUID3D_PASS_PUBLISH = 8,
    LIBERA_FLUID3D_PASS_OUTPUT = 9, LIBERA_FLUID3D_PASS_FIELD_GRID = 11,
    LIBERA_FLUID3D_PASS_FIELD_GRID_GPU = 12, LIBERA_FLUID3D_PASS_WATER_SIDES = 13, LIBERA_FLUID3D_PASS_MOVE_WATER = 14,
    LIBERA_FLUID3D_PASS_WATER_NORMAL = 15, LIBERA_FLUID3D_PASS_SHARPEN_WATER = 16
};

typedef struct LiberaFluidDispatch {
    uint32_t pass; /* LIBERA_FLUID2D_PASS_* or LIBERA_FLUID3D_PASS_* */
    int32_t read0, read1, write0, write1; /* LIBERA_FLUID_FIELD_* */
} LiberaFluidDispatch;

/* One frame: substeps of stepDelta; discardedDelta is time the substep limit dropped. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFluidFrame {
    uint32_t structSize;
    uint32_t substeps;
    float stepDelta;
    uint32_t reserved;
    double discardedDelta;
} LiberaFluidFrame;

/* ---- Fluid 2D ---- */

typedef struct LiberaFluid2DForceNode {
    uint32_t kind;
    float x, y, strength, frequency;
    uint32_t seed, octaves;
    uint32_t inputA, inputB; /* 1-based earlier node, 0 = none */
    float roughness, animationSpeed;
} LiberaFluid2DForceNode;

typedef struct LiberaFluid2DSettings {
    uint32_t structSize;
    uint32_t version; /* 1 */
    uint32_t width, height;
    float domainWidth, domainHeight;
    uint32_t pressureIterations;
    float maximumStep;
    uint32_t maximumSubsteps;
    float velocityDissipation, densityDissipation;
    uint8_t sourceEnabled, reserved0[3];
    float sourceX, sourceY, sourceRadius, sourceDensity, sourceVelocityX, sourceVelocityY, buoyancy, vorticity;
    uint32_t model; /* 0 Smoke, 1 FreeSurface, 2 ShallowWater, 3 Combustion */
    float gravity, initialWaterDepth, maximumWaterSpeed, fuelBurnRate, ignitionTemperature, heatYield, coolingRate,
        sourceTemperature;
    uint32_t forceCount;
    LiberaFluid2DForceNode forces[8];
    int32_t pushedBy;   /* the Field that pushes it: Field table index, -1 for none */
    uint32_t stepOrder; /* the fluids of an effect step by this number, 0..255 */
    uint32_t inLoop;    /* 1: it pushes itself, also through others, and reads the fluids of the frame before */
    float colorR, colorG, colorB, colorA;
    float exposureCompensation; /* 0..1: how much of the camera's exposure is taken out again when it is drawn (0 follows it) */
    float fieldDepth; /* as a Field: how thick across its plane, in domain metres (0: any distance) */
} LiberaFluid2DSettings;

/* The Fluid 2D constant buffer (608 bytes). placement[0..2]: domain metres to effect rows, [3..4] effect axes to
   domain axes (libera_fluid2d_set_domain_to_effect); worldFieldWordCount: the engine's World Field words. */
typedef struct LiberaFluid2DUniforms {
    float grid[4], domain[4], source[4], force[4], color[4], model[4], reaction[4];
    float forceNodes[25][4];
    float placement[5][4];
    uint32_t worldFieldWordCount;
    uint32_t padding[3];
} LiberaFluid2DUniforms;

/* INVALID_ARGUMENT when a setting is out of range. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_validate(const LiberaFluid2DSettings* settings);
/* The passes of one substep, in order. INSUFFICIENT_WORK (with *outCount) when capacity is too small. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_plan(const LiberaFluid2DSettings* settings,
    LiberaFluidDispatch* passes, uint32_t capacity, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_maximum_step(const LiberaFluid2DSettings* settings,
    double* outStep);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_frame(const LiberaFluid2DSettings* settings,
    double delta, LiberaFluidFrame* outFrame);
/* The constants for one substep of stepDelta at time (identity domain placement). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_uniforms(const LiberaFluid2DSettings* settings,
    float stepDelta, double time, LiberaFluid2DUniforms* outUniforms);
/* domainToEffect: column-major 4x4. INVALID_ARGUMENT for a singular matrix (the effect-to-domain rows are zeroed). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_set_domain_to_effect(
    LiberaFluid2DUniforms* uniforms, const double domainToEffect[16]);

/* ---- Fluid 3D ---- */

typedef struct LiberaFluid3DForceNode {
    uint32_t kind;
    float x, y, z, strength, frequency;
    uint32_t seed, octaves;
    uint32_t inputA, inputB;
    float roughness, animationSpeed;
} LiberaFluid3DForceNode;

typedef struct LiberaFluid3DSettings {
    uint32_t structSize;
    uint32_t version; /* 1 */
    uint32_t model;   /* 0 Smoke, 1 Combustion, 2 Water */
    uint32_t width, height, depth;
    float domainWidth, domainHeight, domainDepth;
    uint32_t pressureIterations;
    float maximumStep;
    uint32_t maximumSubsteps;
    float velocityDissipation, densityDissipation, buoyancy, vorticity;
    uint8_t sourceEnabled, reserved0[3];
    float sourceX, sourceY, sourceZ, sourceRadius, sourceAmount;
    float sourceVelocityX, sourceVelocityY, sourceVelocityZ;
    float fuelBurnRate, ignitionTemperature, heatYield, coolingRate, sourceTemperature;
    float gravity, initialWaterLevel, maximumWaterSpeed;
    float colorR, colorG, colorB, colorA;
    float absorption;
    uint32_t marchSteps;
    float emission, foam, publishThreshold;
    float exposureCompensation; /* 0..1: how much of the camera's exposure is taken out again when it is drawn (0 follows it) */
    uint32_t forceCount;
    LiberaFluid3DForceNode forces[8];
    int32_t pushedBy;   /* the Field that pushes it: Field table index, -1 for none */
    uint32_t stepOrder; /* the fluids of an effect step by this number, 0..255 */
    uint32_t inLoop;    /* 1: it pushes itself, also through others, and reads the fluids of the frame before */
    LiberaFluid3DLight light; /* Gpu.h */
    float sourceSeconds; /* the source stops after this time of the simulation; 0: never */
} LiberaFluid3DSettings;

/* The Fluid 3D module constants (272 bytes): nine float4, then two column-major float4x4. */
typedef struct LiberaFluid3DConstants {
    float grid[4], domain[4], motion[4], source[4], sourceVelocity[4], model[4], reaction[4], color[4], time[4];
    float domainToEffect[16], effectToDomain[16];
} LiberaFluid3DConstants;
/* The Fluid 3D force node buffer: four float4 per node (8). */
typedef struct LiberaFluid3DNodes {
    float vectors[32][4];
} LiberaFluid3DNodes;

enum { LIBERA_FLUID3D_MAXIMUM_CELLS = 1864135 /* the 256 MiB budget at 144 bytes a cell */ };

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_validate(const LiberaFluid3DSettings* settings);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_plan(const LiberaFluid3DSettings* settings,
    LiberaFluidDispatch* passes, uint32_t capacity, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_maximum_step(const LiberaFluid3DSettings* settings,
    double* outStep);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_frame(const LiberaFluid3DSettings* settings,
    double delta, LiberaFluidFrame* outFrame);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_constants(const LiberaFluid3DSettings* settings,
    float stepDelta, double time, LiberaFluid3DConstants* outConstants);
/* #399 Spray of water (docs/design/fluid-spray.md): the constants of the SDK module Fluid3DSurfaceEvents for one frame, 128 bytes, and
   the threads of its kernel (blocks of the grid). domainToEffect: column-major, domain metres to effect space. seconds: the time of all
   steps of the frame, 0 clears the records. step: counts the frames with a step since the fluid started. */
typedef struct LiberaFluid3DEventConstants {
    float domainToEffect[16];
    uint32_t cells[4];
    float domain[4], color[4], rule[4];
} LiberaFluid3DEventConstants;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_events(const LiberaFluid3DSettings* settings, uint32_t set,
    float amount, float fromSpeed, const float domainToEffect[16], double seconds, uint32_t instanceSeed, uint32_t step,
    LiberaFluid3DEventConstants* outConstants, uint32_t outBlocks[3]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_nodes(const LiberaFluid3DSettings* settings,
    LiberaFluid3DNodes* outNodes);

/* The light of the engine's scene for one fluid. Colours are linear: what a white matte surface that faces the light shows. */
typedef struct LiberaFluid3DSceneLight {
    uint32_t known;   /* 1 towards and sun, 2 ambient, 3 both; what is not known comes from the fluid's own light */
    float towards[3]; /* to the light, along the world's axes (any length) */
    float sun[3];     /* 0 0 0: the scene has no directional light */
    float ambient[3]; /* the light from all around */
} LiberaFluid3DSceneLight;
/* What a lit fluid needs for a frame: the light grid (an RGBA16F 3D texture, shader module fluid-3d-light) and the constants. */
typedef struct LiberaFluid3DLightPlan {
    uint32_t structSize;
    uint32_t version;  /* of the grid: dispatch Light when it is not the number that the grid was made from, or after a step */
    uint32_t cells[3]; /* texels of the light grid; all 0: this fluid is not lit */
    uint32_t embers;   /* 1: a second texture of this size; dispatch Embers into it before Light. 0: bind a stand-in */
    float grid[7][4];  /* Grid, Domain, LightCells, LightDirection, Look, FireColor, Glow */
    float draw[5][4];  /* fluid-3d-volume-lit: SunDirection, Sun, Ambient, ShadowColor, SmokeColor */
} LiberaFluid3DLightPlan;
/* The light of one fluid in this frame. Keep the plan with the fluid: a call reads what the last one answered. Before the first
   call all of it is 0 but structSize. boxToWorld: 4 x 4, row-major, column vectors. A fluid that is not lit (light off, or water)
   gives a plan of zeros; after LIBERA_INVALID_ARGUMENT (a value that is no number, a flat box) the plan is as before. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_light(const LiberaFluid3DSettings* settings,
    const LiberaFluid3DSceneLight* scene, const double boxToWorld[16], LiberaFluid3DLightPlan* plan);

/* The draw of a Fluid 3D for one camera (LbFluid3DDraw.h). Host positions may be relative to any point, the same one for the box and the eye. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFluid3DDrawView {
    uint32_t structSize;
    uint32_t orthographic;
    double domainToHost[16]; /* column-major, affine */
    double eye[3];           /* host axes */
    double forward[3];       /* the direction of view, length 1, host axes */
    uint32_t cells[3];       /* texels of the volume textures */
    uint32_t reserved;
} LiberaFluid3DDrawView;
/* Constants of the shader modules fluid-3d-volume, fluid-3d-volume-lit and fluid-3d-extent, with the names that they have there. */
typedef struct LiberaFluid3DDraw {
    uint32_t structSize;
    uint32_t visible; /* 0: the box is flat or not finite; nothing is drawn and the constants are 0 */
    float camera[4], grid[4], domain[4], color[4], look[4], light[4], forward[4];
} LiberaFluid3DDraw;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_draw(const LiberaFluid3DSettings* settings,
    const LiberaFluid3DDrawView* view, LiberaFluid3DDraw* outDraw);

/* ---- The way of a fluid's coarse grid to its readers on the CPU (LbFluidReadback.h) ---- */

typedef struct LiberaFluidReadback* LiberaFluidReadbackHandle;

/* cells: of the coarse grid (LiberaFluidFieldGrid). Any thread may call the others. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_create(uint32_t cells, LiberaFluidReadbackHandle* outReadback);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_fluid_readback_destroy(LiberaFluidReadbackHandle readback);
/* Once a frame after the steps. readers: LIBERA_FLUID_READ_BY_* of the last advance; domainToEffect: 16 values, row-major. *slot: what to
   fill with a copy of this frame's grid, or -1 for nothing. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_begin(LiberaFluidReadbackHandle readback, uint32_t readers,
    const double* domainToEffect, int32_t* slot);
/* The copy of a slot is there: count floats, four a cell. values null or too few: it was lost. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_arrived(LiberaFluidReadbackHandle readback, int32_t slot,
    const float* values, uint32_t count);
/* The fluid begins anew: nothing of what it was before arrives any more. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_forget(LiberaFluidReadbackHandle readback);
/* The newest grid (four floats a cell; count: the room in cells) and its placement (16 values), once: *fresh = 1. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_consume(LiberaFluidReadbackHandle readback, float* cells,
    uint32_t count, double* domainToEffect, uint32_t* fresh);
/* Whether one was lost since the last call. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_take_lost(LiberaFluidReadbackHandle readback, uint32_t* lost);
/* The grids that arrived, and the speed of the newest one's fastest cell. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_readback_counts(LiberaFluidReadbackHandle readback, uint32_t* deliveries,
    float* fastest);

/* ---- The graphics memory of one effect (LbEffectMemory.h) ---- */

/* Whether an effect that holds `held` bytes may take `wanted` more: *bytes = 0. Otherwise *bytes is the length of the message for the log
   without its NUL, and text (if given) receives it, NUL-terminated and cut to capacity. effect: UTF-8 name for the message. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_memory_refusal(const char* effect, uint32_t effectLength,
    uint64_t held, uint64_t wanted, char* text, uint32_t capacity, uint32_t* bytes);

/* ---- Fluid Field: the coarse grid a fluid reduces for World Fields ---- */

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFluidFieldGrid {
    uint32_t structSize;
    uint32_t factor;  /* fine cells per coarse cell an axis */
    uint32_t dims[3]; /* coarse cells */
    uint32_t reserved;
    double boxMin[3], boxSize[3]; /* domain metres */
} LiberaFluidFieldGrid;
/* After a frame's steps while a Fluid Field reads the fluid, dispatch the FIELD_GRID pass when the CPU reads it, and the
   FIELD_GRID_GPU pass when the GPU does: velocity and state in, the coarse grid out into the Divergence scratch. When both
   read it, record the read-back of the first before you dispatch the second. The grid of the GPU is finer. reader:
   LIBERA_FLUID_READ_BY_CPU or LIBERA_FLUID_READ_BY_GPU. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_field_grid(const LiberaFluid2DSettings* settings,
    uint32_t reader, LiberaFluidFieldGrid* outGrid);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_field_grid(const LiberaFluid3DSettings* settings,
    uint32_t reader, LiberaFluidFieldGrid* outGrid);

/* ---- The fluid grid pool (#123): reuse, prewarm, memory cap and idle limit ----
   An engine-thread object (no lock: one thread, or the engine's own lock). Grids are engine resources named by a
   64-bit token; Core calls allocate / destroy synchronously from the pool calls (no library lock held). */

enum { LIBERA_FLUID_GRID_2D = 0, LIBERA_FLUID_GRID_3D = 1 };
enum {
    LIBERA_FLUID_GRID_REUSED = 0, LIBERA_FLUID_GRID_ALLOCATED = 1,
    LIBERA_FLUID_GRID_DROPPED = 2, /* the cap refused it: the fluid does not run, the effect keeps running */
    LIBERA_FLUID_GRID_FAILED = 3   /* allocate returned 0 */
};

typedef struct LiberaFluidGridKey {
    uint32_t kind; /* LIBERA_FLUID_GRID_* */
    uint32_t width, height, depth; /* depth 1 for Fluid 2D */
} LiberaFluidGridKey;

typedef uint32_t (LIBERA_INTEROP_CALL *LiberaFluidGridAllocate)(void* context, const LiberaFluidGridKey* key,
    uint64_t* outGrid);
typedef void (LIBERA_INTEROP_CALL *LiberaFluidGridDestroy)(void* context, uint64_t grid);

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFluidGridPoolStatistics {
    uint32_t structSize;
    uint32_t live, idle;
    uint32_t reserved;
    uint64_t allocations, reuses, drops, evictions, liveBytes, idleBytes;
} LiberaFluidGridPoolStatistics;

typedef struct LiberaFluidGridPool* LiberaFluidGridPoolHandle;

/* Nominal bytes of one grid set (144 a cell, as the scope budgets count). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_bytes(const LiberaFluidGridKey* key,
    uint64_t* outBytes);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_create(LiberaFluidGridAllocate allocate,
    LiberaFluidGridDestroy destroy, void* context, LiberaFluidGridPoolHandle* outPool);
/* Destroys the idle sets (through destroy) and the pool. Live sets stay the engine's. */
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_fluid_grid_pool_destroy(LiberaFluidGridPoolHandle pool);
/* capacity: bytes of live + idle sets, 0 = unlimited; idle limit default 256 MiB. Lowering either evicts idle sets. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_set_limits(LiberaFluidGridPoolHandle pool,
    uint64_t capacity, uint64_t idleLimit);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_acquire(LiberaFluidGridPoolHandle pool,
    const LiberaFluidGridKey* key, uint64_t* outGrid, uint32_t* outOutcome);
/* A live set returns to the pool (idle, newest last). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_release(LiberaFluidGridPoolHandle pool,
    const LiberaFluidGridKey* key, uint64_t grid);
/* A live set the engine destroyed itself (device loss, shutdown). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_forget(LiberaFluidGridPoolHandle pool,
    const LiberaFluidGridKey* key);
/* Allocates idle sets until count of the key exist (never evicts); *outIdle: how many exist. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_prewarm(LiberaFluidGridPoolHandle pool,
    const LiberaFluidGridKey* key, uint32_t count, uint32_t* outIdle);
/* Destroys every idle set (level unload, memory pressure). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_trim(LiberaFluidGridPoolHandle pool);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid_grid_pool_statistics(LiberaFluidGridPoolHandle pool,
    LiberaFluidGridPoolStatistics* outStatistics);

/* dims = ceil(2 * half / cell) an axis (1..64, 32768 in all); INVALID_ARGUMENT when it does not fit. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_field_grid_dims(const double half[3],
    double cell, uint32_t dims[3]);
/* Adds one particle at grid coordinates g (cell centres at i + 0.5) to cells (cellWordCount words, x fastest).
   value NULL: weight only. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_field_scatter(const float g[3],
    const float value[3], const uint32_t dims[3], uint32_t* cells, uint64_t cellWordCount);
/* The gather pass's rows GridRow0..2: simulation position -> grid coordinates. drawMatrix: the GPU system's Draw
   Matrix (row-major, column vectors; NULL = identity). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_field_grid_from_simulation(
    const double drawMatrix[16], const double boxMin[3], double cell, float rows[12]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_particle_field(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t index, LiberaGpuParticleField* field);

/* ---- World Fields on the GPU ----
   libera_spawnable_host_world_field_gpu_data gives a scope's World Fields in effect world. Each GPU consumer (a GPU
   particle system, a Fluid 2D or 3D) samples them in its own simulation space, which its Draw Matrix maps to effect
   world: before uploading the words for one consumer, write its Draw Matrix (row-major, column vectors, translation
   at 3, 7, 11; NULL = identity) and inverse into a copy's header. INVALID_ARGUMENT (words unchanged) for a block
   without a header or a singular or non-finite matrix. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_world_field_set_consumer_matrix(uint32_t* words,
    uint32_t wordCount, const double matrix[16]);
/* A fluid grid that the words of a scope read. Its cells never cross the CPU: the buffer of the words is larger than the words
   (*blockWords), and the engine copies cellCount * 4 floats from its own grid to word `cells`, after the fluids of the frame
   stepped and before the reader does. */
typedef struct LiberaWorldFieldFluidGrid {
    uint32_t grid;        /* libera_spawnable_host_set_fluid_grid gave this id */
    uint32_t header;      /* the first of the 28 words that libera_world_field_place_fluid_grid writes */
    uint32_t cells, cellCount;
    uint32_t otherEffect; /* 1: the fluid plays in another effect; take its grid of the frame before */
} LiberaWorldFieldFluidGrid;
/* Writes min(capacity, *outCount) grids. grids may be NULL when capacity is 0. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_world_field_fluid_grids(const uint32_t* words, uint32_t wordCount,
    LiberaWorldFieldFluidGrid* grids, uint32_t capacity, uint32_t* outCount, uint32_t* blockWords);
/* Writes the header of grid `index` into the words, with the placement that the grid was made with: domainToEffect (row-major)
   and the box and dims of the grid. INVALID_ARGUMENT (the fluid stands still) for a singular or non-finite matrix or other
   dims than the words have. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_world_field_place_fluid_grid(uint32_t* words, uint32_t wordCount,
    uint32_t index, const double domainToEffect[16], const double boxMin[3], const double boxSize[3], const uint32_t dims[3]);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_FIELDS_H */
