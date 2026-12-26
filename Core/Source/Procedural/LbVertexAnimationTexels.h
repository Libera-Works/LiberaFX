#pragma once

// What LbVertexAnimationShader.generated.inl needs to run as C++: the texture that its LIBERA_LOAD reads (#574). Include LbFloatPolicy.h
// first, and the .inl in a namespace that sees liberafx::gpu_reference.
#include "../Gpu/LbLslCpp.h"
#include "liberafx/engine/Procedural/LbVertexAnimation.h"

#include <cstddef>

namespace liberafx::gpu_reference
{
struct VertexAnimationTexels final
{
    const vertex_animation::Texture& texture;
    auto load(int2 at) const -> float4
    {
        const auto* lanes = texture.texels.data() + (static_cast<std::size_t>(at.y) * texture.width + static_cast<std::size_t>(at.x)) * 4;
        return {lanes[0] / 65535.0f, lanes[1] / 65535.0f, lanes[2] / 65535.0f, lanes[3] / 65535.0f};
    }
};

// frames, rows a frame, 1 = loops, 1 = pieces: the `shape` of the shader.
inline auto vertexAnimationShape(const vertex_animation::Animation& animation, const vertex_animation::Texture& texture) -> float4
{
    return {static_cast<float>(animation.frames), static_cast<float>(texture.rowsPerFrame), animation.loop ? 1.0f : 0.0f,
        animation.movement == vertex_animation::Movement::Pieces ? 1.0f : 0.0f};
}
} // namespace liberafx::gpu_reference
