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
    double speed; /* of this frame, at the position: strength, times the seconds of the frame unless it is one push */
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
    const double position[3], const LiberaCoordinateBasis* basis, LiberaFieldQueryResult* outResult);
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
    const double position[3], const LiberaCoordinateBasis* basis, LiberaFieldQueryResult* outResult);
/* #144 stage 5: the World Field origin F, host coordinates (double). Effects exchange Field data relative to F;
   unset, F is the first effect's origin at the first advance. Moving it clears the lingering wind. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_field_origin(
    LiberaEffectWorldHandle world, const double position[3], const LiberaCoordinateBasis* basis);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_get_field_origin(
    LiberaEffectWorldHandle world, const LiberaCoordinateBasis* basis, double position[3]);
/* The scene of the game that the next frame belongs to, by a number of the engine; 0: it has none now. In another scene than before
   the lingering wind is gone. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_scene(LiberaEffectWorldHandle world, uint64_t scene);
/* outCount = all events; at most capacity are written. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_physics_events(
    LiberaEffectWorldHandle world, const LiberaCoordinateBasis* basis, LiberaFieldPhysicsEvent events[],
    uint32_t capacity, uint32_t* outCount);
/* What the event adds to the velocity of a body in this frame, in host units a second, whatever the body weighs: full at the
   position of the event, nothing at the radius. body: its centre of mass, in host coordinates. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_field_push(
    const LiberaFieldPhysicsEvent* event, const double body[3], double velocity[3]);
/* #110 Bake: the root effect's Simulation Field `field` (World Field table row) velocity grid: dims, cubic cell
   size (m) and xyz floats per cell, x fastest. Call with values = NULL to get the count. */
/* #110 Bake (Flow Map): samples the root effect's World Field `field` at `count` effect-space positions (xyz
   doubles each) after the last advance; out receives force xyz, influence, distance and direction xyz (8 doubles
   per position; for an SDF Field the signed distance and the outward normal, #111). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_sample(
    LiberaSpawnableHostHandle host, uint32_t field, const double* positions, uint64_t count, double out[]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_grid(
    LiberaSpawnableHostHandle host, uint32_t field, uint32_t outDims[3], double* outCell,
    float values[], uint64_t capacity, uint64_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_field_read(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t field, uint32_t first, LiberaCpuParticleSnapshot out[], uint32_t capacity, uint32_t* outWritten);
/* W6-1: the scope's World Field bindings packed for GPU particles
   (world_field::pack layout) as of the last advance. Copies min(capacity, words)
   words to out (out may be null when capacity is 0); *outWords is the full size,
   0 when no Field is read by GPU particles or the scope has no CPU world.
   A zero container UUID and instanceId=0 select the root effect. step: as that step of the last advance had them
   (libera_spawnable_host_gpu_step); -1: as they are now. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_gpu_data(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, int32_t step,
    uint32_t out[], uint32_t capacity, uint32_t* outWords);
/* #479: the edges of the scope's Point Set `set` as the gpu-topology kernels read them (point_set::packSurface), for a GPU ribbon
   whose rule is Surface Edges: *outPoints corners and *outCount floats, of which min(capacity, *outCount) go to out. While *outRevision is
   still `known` (0: none yet), nothing is copied and *outPoints and *outCount are 0. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_surface_rows(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, uint32_t set, uint64_t known,
    float out[], uint32_t capacity, uint64_t* outRevision, uint32_t* outPoints, uint32_t* outCount);
/* W6-3 / W8-5: GPU particle system `source` (engine-chosen id) as a World Field source with
   tagCount UTF-8 tags; points are count xyz triples in effect space (one per occupied cell of the
   engine's GPU reduction) and ids one stable cell key per point. tagCount 0 removes the source.
   Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, const char* const* tags, uint32_t tagCount,
    const double* points, const uint64_t* ids, uint32_t count);
/* *outCollected = 1 when a Collect Libera Particles Field took GPU source `source` in the last
   advance (engines reduce and read back only then). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* outCollected);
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
/* Who read fluid source `source` through a Collect Libera Fluids Field in the last advance: *outReaders = 0 for nobody, else
   LIBERA_FLUID_READ_BY_CPU and LIBERA_FLUID_READ_BY_GPU. Engines reduce it only while somebody does, and read it back only
   for the CPU. */
