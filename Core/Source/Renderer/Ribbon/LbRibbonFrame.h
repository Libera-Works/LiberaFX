#pragma once

#include "liberafx/LiberaFX.h"
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace liberafx::ribbon {

struct Vec3 { double x, y, z; };
inline auto subtract(Vec3 a, Vec3 b) -> Vec3 { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline auto cross(Vec3 a, Vec3 b) -> Vec3
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline auto length(Vec3 a) -> double { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
inline auto position(const LiberaRibbonPoint& p) -> Vec3 { return {p.x, p.y, p.z}; }
inline auto normalized(Vec3 value) -> Vec3
{
    auto magnitude = length(value);
    if (magnitude <= 1e-12)
    {
        return {};
    }
    return {value.x / magnitude, value.y / magnitude, value.z / magnitude};
}

// What a Render Graph gives each point of a strip, 3 floats per point, either may be null: the surface's normal (#127) and the
// width direction (#494).
struct StripAxes final {
    const float* normals = nullptr;
    const float* widthDirections = nullptr;
    auto from(std::size_t point) const -> StripAxes
    {
        return {normals ? normals + point * 3 : nullptr, widthDirections ? widthDirections + point * 3 : nullptr};
    }
};
inline auto axisAt(const float* axes, uint32_t point) -> Vec3
{
    return axes ? Vec3{axes[point * 3], axes[point * 3 + 1], axes[point * 3 + 2]} : Vec3{};
}

// given: the side is the point's own width direction, as its author wrote it.
struct Frame { Vec3 tangent, side, reference; bool given; };
inline auto frameDot(Vec3 a, Vec3 b) -> double { return a.x * b.x + a.y * b.y + a.z * b.z; }

// The strip direction at current (unit, or zero for a strip of one distinct point). previous/current/next are
// distinct neighbors; at an endpoint the missing neighbor is represented by current. A 180-degree reversal uses the
// outgoing direction, matching Ribbon's existing behavior. libera_ribbon_tangents (#128) exposes the same value.
inline auto tangentAt(const LiberaRibbonPoint* points, uint32_t previous, uint32_t current, uint32_t next) -> Vec3
{
    auto p = position(points[current]);
    auto direction = next != current ? subtract(position(points[next]), p)
                                     : subtract(p, position(points[previous]));
    if (previous != current && next != current)
    {
        auto smooth = subtract(position(points[next]), position(points[previous]));
        if (length(smooth) > 1e-12)
        {
            direction = smooth;
        }
    }
    return normalized(direction);
}

// #412: how far a corner may go from the point here, at most reach, before it crosses the line across the strip at its
// neighbour (LiberaTopologyStripAway and LiberaTopologyStripHeld in GpuTopologyStrip.lsl, the GPU twin). beyond is the point on
// the neighbour's other side; outward the unit direction to the corner, facing as LiberaTopologyStripFacing.
inline auto heldReach(double reach, Vec3 outward, Vec3 facing, Vec3 beyond, Vec3 neighbour, Vec3 here) -> double
{
    const auto link = subtract(here, neighbour), before = subtract(neighbour, beyond);
    const auto a = normalized(before), b = normalized(link);
    const auto folded = length(Vec3{a.x + b.x, a.y + b.y, a.z + b.z}) <= 1e-5;
    const auto away = folded ? link : Vec3{0.5 * (before.x + link.x), 0.5 * (before.y + link.y), 0.5 * (before.z + link.z)};
    const auto turn = -frameDot(outward, away);
    const auto room = frameDot(link, away) - frameDot(link, facing) * frameDot(away, facing);
    if (turn <= 1e-6 * length(away) || room >= reach * turn) return reach;
    return (room > 0 ? room : 0.0) / turn;
}

// What the side at current is taken across: the point's normal when it has one, else the options' facing.
inline auto referenceAt(const LiberaRibbonPoint* points, uint32_t current, const LiberaRibbonOptions& options,
    const float* normals) -> Vec3
{
    if (const auto normal = axisAt(normals, current); length(normal) > 1e-12) return normal;
    return options.facing == 0 ? Vec3{options.upX, options.upY, options.upZ}
        : options.facing == 2 ? Vec3{options.cameraX, options.cameraY, options.cameraZ}
        : subtract(Vec3{options.cameraX, options.cameraY, options.cameraZ}, position(points[current]));
}

// #301: whether the reference gives the strip no side: zero, or parallel to the unit tangent up to the points' float
// rounding (GpuTopologyStrip.lsl LiberaTopologyStripParallel, the same limit).
inline auto parallel(Vec3 tangent, Vec3 reference) -> bool
{
    return !(length(cross(tangent, reference)) > 1e-5 * length(reference));
}

// #301: the side to start a strip with when its first point has none of its own (pass it as the first point's
// previousSide): that of the strip's first turn, so the straight run before the turn lies as the strip does after it
// (GpuRibbonSpare.lsl, the GPU twin). Zero when the first point has a side or the strip never turns. tangent(k) is the
// direction at the strip's k-th distinct point.
template <class TangentOf>
inline auto leadingSide(uint32_t count, Vec3 reference, const TangentOf& tangentOf) -> Vec3
{
    const auto first = tangentOf(0u);
    if (length(first) <= 1e-12 || !parallel(first, reference)) return {};
    for (auto k = 1u; k < count; ++k)
    {
        const auto next = tangentOf(k);
        const auto along = frameDot(next, first);
        const auto turn = subtract(next, Vec3{first.x * along, first.y * along, first.z * along});
        if (length(turn) <= 1e-5) continue;
        const auto side = normalized(cross(turn, first));
        return frameDot(reference, first) < 0 ? Vec3{-side.x, -side.y, -side.z} : side;
    }
    return {};
}

// axes.normals (#127): a nonzero normal is the ribbon surface's normal at that point and replaces the facing reference
// (side = tangent x normal). axes.widthDirections (#494): a nonzero one is the side itself, slanted to the tangent or not, and
// wins over the normal; it keeps the sign its author gave it. previousSide (#128, may be null or zero): the side of the
// previous point of the strip. With it the side keeps its sign along the strip (a side that would turn more than 90
// degrees from the previous one is reversed: the same surface, no bow-tie), and a point without a side of its own (the
// reference parallel to the tangent, or zero) takes the previous side, made perpendicular to its tangent.
inline auto frame(const LiberaRibbonPoint* points, uint32_t previous, uint32_t current,
    uint32_t next, const LiberaRibbonOptions& options, const StripAxes& axes = {},
    const Vec3* previousSide = nullptr) -> Frame
{
    auto tangent = tangentAt(points, previous, current, next);
    const auto reference = referenceAt(points, current, options, axes.normals);
    if (const auto given = normalized(axisAt(axes.widthDirections, current)); length(given) > 0) return {tangent, given, reference, true};
    const auto hasPrevious = previousSide && length(*previousSide) > 1e-12;
    auto side = hasPrevious && parallel(tangent, reference) ? Vec3{} : normalized(cross(tangent, reference));
    if (length(side) <= 1e-12 && hasPrevious)
    {
        const auto along = frameDot(*previousSide, tangent);
        side = normalized(subtract(*previousSide, Vec3{tangent.x * along, tangent.y * along, tangent.z * along}));
    }
    if (length(side) <= 1e-12)
    {
        auto axis = std::abs(tangent.x) <= std::abs(tangent.y) &&
            std::abs(tangent.x) <= std::abs(tangent.z) ? Vec3{1, 0, 0}
            : std::abs(tangent.y) <= std::abs(tangent.z) ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
        side = normalized(cross(tangent, axis));
    }
    if (hasPrevious && frameDot(side, *previousSide) < 0)
    {
        side = {-side.x, -side.y, -side.z};
    }
    return {tangent, side, reference, false};
}

}
