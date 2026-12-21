#ifndef LIBERAFX_INTEROP_GPU_LAYOUT_H
#define LIBERAFX_INTEROP_GPU_LAYOUT_H

/* #139 GPU particle constants and the Particle Field grid through the C ABI: the C view of
   liberafx/gpu/LbGpuParticleLayout.h and liberafx/LbParticleField.h. Pure functions: any thread. */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- GPU particle layout ---- */

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuParticleLayout {
    uint32_t structSize;
    uint32_t particleStrideBytes;     /* one particle without custom lanes */
    uint32_t uniformBufferBytes;
    uint32_t instructionBytes;        /* #225: one LGPK instruction (the header is 64 bytes) */
    uint32_t kernelThreadsX;
    uint32_t maxRegisterWords;        /* #225: register words per particle and kernel */
    uint32_t maxParticlesPerPlayer;
    uint32_t maxFlowSteps;
    uint32_t maxTextureSlots;         /* flow maps, Fluid 2D fields, Fluid 3D volumes, Scene Depth: one each */
    uint32_t maxFlowBytes;
    uint32_t flowHeaderBytes;
    uint32_t fieldMappingRowsPerSlot; /* FieldMappings: rows per texture slot */
    uint32_t discontinuityRow;        /* then the Owner Discontinuity rows */
    uint32_t discontinuityRowCount;
    uint32_t fieldMappingRowCount;
    uint32_t packetVersion, metadataVersion;
    uint32_t attributeCount;          /* built-in LGPK slots */
    uint32_t attributeTypes[12];      /* the value type of each built-in slot */
    uint32_t uniformCount;
    uint32_t uniformByteOffsets[10];  /* capacity, count, spawnStart, spawnCount, deltaTime, time, emitterSeed,
                                         spawnTotal (#213), emitterPosition, padding */
    uint32_t reserved;
    uint64_t maxWorkBytes;
    double maxSpawnRate;
    char packetMagic[4];              /* "LGPK", not NUL-terminated */
    uint32_t reserved2;
} LiberaGpuParticleLayout;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_layout(LiberaGpuParticleLayout* outLayout);
/* Bytes of capacity particles with customStride float lanes each. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_storage_bytes(uint32_t capacity,
    uint32_t customStride, uint64_t* outBytes);
/* Whether an attribute slot (built-in, or a custom lane after them) may hold a value type. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_valid_attribute(uint32_t slot, uint32_t type,
    uint32_t customStride, uint32_t* outValid);
/* The presentation texture: texels a particle takes (stride) and particles a row (columns; 0 = does not fit in
   maxDimension x maxDimension). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_presentation(uint32_t capacity,
    uint32_t customStride, uint32_t maxDimension, uint32_t* outStride, uint32_t* outColumns);

/* ---- Particle Field: particles gathered into a grid ----
   A cell is 4 words: the weight sum and three value sums, fixed-point so the sum is order-independent (the GPU
   gather kernel runs the same arithmetic). Engines read the GPU grid back and hand it to
   libera_spawnable_host_set_particle_field_source. */

enum {
    LIBERA_PARTICLE_FIELD_WORDS_PER_CELL = 4, LIBERA_PARTICLE_FIELD_MAX_PARTICLES = 65536,
    LIBERA_PARTICLE_FIELD_MAX_AXIS_CELLS = 64, LIBERA_PARTICLE_FIELD_MAX_CELLS = 32768
};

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

#ifdef __cplusplus
}
#endif

#endif
