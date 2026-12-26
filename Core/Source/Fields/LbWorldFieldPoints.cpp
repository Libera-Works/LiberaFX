// Collect Libera Particles, Points shape: the nearest collected point and the count around a position.
#include "LbWorldFieldInternal.h"

#include <algorithm>
#include <cmath>

namespace liberafx::world_field::detail
{
void samplePoints(const Binding &binding, const double p[3], Sample &result, double worldDirection[3], double worldNearest[3],
                  std::uint32_t needs, double centre) noexcept
{
    auto best = binding.radius * binding.radius;
    auto found = false;
    auto nearestIndex = std::uint32_t{};
    std::int64_t from[3]{}, to[3]{};
    auto overlaps = true;
    for (auto axis = 0; axis < 3; ++axis)
    {
        const auto lowCell = std::floor((p[axis] - binding.radius - binding.origin[axis]) / binding.cell);
        const auto highCell = std::floor((p[axis] + binding.radius - binding.origin[axis]) / binding.cell);
        if (!std::isfinite(lowCell) || !std::isfinite(highCell) || highCell < 0 ||
            lowCell > static_cast<double>(binding.dims[axis] - 1))
        {
            overlaps = false;
            break;
        }
        from[axis] = std::max<std::int64_t>(0, static_cast<std::int64_t>(lowCell));
        to[axis] = std::min<std::int64_t>(binding.dims[axis] - 1, static_cast<std::int64_t>(highCell));
    }
    if (!overlaps) to[0] = from[0] - 1;
    // #292: without the count only the nearest point matters, so a cell whose box lies farther than a point already
    // known holds nothing that could win or tie. The position's own cell gives that point, as a bound only: the search
    // keeps its order, so ties fall the same way. A bound costs about as much as a few points, so small cells are read.
    // The slack covers the rounding of the cell bounds (near 1e-15 of them).
    constexpr std::uint32_t kWorthSkipping = 8;
    auto nearestBound = best, slack = 0.0;
    auto skips = false;
    if (overlaps && (needs & NeedCount) == 0)
    {
        std::int64_t home[3];
        for (auto axis = 0; axis < 3; ++axis)
            home[axis] = std::clamp(static_cast<std::int64_t>(std::floor((p[axis] - binding.origin[axis]) / binding.cell)), from[axis], to[axis]);
        const auto c = static_cast<std::size_t>((home[2] * binding.dims[1] + home[1]) * binding.dims[0] + home[0]);
        skips = binding.cellStart[c + 1] - binding.cellStart[c] >= kWorthSkipping;
        if (skips)
        {
            slack = 1e-9 * (std::max({std::abs(p[0]), std::abs(p[1]), std::abs(p[2])}) +
                            std::max({std::abs(binding.origin[0]), std::abs(binding.origin[1]), std::abs(binding.origin[2])}) +
                            static_cast<double>(std::max({binding.dims[0], binding.dims[1], binding.dims[2]})) * binding.cell);
            for (auto i = binding.cellStart[c]; i < binding.cellStart[c + 1]; ++i)
            {
                const auto *q = &binding.points[static_cast<std::size_t>(binding.cellItems[i]) * 3];
                const double d[3] = {q[0] - p[0], q[1] - p[1], q[2] - p[2]};
                nearestBound = std::min(nearestBound, d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            }
        }
    }
    const auto farther = [&](std::int64_t x, std::int64_t y, std::int64_t z) {
        const std::int64_t at[3] = {x, y, z};
        auto squared = 0.0;
        for (auto axis = 0; axis < 3; ++axis)
        {
            const auto low = binding.origin[axis] + static_cast<double>(at[axis]) * binding.cell;
            const auto gap = std::max(0.0, std::max(low - p[axis], p[axis] - (low + binding.cell)) - slack);
            squared += gap * gap;
        }
        return squared > nearestBound;
    };
    for (auto z = from[2]; z <= to[2]; ++z)
        for (auto y = from[1]; y <= to[1]; ++y)
            for (auto x = from[0]; x <= to[0]; ++x)
            {
                const auto c = static_cast<std::size_t>((z * binding.dims[1] + y) * binding.dims[0] + x);
                if (skips && binding.cellStart[c + 1] - binding.cellStart[c] >= kWorthSkipping && farther(x, y, z)) continue;
                for (auto i = binding.cellStart[c]; i < binding.cellStart[c + 1]; ++i)
                {
                    const auto *q = &binding.points[static_cast<std::size_t>(binding.cellItems[i]) * 3];
                    const double d[3] = {q[0] - p[0], q[1] - p[1], q[2] - p[2]};
                    const auto squared = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
                    if (squared > binding.radius * binding.radius) continue;
                    result.count += 1;
                    if (squared <= best)
                    {
                        best = squared;
                        found = true;
                        nearestIndex = binding.cellItems[i];
                        worldNearest[0] = q[0];
                        worldNearest[1] = q[1];
                        worldNearest[2] = q[2];
                    }
                }
            }
    if (found)
    {
        const auto distance = std::sqrt(best);
        result.inside = 1;
        result.distance = distance;
        result.influence = std::clamp(1.0 - distance / binding.radius, 0.0, 1.0);
        if (nearestIndex < binding.colors.size()) unpackColor(binding.colors[nearestIndex], result.color);
        if (nearestIndex < binding.captureRank.size() && binding.captureRank[nearestIndex] != kLbNotCaptured)
        {
            result.captured = 1;
            result.captureOrder = binding.captureRank[nearestIndex];
            result.sinceCaptured = binding.time - binding.capturedAt[nearestIndex];
        }
        if (distance > centre)
            for (auto axis = 0; axis < 3; ++axis) worldDirection[axis] = (worldNearest[axis] - p[axis]) / distance;
    }
}
} // namespace liberafx::world_field::detail
