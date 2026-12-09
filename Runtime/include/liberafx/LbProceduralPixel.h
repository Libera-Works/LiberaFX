#ifndef LIBERAFX_PROCEDURAL_PIXEL_H
#define LIBERAFX_PROCEDURAL_PIXEL_H

#include "liberafx/LbProceduralModel.h"

#ifdef __cplusplus
extern "C" {
#endif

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

#pragma pack(push, 8)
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
#pragma pack(pop)

/* CPU sampling is a numerical reference/explicit preview path, not normal
   animated texture playback. Animated Texture2D evaluation belongs on GPU.
   Material-only sample ops use a caller-supplied image sampler. */
typedef LiberaResult (LIBERA_INTEROP_CALL *LiberaProceduralPixelSampleTexture)(
    void* context, uint32_t slot, float u, float v, float rgba[4]);

LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_validate(
    const LiberaProceduralPixelProgram* program,
    const LiberaProceduralPixelOperation* operations, uint32_t operationCount,
    uint32_t* usesTime);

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

#ifdef __cplusplus
}
static_assert(sizeof(LiberaProceduralPixelOperation) == 64, "Procedural pixel operation ABI");
static_assert(sizeof(LiberaProceduralPixelProgram) == 16, "Procedural pixel program ABI");
static_assert(sizeof(LiberaParticleMaterialValues) == 96, "Particle material ABI");
#endif
#endif