enum { LIBERA_FLUID_READ_BY_CPU = 1, LIBERA_FLUID_READ_BY_GPU = 2 };
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fluid_field_source_readers(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* outReaders);
/* Particle Field (docs/design/field-kinds.md 10.6): GPU particle system grid `source` (engine-chosen id) for Field
   table row `field` (the program's particleFields entry), gathered by the GPU pass (shader module GpuFieldGather) and
   read back: dims[3] cells (each 1..64, at most 32768 in all), 4 fixed-point words a cell, x fastest
   (liberafx/engine/Fields/LbParticleField.h). Null dims or cells remove the source. Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_particle_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t field, const uint32_t* dims, const uint32_t* cells);
/* *outCollected = 1 when a Particle Field took source `source` in the last advance (engines gather and read back only
   then; register once with a zero grid to find out). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_particle_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* outCollected);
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

/* The grids of a fluid: the places of LiberaGpuWorkFluid2D/3D.fields (GpuWork.h). */
enum {
    LIBERA_FLUID_FIELD_NONE = -1, LIBERA_FLUID_FIELD_VELOCITY = 0, LIBERA_FLUID_FIELD_VELOCITY_SCRATCH = 1,
    LIBERA_FLUID_FIELD_STATE = 2, /* Fluid 2D: the dye */
    LIBERA_FLUID_FIELD_STATE_SCRATCH = 3, LIBERA_FLUID_FIELD_DIVERGENCE = 4, LIBERA_FLUID_FIELD_PRESSURE = 5,
    LIBERA_FLUID_FIELD_PRESSURE_SCRATCH = 6, LIBERA_FLUID_FIELD_PUBLISHED = 7 /* Fluid 3D only */
};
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
    uint8_t sourceEnabled;
    uint8_t sourceSetsSpeed; /* 1: what is inside the source has its velocity; 0: it only pours */
    uint8_t reserved0[2];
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
    float sourceRing; /* the source pours on a ring with this radius, in domain metres, sourceRadius to both sides of it (0: in a circle) */
    float drainX, drainY, drainRadius, drainStrength; /* the drain: so much of the fluid in its middle goes away in a second (0: none) */
} LiberaFluid2DSettings;

/* INVALID_ARGUMENT when a setting is out of range. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_validate(const LiberaFluid2DSettings* settings);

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
    uint8_t sourceEnabled;
    uint8_t sourceSetsSpeed; /* 1: what is inside the source has its velocity; 0: it only pours */
    uint8_t reserved0[2];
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
    int32_t filledBy;    /* the Field that gives a smoke its shape: Field table index, -1 for none */
    float fillAmount, fillErosion, fillErosionSize; /* the density where that Field is 1; how much noise eats from the edge (0..1); its size in metres */
    uint32_t still;      /* 1: only that shape. Nothing moves, and it is made again only when the shape changes */
} LiberaFluid3DSettings;

/* The Fluid 3D force node buffer: four float4 per node (8). */
typedef struct LiberaFluid3DNodes {
    float vectors[32][4];
} LiberaFluid3DNodes;

enum { LIBERA_FLUID3D_MAXIMUM_CELLS = 1864135 /* the 256 MiB budget at 144 bytes a cell */ };

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_validate(const LiberaFluid3DSettings* settings);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_nodes(const LiberaFluid3DSettings* settings,
    LiberaFluid3DNodes* outNodes);

/* The light of the engine's scene for one fluid. Colours are linear: what a white matte surface that faces the light shows. */
typedef struct LiberaFluid3DSceneLight {
    uint32_t known;   /* 1 towards and sun, 2 ambient, 3 both; what is not known comes from the fluid's own light */
    float towards[3]; /* to the light, along the world's axes (any length) */
    float sun[3];     /* 0 0 0: the scene has no directional light */
    float ambient[3]; /* the light from all around */
} LiberaFluid3DSceneLight;
/* The lights of Light Renderers that reach a box best, for what you light yourself: a Fluid 3D whose light has effectLights
   (libera_fluid3d_light). Nobody pays for it before the first update: only then do the cards of that world keep their lights for it. */
typedef struct LiberaBoxLightsState* LiberaBoxLightsHandle;
typedef struct LiberaBoxLights {
    uint32_t count;      /* 0..4; what lies behind them is 0 */
    float places[4][4];  /* along the axes of the box, in its metres (0 .. size): xyz, w the radius */
    float colors[4][4];  /* linear, at one metre of the box; w 0 */
} LiberaBoxLights;
/* Keep one with each box: a light keeps its place until another is clearly stronger, and a change fades. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_box_lights_create(LiberaBoxLightsHandle* outLights);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_box_lights_destroy(LiberaBoxLightsHandle lights);
/* Once per frame, one thread at a time. world: that of the cards; 0 gives none. boxToWorld: 4 x 4, row-major, column vectors, your world.
   without: the play (LiberaLightCardInput) whose lights are left out, 0: none; give that of a fluid whose plan has embers, as its fire
   lights it already. size: of the box in its metres. time: seconds; the same time twice changes no choice. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_box_lights_update(LiberaBoxLightsHandle lights, uint64_t world, uint64_t without,
    const double boxToWorld[16], const float size[3], double time, LiberaBoxLights* outLights);

/* What a lit fluid needs for a frame: the light grid (an RGBA16F 3D texture, shader module fluid-3d-light, or
   fluid-3d-light-points when lights is not 0) and the constants. */
