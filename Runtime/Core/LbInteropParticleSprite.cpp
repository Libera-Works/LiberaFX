// #139 particle sprite animation through the C ABI (liberafx/LbInteropParticleSprite.h).
#include "LbInteropInternal.h"
#include "LbInteropDrawDescriptionInternal.h"
#include "liberafx/LbInteropParticleSprite.h"
#include "liberafx/LbParticleSprite.h"

#include <algorithm>
#include <new>

struct LiberaParticleSpriteAnimation final {
    liberafx::ParticleSpriteAnimation animation;
};

namespace interop_particle_sprite_detail {

auto create(const double* values, std::size_t count, std::size_t parts, LiberaParticleSpriteAnimationHandle* out)
    -> LiberaResult
{
    auto* handle = new (std::nothrow) LiberaParticleSpriteAnimation{};
    if (!handle) return LIBERA_OUT_OF_MEMORY;
    const auto result = handle->animation.configure(values, count, parts);
    if (result != liberafx::Result::Ok) {
        delete handle;
        return liberafx::interop_detail::toLiberaResult(result);
    }
    *out = handle;
    return LIBERA_OK;
}

void write(const liberafx::ParticleSpriteSample& sample, LiberaParticleSpriteSample& out)
{
    out.structSize = sizeof(LiberaParticleSpriteSample);
    out.cell = sample.cell;
    std::copy(sample.uv, sample.uv + 4, out.uv);
    out.x = sample.x;
    out.y = sample.y;
    out.rotation = sample.rotation;
    out.scaleX = sample.scaleX;
    out.scaleY = sample.scaleY;
    std::copy(sample.nextUv, sample.nextUv + 4, out.nextUv);
    out.blend = sample.blend;
    out.framePosition = sample.framePosition;
    out.frameCount = sample.frameCount;
    out.phase = sample.phase;
}

} // namespace interop_particle_sprite_detail
using namespace interop_particle_sprite_detail;

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_create(const double* values, uint64_t valueCount,
    uint32_t partCount, LiberaParticleSpriteAnimationHandle* outAnimation)
{
    if (!outAnimation) return LIBERA_INVALID_ARGUMENT;
    *outAnimation = nullptr;
    if (!values || valueCount == 0 || valueCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    return create(values, static_cast<std::size_t>(valueCount), partCount, outAnimation);
}

LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_from_draw(LiberaRenderDescriptionHandle description,
    uint32_t draw, LiberaParticleSpriteAnimationHandle* outAnimation)
{
    if (!outAnimation) return LIBERA_INVALID_ARGUMENT;
    *outAnimation = nullptr;
    if (!description || draw >= description->description.draws.size()) return LIBERA_INVALID_ARGUMENT;
    const auto& sprite = description->description.draws[draw].spriteAnimation;
    if (!sprite || sprite->values.empty()) return LIBERA_INVALID_ARGUMENT;
    return create(sprite->values.data(), sprite->values.size(), sprite->partCount, outAnimation);
}

void LIBERA_INTEROP_CALL libera_particle_sprite_animation_destroy(LiberaParticleSpriteAnimationHandle animation)
{
    delete animation;
}

LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_info(LiberaParticleSpriteAnimationHandle animation,
    LiberaParticleSpriteAnimationInfo* outInfo)
{
    if (!animation) return LIBERA_INVALID_HANDLE;
    if (!outInfo || outInfo->structSize < sizeof(LiberaParticleSpriteAnimationInfo)) return LIBERA_INVALID_ARGUMENT;
    auto full = LiberaParticleSpriteAnimationInfo{};
    full.structSize = sizeof(full);
    full.partCount = static_cast<uint32_t>(animation->animation.partCount());
    full.gpuCompatible = animation->animation.gpuCompatible() ? 1u : 0u;
    *outInfo = full;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_texture_matches(
    LiberaParticleSpriteAnimationHandle animation, uint32_t width, uint32_t height, uint32_t* outMatches)
{
    if (!animation) return LIBERA_INVALID_HANDLE;
    if (!outMatches) return LIBERA_INVALID_ARGUMENT;
    *outMatches = animation->animation.textureMatches(width, height) ? 1u : 0u;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_sample(LiberaParticleSpriteAnimationHandle animation,
    uint32_t part, double age, uint32_t frameBlend, LiberaParticleSpriteSample* outSample)
{
    if (!animation) return LIBERA_INVALID_HANDLE;
    if (!outSample || outSample->structSize < sizeof(LiberaParticleSpriteSample)) return LIBERA_INVALID_ARGUMENT;
    auto sample = liberafx::ParticleSpriteSample{};
    const auto result = animation->animation.sample(part, age, sample, frameBlend != 0);
    if (result != liberafx::Result::Ok) return liberafx::interop_detail::toLiberaResult(result);
    write(sample, *outSample);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_sample_many(
    LiberaParticleSpriteAnimationHandle animation, uint32_t part, const double* ages, uint32_t count,
    uint32_t frameBlend, LiberaParticleSpriteSample* samples)
{
    if (!animation) return LIBERA_INVALID_HANDLE;
    if (count && (!ages || !samples)) return LIBERA_INVALID_ARGUMENT;
    auto sample = liberafx::ParticleSpriteSample{};
    for (auto index = 0u; index < count; ++index) {
        const auto result = animation->animation.sample(part, ages[index], sample, frameBlend != 0);
        if (result != liberafx::Result::Ok) return liberafx::interop_detail::toLiberaResult(result);
        write(sample, samples[index]);
    }
    return LIBERA_OK;
}

} // extern "C"
