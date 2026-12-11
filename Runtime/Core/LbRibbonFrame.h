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

// previous/current/next are distinct neighbors; at an endpoint the missing
// neighbor is represented by current. A 180-degree reversal uses the
// outgoing direction, matching Ribbon's existing behavior. normals (#127, 3 floats per point, may be null): a nonzero
// normal is the ribbon surface's normal at that point and replaces the facing reference (side = tangent x normal).
inline auto frame(const LiberaRibbonPoint* points, uint32_t previous, uint32_t current,
    uint32_t next, const LiberaRibbonOptions& options, const float* normals = nullptr) -> Frame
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
    auto tangent = normalized(direction);
    auto reference = options.facing == 0 ? Vec3{options.upX, options.upY, options.upZ}
        : options.facing == 2 ? Vec3{options.cameraX, options.cameraY, options.cameraZ}
        : subtract(Vec3{options.cameraX, options.cameraY, options.cameraZ}, p);
    if (normals)
    {
        const auto normal = Vec3{normals[current * 3], normals[current * 3 + 1], normals[current * 3 + 2]};
        if (length(normal) > 1e-12) reference = normal;
    }
    auto side = normalized(cross(tangent, reference));
    if (length(side) <= 1e-12)
    {
        auto axis = std::abs(tangent.x) <= std::abs(tangent.y) &&
            std::abs(tangent.x) <= std::abs(tangent.z) ? Vec3{1, 0, 0}
            : std::abs(tangent.y) <= std::abs(tangent.z) ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
        side = normalized(cross(tangent, axis));
    }
    return {tangent, side};
}

}
