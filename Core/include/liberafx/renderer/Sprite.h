#ifndef LIBERAFX_RENDERER_SPRITE_H
#define LIBERAFX_RENDERER_SPRITE_H

/* LIBERA FX C interface: Sprites: atlas sampling, sprite animation, CPU sprites on the engine's GPU sprite path. */

#include "liberafx/Base.h"
#include "liberafx/renderer/RenderGraph.h"
#include "liberafx/renderer/Draw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaAtlasFrame {
    uint32_t frameIndex;
    float u, v, width, height;
} LiberaAtlasFrame;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaSpriteVertex {
    float x, y, z;
    float u, v;
    float r, g, b, a;
} LiberaSpriteVertex;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_sample_sprite_atlas(
    double frame, uint32_t columns, uint32_t rows, LiberaAtlasFrame* outFrame);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_sample_sprite_rect(
    uint32_t frameIndex, float u, float v, float width, float height, LiberaAtlasFrame* outFrame);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_sample_sprite_sequence(
    double frameInput, double elapsedSeconds, double fps, const double* durationFrames,
    uint32_t frameCount, uint32_t startFrame, uint32_t endFrame, uint32_t loop,
    uint32_t playing, uint32_t* outFrameIndex);
/* Top-left-origin UVs; four vertices in TL, TR, BR, BL order. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_make_sprite_quad(
    const LiberaAtlasFrame* frame, float width, float height, LiberaSpriteVertex outVertices[4]);

enum {
    LIBERA_DRAW_SPRITE = 0, LIBERA_DRAW_MODEL = 1, LIBERA_DRAW_METABALL = 2, LIBERA_DRAW_RIBBON = 3,
    LIBERA_DRAW_DEBUG_TEXT = 4, LIBERA_DRAW_DEBUG_MODEL = 5, LIBERA_DRAW_DECAL = 6,
    LIBERA_DRAW_PROJECT = 7, /* #302 a renderer of the project (liberafx/renderer/Project.h) */
    LIBERA_DRAW_LIGHT = 8 /* #150 particles that light the scene (liberafx/renderer/Light.h) */
};

/* particleLayout & this: how many rows of 16 bytes a packed particle has (gpu/LbGpuLayout.generated.h). */
#define LIBERA_CPU_SPRITE_GPU_LAYOUT_ROWS 63u

enum { LIBERA_CPU_SPRITE_GPU_INPUT_SEED = 0, LIBERA_CPU_SPRITE_GPU_INPUT_ID = 1, LIBERA_CPU_SPRITE_GPU_INPUT_NORMALIZED_AGE = 2,
    LIBERA_CPU_SPRITE_GPU_INPUT_ORIENTATION = 3, LIBERA_CPU_SPRITE_GPU_INPUT_CUSTOM = 4 };
/* How the Render Graph's Position output follows the particle (none: the scene-wide box unless Fixed). */
enum { LIBERA_CPU_SPRITE_GPU_POSITION_NONE = 0, LIBERA_CPU_SPRITE_GPU_POSITION_PARTICLE = 1,
    LIBERA_CPU_SPRITE_GPU_POSITION_DRAWN_PARTICLE = 2 };
/* What the Size output is: unknown, the particle size times the Draw scale, or sizeConstant. */
enum { LIBERA_CPU_SPRITE_GPU_SIZE_NONE = 0, LIBERA_CPU_SPRITE_GPU_SIZE_PARTICLE = 1, LIBERA_CPU_SPRITE_GPU_SIZE_CONSTANT = 2 };

/* One CustomData word range the program reads (LIBERA_DRAW_LIST_CPU_SPRITE_GPU_INPUTS). */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaCpuSpriteGpuInput {
    uint32_t source; /* LIBERA_CPU_SPRITE_GPU_INPUT_* */
    uint32_t index;  /* Particle Custom slot (custom only) */
    uint32_t offset; /* first word within the particle's customStride words */
    uint32_t width;  /* 4 for orientation, else 1 */
} LiberaCpuSpriteGpuInput;

/* A draw's GPU program; hasProgram 0 when the sprite stays on the CPU path (LIBERA_DRAW_STRING_GPU_RENDER_FALLBACK). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawCpuSpriteGpu {
    uint32_t structSize;
    uint32_t hasProgram;
    uint32_t stride, instructions, registers; /* the Render-stage packet's output stride, instructions and registers */
    int32_t slots[6];                         /* sprite output offsets: position, right, up, size, color */
    uint32_t customStride, inputCount;
    uint32_t positionSource, sizeSource;      /* LIBERA_CPU_SPRITE_GPU_POSITION_*, LIBERA_CPU_SPRITE_GPU_SIZE_* */
    uint32_t particleLayout;                  /* the rows of an uploaded particle, for the pack call and the shaders' ParticleLayout */
    double sizeConstant[2];
} LiberaDrawCpuSpriteGpu;