typedef struct LiberaFluid3DLightPlan {
    uint32_t structSize;
    uint32_t version;  /* of the grid: dispatch Light when it is not the number that the grid was made from, or after a step */
    uint32_t cells[3]; /* texels of the light grid; all 0: this fluid is not lit */
    uint32_t embers;   /* 1: a second texture of this size; dispatch Embers into it before Light. 0: bind a stand-in */
    uint32_t lights;   /* of Light Renderers, 0..4 */
    float grid[7][4];  /* Grid, Domain, LightCells, LightDirection, Look, FireColor, Glow */
    float points[8][4]; /* behind them in fluid-3d-light-points: Place0..3, Color0..3 */
    float draw[5][4];  /* fluid-3d-volume-lit: SunDirection, Sun, Ambient, ShadowColor, SmokeColor */
} LiberaFluid3DLightPlan;
/* The light of one fluid in this frame. Keep the plan with the fluid: a call reads what the last one answered. Before the first
   call all of it is 0 but structSize. boxToWorld: 4 x 4, row-major, column vectors. A fluid that is not lit (light off, or water)
   gives a plan of zeros. lights: of libera_box_lights_update for this box, or NULL: none; a fluid whose effectLights is 0 does not
   read them. After LIBERA_INVALID_ARGUMENT (a value that is no number, a flat box) the plan is as before. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_light(const LiberaFluid3DSettings* settings,
    const LiberaFluid3DSceneLight* scene, const LiberaBoxLights* lights, const double boxToWorld[16], LiberaFluid3DLightPlan* inOutPlan);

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

/* ---- The graphics memory of one effect (LbEffectMemory.h) ---- */

/* Whether an effect that holds `held` bytes may take `wanted` more: *outBytes = 0. Otherwise *outBytes is the length of the message for the log
   without its NUL, and text (if given) receives it, NUL-terminated and cut to capacity. effect: UTF-8 name for the message. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_memory_refusal(const char* effect, uint32_t effectLength,
    uint64_t held, uint64_t wanted, char* text, uint32_t capacity, uint32_t* outBytes);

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
    const float value[3], const uint32_t dims[3], uint32_t cells[], uint64_t cellWordCount);
/* The gather pass's rows GridRow0..2: simulation position -> grid coordinates. drawMatrix: the GPU system's Draw
   Matrix (row-major, column vectors; NULL = identity). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_field_grid_from_simulation(
    const double drawMatrix[16], const double boxMin[3], double cell, float rows[12]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_particle_field(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t index, LiberaGpuParticleField* outField);

/* ---- World Fields on the GPU ----
   libera_spawnable_host_world_field_gpu_data gives a scope's World Fields in effect world. Each GPU consumer (a GPU
   particle system, a Fluid 2D or 3D) samples them in its own simulation space, which its Draw Matrix maps to effect
   world: before uploading the words for one consumer, write its Draw Matrix (row-major, column vectors, translation
   at 3, 7, 11; NULL = identity) and inverse into a copy's header. INVALID_ARGUMENT (words unchanged) for a block
   without a header or a singular or non-finite matrix. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_world_field_set_consumer_matrix(uint32_t words[],
    uint32_t wordCount, const double matrix[16]);
/* A fluid grid that the words of a scope read. Its cells never cross the CPU: the buffer of the words is larger than the words
   (*outBlockWords), and the engine copies cellCount * 4 floats from its own grid to word `cells`, after the fluids of the frame
   stepped and before the reader does. */
typedef struct LiberaWorldFieldFluidGrid {
    uint32_t grid;        /* `grid` of the fluid's LiberaGpuSourceState */
    uint32_t header;      /* the first of the 28 words that libera_world_field_place_fluid_grid writes */
    uint32_t cells, cellCount;
    uint32_t otherEffect; /* 1: the fluid plays in another effect; take its grid of the frame before */
} LiberaWorldFieldFluidGrid;
/* Writes min(capacity, *outCount) grids. grids may be NULL when capacity is 0. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_world_field_fluid_grids(const uint32_t* words, uint32_t wordCount,
    LiberaWorldFieldFluidGrid grids[], uint32_t capacity, uint32_t* outCount, uint32_t* outBlockWords);
/* Writes the header of grid `index` into the words, with the placement that the grid was made with: domainToEffect (row-major)
   and the box and dims of the grid. INVALID_ARGUMENT (the fluid stands still) for a singular or non-finite matrix or other
   dims than the words have. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_world_field_place_fluid_grid(uint32_t words[], uint32_t wordCount,
    uint32_t index, const double domainToEffect[16], const double boxMin[3], const double boxSize[3], const uint32_t dims[3]);
/* One analytic shape of an SDF Field, in the Field's local space. operation: 0 union, 1 subtract, 2 intersect, 3-5 the same,
   smooth. primitive: 0 sphere (size x: radius), 1 box (half size), 2 capsule (radius, half length along Y), 3 torus (major,
   minor radius, in the XZ plane), 4 plane (normal +Y). rotation: unit quaternion x, y, z, w. */
typedef struct LiberaSdfShape {
    uint32_t operation, primitive;
    double smooth;
    double center[3];
    double rotation[4];
    double size[3];
} LiberaSdfShape;
/* The signed distance (local metres) of the shapes, folded first to last, at count local points (xyz doubles): what particles
   read of an SDF Field. For tools that bake it. INVALID_ARGUMENT for no or more than 32 shapes or an unknown number. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_sdf_shapes_distance(const LiberaSdfShape shapes[], uint32_t shapeCount,
    const double* positions, uint64_t count, double out[]);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_FIELDS_H */
