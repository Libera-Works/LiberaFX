#ifndef LIBERAFX_INTEROP_PARTICLE_SPRITE_H
#define LIBERAFX_INTEROP_PARTICLE_SPRITE_H

/* #139 particle sprite animation through the C ABI: the C view of liberafx/LbParticleSprite.h
   (ParticleSpriteAnimation). The timeline values come from a draw's LIBERA_DRAW_LIST_SPRITE_ANIMATION list
   (liberafx/LbInteropDrawDescription.h) or a GPU renderer's spriteAnimation. An animation is immutable once created:
   sample it from any thread. */

#include "liberafx/LbInteropDrawDescription.h"

#ifdef __cplusplus
extern "C" {
#endif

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
    uint32_t frameBlend, LiberaParticleSpriteSample* samples);

#ifdef __cplusplus
}
#endif

#endif
