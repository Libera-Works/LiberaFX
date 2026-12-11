#pragma once

#include "liberafx/LbRibbonDraw.h"
#include <cmath>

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

struct Frame { Vec3 tangent, side; };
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

// normals (#127, 3 floats per point, may be null): a nonzero normal is the ribbon surface's normal at that point and
// replaces the facing reference (side = tangent x normal). previousSide (#128, may be null or zero): the side of the
// previous point of the strip. With it the side keeps its sign along the strip (a side that would turn more than 90
// degrees from the previous one is reversed: the same surface, no bow-tie), and a point without a side of its own (the
// reference parallel to the tangent, or zero) takes the previous side, made perpendicular to its tangent.
inline auto frame(const LiberaRibbonPoint* points, uint32_t previous, uint32_t current,
    uint32_t next, const LiberaRibbonOptions& options, const float* normals = nullptr,
    const Vec3* previousSide = nullptr) -> Frame
{
    auto p = position(points[current]);
    auto tangent = tangentAt(points, previous, current, next);
    auto reference = options.facing == 0 ? Vec3{options.upX, options.upY, options.upZ}
        : options.facing == 2 ? Vec3{options.cameraX, options.cameraY, options.cameraZ}
        : subtract(Vec3{options.cameraX, options.cameraY, options.cameraZ}, p);
    if (normals)
    {
        const auto normal = Vec3{normals[current * 3], normals[current * 3 + 1], normals[current * 3 + 2]};
        if (length(normal) > 1e-12) reference = normal;
    }
    auto side = normalized(cross(tangent, reference));
    const auto hasPrevious = previousSide && length(*previousSide) > 1e-12;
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
    return {tangent, side};
}

}
