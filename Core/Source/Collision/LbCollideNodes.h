#pragma once

#include "../Constraints/LbConstraintFormulas.generated.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <array>
#include <cmath>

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

template <class T>
struct CollideVector3
{
    T x = 0;
    T y = 0;
    T z = 0;
};
using CollideFloat3 = CollideVector3<float>;

template <class T> auto add(CollideVector3<T> a, CollideVector3<T> b) noexcept -> CollideVector3<T> { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
template <class T> auto sub(CollideVector3<T> a, CollideVector3<T> b) noexcept -> CollideVector3<T> { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
template <class T> auto scale(CollideVector3<T> a, T s) noexcept -> CollideVector3<T> { return {a.x * s, a.y * s, a.z * s}; }
template <class T> auto dot(CollideVector3<T> a, CollideVector3<T> b) noexcept -> T { return a.x * b.x + a.y * b.y + a.z * b.z; }
template <class T> auto length(CollideVector3<T> a) noexcept -> T { return std::sqrt(dot(a, a)); }

// normal points away from the solid side; distance is the point's distance from the surface along it.
template <class T>
struct CollideContact
{
    CollideVector3<T> normal{0, 1, 0};
    T distance = 0;
};

// Where a point meets a shape: the one test of the Collide nodes (float) and of a Constraint's shapes (double, #193).
// center and size are collideShape's.
template <class T>
auto collideContact(CollideShape shape, bool inside, CollideVector3<T> position, CollideVector3<T> center, CollideVector3<T> size) noexcept
    -> CollideContact<T>
{
    const auto contact = constraint_formula::LiberaConstraintContact<T>(
        static_cast<gpu_reference::uint>(shape), inside, {position.x, position.y, position.z}, {center.x, center.y, center.z},
        {size.x, size.y, size.z});
    return {{contact.x, contact.y, contact.z}, contact.w};
}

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
