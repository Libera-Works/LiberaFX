#pragma once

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

constexpr auto kLbCollideEpsilon = 1e-6f;

template <class T> auto add(CollideVector3<T> a, CollideVector3<T> b) noexcept -> CollideVector3<T> { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
template <class T> auto sub(CollideVector3<T> a, CollideVector3<T> b) noexcept -> CollideVector3<T> { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
template <class T> auto scale(CollideVector3<T> a, T s) noexcept -> CollideVector3<T> { return {a.x * s, a.y * s, a.z * s}; }
template <class T> auto dot(CollideVector3<T> a, CollideVector3<T> b) noexcept -> T { return a.x * b.x + a.y * b.y + a.z * b.z; }
template <class T> auto length(CollideVector3<T> a) noexcept -> T { return std::sqrt(dot(a, a)); }
template <class T> auto signOf(T value) noexcept -> T { return value < 0 ? T{-1} : T{1}; }

// The unit direction of a, or straight up when a is (nearly) zero.
template <class T> auto direction(CollideVector3<T> a) noexcept -> CollideVector3<T>
{
    constexpr auto epsilon = static_cast<T>(kLbCollideEpsilon);
    const auto size = length(a);
    return size > epsilon ? scale(a, T{1} / (size > epsilon ? size : epsilon)) : CollideVector3<T>{0, 1, 0};
}

// The nearest face of a box (half size h) to a point local inside it: its outward normal and the distance to it.
template <class T> auto nearestFace(CollideVector3<T> local, CollideVector3<T> h, CollideVector3<T>& normal) noexcept -> T
{
    const auto ax = h.x - std::fabs(local.x);
    const auto ay = h.y - std::fabs(local.y);
    const auto az = h.z - std::fabs(local.z);
    const auto least = std::fmin(ax, std::fmin(ay, az));
    if (!(least < ax))
    {
        normal = {signOf(local.x), 0, 0};
    }
    else if (!(least < ay))
    {
        normal = {0, signOf(local.y), 0};
    }
    else
    {
        normal = {0, 0, signOf(local.z)};
    }
    return least;
}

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
    constexpr auto epsilon = static_cast<T>(kLbCollideEpsilon);
    auto contact = CollideContact<T>{};
    const auto local = sub(position, center);
    if (shape == CollideShape::Plane)
    {
        contact.normal = direction(size);
        contact.distance = dot(local, contact.normal);
    }
    else if (shape == CollideShape::Sphere)
    {
        const auto away = direction(local);
        const auto reach = length(local);
        contact.normal = inside ? scale(away, T{-1}) : away;
        contact.distance = inside ? size.x - reach : reach - size.x;
    }
    else
    {
        const auto h = CollideVector3<T>{std::fmax(size.x, T{0}), std::fmax(size.y, T{0}), std::fmax(size.z, T{0})};
        auto face = CollideVector3<T>{};
        const auto toFace = nearestFace(local, h, face);
        if (inside)
        {
            contact.normal = scale(face, T{-1});
            contact.distance = toFace;
        }
        else
        {
            const auto clamped = CollideVector3<T>{std::fmax(std::fmin(local.x, h.x), -h.x), std::fmax(std::fmin(local.y, h.y), -h.y),
                std::fmax(std::fmin(local.z, h.z), -h.z)};
            const auto outside = sub(local, clamped);
            const auto gap = length(outside);
            const auto isOutside = gap > epsilon;
            contact.normal = isOutside ? scale(outside, T{1} / (gap > epsilon ? gap : epsilon)) : face;
            contact.distance = isOutside ? gap : -toFace;
        }
    }
    return contact;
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
