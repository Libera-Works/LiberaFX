#ifndef LIBERAFX_INTEROP_FLUID_H
#define LIBERAFX_INTEROP_FLUID_H

/* #139 Fluid 2D / 3D through the C ABI: the C view of liberafx/gpu/LbFluid2D.h, LbFluid3D.h, LbFluidField.h and
   LbFluidGridPool.h. Engines run the grids on their GPU API; Core decides the passes, the substeps, the shader
   constants, the Fluid Field grid and the grid pool rules. Pure functions (any thread) except the grid pool.

   Settings come from the compiled fluid program (the engine's GPU payload reader fills them). Each settings struct is
   structSize followed by the Core settings in declaration order; sourceEnabled is 0 or 1. The uniform / constant
   structs are the shader's constant layout and carry no structSize. */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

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
    LIBERA_FLUID2D_PASS_RENDER_FIELDS = 11, LIBERA_FLUID2D_PASS_RENDER_COLOR = 12, LIBERA_FLUID2D_PASS_FIELD_GRID = 13
};
/* Fluid 3D pass ids (kernel indices; 10 is Collect, which engines dispatch themselves). */
enum {
    LIBERA_FLUID3D_PASS_CLEAR = 0, LIBERA_FLUID3D_PASS_INITIALIZE_WATER = 1, LIBERA_FLUID3D_PASS_ADVECT_VELOCITY = 2,
    LIBERA_FLUID3D_PASS_APPLY_FORCES = 3, LIBERA_FLUID3D_PASS_DIVERGENCE = 4, LIBERA_FLUID3D_PASS_JACOBI = 5,
    LIBERA_FLUID3D_PASS_PROJECT_VELOCITY = 6, LIBERA_FLUID3D_PASS_ADVECT_STATE = 7, LIBERA_FLUID3D_PASS_PUBLISH = 8,
    LIBERA_FLUID3D_PASS_OUTPUT = 9, LIBERA_FLUID3D_PASS_FIELD_GRID = 11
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

typedef struct LiberaFluidWorldForce {
    int32_t fieldIndex; /* Field table index */
    uint32_t output;    /* 0 Force, 1 Direction x Influence */
    float strength;
} LiberaFluidWorldForce;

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
    uint32_t worldForceCount;
    LiberaFluidWorldForce worldForces[4];
    float colorR, colorG, colorB, colorA;
} LiberaFluid2DSettings;

/* The Fluid 2D constant buffer (672 bytes). worldForces[4..6]: domain metres to effect rows, [7..8] effect axes to
   domain axes (libera_fluid2d_set_domain_to_effect); worldFieldWordCount: the engine's World Field words. */
typedef struct LiberaFluid2DUniforms {
    float grid[4], domain[4], source[4], force[4], color[4], model[4], reaction[4];
    float forceNodes[25][4];
    float worldForces[9][4];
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
    uint32_t forceCount;
    LiberaFluid3DForceNode forces[8];
    uint32_t worldForceCount;
    LiberaFluidWorldForce worldForces[4];
} LiberaFluid3DSettings;

/* The Fluid 3D module constants (272 bytes): nine float4, then two column-major float4x4. */
typedef struct LiberaFluid3DConstants {
    float grid[4], domain[4], motion[4], source[4], sourceVelocity[4], model[4], reaction[4], color[4], time[4];
    float domainToEffect[16], effectToDomain[16];
} LiberaFluid3DConstants;
/* The Fluid 3D force node buffer: four float4 per node (8), then one per World force (4). */
typedef struct LiberaFluid3DNodes {
    float vectors[36][4];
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
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_nodes(const LiberaFluid3DSettings* settings,
    LiberaFluid3DNodes* outNodes);

/* ---- Fluid Field: the coarse grid a fluid reduces for World Fields ---- */

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFluidFieldGrid {
    uint32_t structSize;
    uint32_t factor;  /* fine cells per coarse cell an axis */
    uint32_t dims[3]; /* coarse cells */
    uint32_t reserved;
    double boxMin[3], boxSize[3]; /* domain metres */
} LiberaFluidFieldGrid;
/* After a frame's steps while a Fluid Field reads the fluid, dispatch the FIELD_GRID pass: velocity and state in,
   the coarse grid out into the Divergence scratch. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_field_grid(const LiberaFluid2DSettings* settings,
    LiberaFluidFieldGrid* outGrid);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_field_grid(const LiberaFluid3DSettings* settings,
    LiberaFluidFieldGrid* outGrid);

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

#ifdef __cplusplus
}
#endif

#endif
