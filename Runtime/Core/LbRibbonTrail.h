#pragma once

// #149 Max Length (docs/design/ribbon-trails.md): the one length cut of every CPU trail (Ribbon Point History and the
// particle topology Trail rule). GpuTopology.lsl TrailMain is its GPU twin; keep both in step.
#include "liberafx/LbRibbonDraw.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace liberafx::ribbon_trail {

inline auto pointDistance(const LiberaRibbonPoint& a, const LiberaRibbonPoint& b) -> double
{
    const auto x = static_cast<double>(a.x) - b.x, y = static_cast<double>(a.y) - b.y, z = static_cast<double>(a.z) - b.z;
    return std::sqrt(x * x + y * y + z * z);
}

inline auto mix(float a, float b, double t) -> float
{
    return static_cast<float>(a + (static_cast<double>(b) - a) * t);
}

// Cuts a trail of points[0, count) (oldest first) followed by an optional head (the uncommitted newest point) to
// maxLength (> 0; 0 or less: no cut). Whole segments past the length drop from the tail; the oldest kept point then
// moves along its segment toward the next point so the trail is exactly maxLength long (position, width and color
// interpolated; it keeps its time, so Max Age still drops it when its original moment is too old, on the CPU and the
// GPU alike). The last committed point is never dropped. Returns how many leading points to remove; every length cut
// off is added to emitted; moved (optional) gets how far along its segment (0 to 1) that point moved.
inline auto cutToLength(LiberaRibbonTimedPoint* points, std::uint32_t count, const LiberaRibbonTimedPoint* head,
    double maxLength, double& emitted, double* moved = nullptr) -> std::uint32_t
{
    if (moved) *moved = 0;
    if (!(maxLength > 0) || count == 0) return 0;
    const auto chain = count + (head ? 1u : 0u);
    const auto at = [&](std::uint32_t index) -> const LiberaRibbonTimedPoint& { return index < count ? points[index] : *head; };
    auto total = 0.0;
    for (auto index = 1u; index < chain; ++index) total += pointDistance(at(index - 1).point, at(index).point);
    auto excess = total - maxLength;
    if (!(excess > 0)) return 0;
    auto first = 0u;
    while (first + 1 < chain)
    {
        const auto& next = at(first + 1);
        const auto segment = pointDistance(points[first].point, next.point);
        if (segment <= excess && first + 1 < count)
        {
            excess -= segment;
            emitted += segment;
            ++first;
            continue;
        }
        const auto t = segment > 0 ? std::min(1.0, excess / segment) : 0.0;
        auto& p = points[first];
        const auto& q = next.point;
        p.point = {mix(p.point.x, q.x, t), mix(p.point.y, q.y, t), mix(p.point.z, q.z, t), mix(p.point.width, q.width, t),
            mix(p.point.r, q.r, t), mix(p.point.g, q.g, t), mix(p.point.b, q.b, t), mix(p.point.a, q.a, t)};
        emitted += t * segment;
        if (moved) *moved = t;
        break;
    }
    return first;
}

}