/* A box (positions through instance rows); valid 0 when no position was finite. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuSpriteGpuBox {
    double min[3];
    double max[3];
    uint32_t valid, reserved;
} LiberaCpuSpriteGpuBox;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_cpu_sprite_gpu(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaDrawCpuSpriteGpu* outInfo);

/* Packs count particles: particleWords gets the rows of particleLayout (the draw's), customWords customStride
   floats each (may be null when customStride is 0), filled from inputs. custom holds the Particle Custom values,
   customSlots doubles each. randoms (may be null) replaces each particle's instance random (a Procedural Material
   sprite's material value standard[3]). LIBERA_INVALID_ARGUMENT when an input reads a slot past customSlots. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_pack(const LiberaCpuSpriteGpuInput* inputs,
    uint32_t inputCount, uint32_t customStride, uint32_t particleLayout, const LiberaRenderParticle* particles, uint64_t count, const double* custom,
    uint32_t customSlots, uint32_t particleWords[], float customWords[], const float* randoms);

/* The box of the particles' positions through rows (3 x 4, row-major, column vectors). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_position_box(const LiberaRenderParticle* particles,
    uint64_t count, const double rows[12], LiberaCpuSpriteGpuBox* outBox);

/* How far the drawn instances (16 floats each: rows 0-2, colour) reach past positions, each placing the mesh box
   meshCentre +- meshExtent; negative when none is drawn. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_reach(const float* instances, uint64_t count,
    const double meshCentre[3], const double meshExtent[3], const LiberaCpuSpriteGpuBox* positions, double* outReach);

/* The CPU estimate of a one-quad sprite's reach for a draw's sizeSource / sizeConstant (negative when unknown). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_size_reach(uint32_t sizeSource,
    const double sizeConstant[2], const LiberaRenderParticle* particles, uint64_t count, double sizeScale, double lengthScale,
    double* outReach);

typedef struct LiberaParticleSpriteAnimation* LiberaParticleSpriteAnimationHandle;

/* One part at one particle age. uv / nextUv: the current and next cell (u, v, width, height, top-left origin); x, y,
   rotation, scaleX, scaleY: the part's transform; blend (0 unless frame blending), framePosition (index + fraction),
   frameCount and phase (0..1 through the timeline after looping): the material flipbook channels 4-15. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaParticleSpriteSample {
    uint32_t structSize;
    uint32_t cell;
    double uv[4];
    double x, y, rotation, scaleX, scaleY;
    double nextUv[4];
    double blend, framePosition, frameCount, phase;
} LiberaParticleSpriteSample;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaParticleSpriteAnimationInfo {
    uint32_t structSize;
    uint32_t partCount;
    uint32_t gpuCompatible; /* every frame and key time still increases at float precision */
    uint32_t reserved;
} LiberaParticleSpriteAnimationInfo;

/* INVALID_BINARY when the timeline breaks its rules (headers, frame order, cell rects, trailing data), NON_FINITE
   for a non-finite value. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_create(const double* values,
    uint64_t valueCount, uint32_t partCount, LiberaParticleSpriteAnimationHandle* outAnimation);
/* A sprite draw's timeline (LIBERA_DRAW_HAS_SPRITE_ANIMATION); INVALID_ARGUMENT when the draw has none. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_from_draw(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaParticleSpriteAnimationHandle* outAnimation);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_particle_sprite_animation_destroy(
    LiberaParticleSpriteAnimationHandle animation);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_info(
    LiberaParticleSpriteAnimationHandle animation, LiberaParticleSpriteAnimationInfo* outInfo);
/* *outMatches 1 when every part was authored for a texture of this size. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_texture_matches(
    LiberaParticleSpriteAnimationHandle animation, uint32_t width, uint32_t height, uint32_t* outMatches);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_sample(
    LiberaParticleSpriteAnimationHandle animation, uint32_t part, double age, uint32_t frameBlend,
    LiberaParticleSpriteSample* outSample);
/* The same for count particles: ages[i] -> samples[i] (samples[i].structSize is not read). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_sample_many(
    LiberaParticleSpriteAnimationHandle animation, uint32_t part, const double* ages, uint32_t count,
    uint32_t frameBlend, LiberaParticleSpriteSample samples[]);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaAtlasFrame) == 20 &&
    LIBERA_INTEROP_ALIGNOF(LiberaAtlasFrame) == 4);
LIBERA_INTEROP_ASSERT(offsetof(LiberaAtlasFrame, frameIndex) == 0 &&
    offsetof(LiberaAtlasFrame, u) == 4 &&
    offsetof(LiberaAtlasFrame, v) == 8 &&
    offsetof(LiberaAtlasFrame, width) == 12 &&
    offsetof(LiberaAtlasFrame, height) == 16);
LIBERA_INTEROP_ASSERT(sizeof(LiberaSpriteVertex) == 36 &&
    LIBERA_INTEROP_ALIGNOF(LiberaSpriteVertex) == 4);
LIBERA_INTEROP_ASSERT(offsetof(LiberaSpriteVertex, x) == 0 &&
    offsetof(LiberaSpriteVertex, y) == 4 &&
    offsetof(LiberaSpriteVertex, z) == 8 &&
    offsetof(LiberaSpriteVertex, u) == 12 &&
    offsetof(LiberaSpriteVertex, v) == 16 &&
    offsetof(LiberaSpriteVertex, r) == 20 &&
    offsetof(LiberaSpriteVertex, g) == 24 &&
    offsetof(LiberaSpriteVertex, b) == 28 &&
    offsetof(LiberaSpriteVertex, a) == 32);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_SPRITE_H */
