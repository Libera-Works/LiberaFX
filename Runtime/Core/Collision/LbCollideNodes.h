#pragma once

#include "liberafx/LbVfxRuntime.h"
#include <array>

// #167 Collide Plane / Sphere / Box: collision without a Field for CPU particles. The response is the GPU
// Collide's (Scene Depth, GpuParticle.lsl op 56) and the shapes are the GPU Collide Shape operation's, which
// LiberaFx.Converter.Gpu/GpuCollideLowering.cs lowers to existing GPU math with the same steps as collideShape below.
namespace liberafx::collide_node_detail
{
constexpr auto kLbCollideNodeCount = 3;
using CollideNodeDescriptors = std::array<CustomNodeDescriptor, kLbCollideNodeCount>;
auto collideNodeDescriptors() noexcept -> const CollideNodeDescriptors&;

enum class CollideShape : int
{
    Plane = 0,
    Sphere = 1,
    Box = 2
};

struct CollideFloat3
{
    float x = 0;
    float y = 0;
    float z = 0;
};

struct CollideResult
{
    CollideFloat3 position{};
    CollideFloat3 velocity{};
    float hit = 0;
};

// settings = (particle radius, bounce, friction). center = plane point, sphere or box center; size = plane normal,
// (sphere radius, -, -) or box half size. inside keeps particles inside a sphere or box instead of outside it.
auto collideShape(CollideShape shape, bool inside, CollideFloat3 position, CollideFloat3 velocity, CollideFloat3 settings,
    CollideFloat3 center, CollideFloat3 size) noexcept -> CollideResult;
} // namespace liberafx::collide_node_detail
