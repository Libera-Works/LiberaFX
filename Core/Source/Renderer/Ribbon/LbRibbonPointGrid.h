#pragma once
#include "liberafx/LiberaFX.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// The points in cells as large as the radius, so that a search looks at 27 cells and not at every point. The cells are found by a hash;
// #388: three lists that keep their memory, and no list of its own for a cell.
namespace liberafx::ribbon_topology {
class PointGrid final {
public:
    using Cell = std::array<std::int64_t, 3>;
    struct Entry final {
        Cell cell{};
        std::uint32_t point = 0;
    };
    std::vector<Entry> entries;            // the points of bucket b are entries[starts[b] .. starts[b + 1])
    std::vector<std::uint32_t> starts, buckets; // buckets: that of every point, while the grid is built

    void build(const std::vector<LiberaCpuParticleSnapshot>& points, double radius)
    {
        radius_ = radius;
        auto size = std::size_t{16};
        while (size < points.size()) size *= 2;
        mask_ = size - 1;
        starts.assign(size + 1, 0);
        buckets.resize(points.size());
        entries.resize(points.size());
        for (auto index = std::size_t{}; index < points.size(); ++index)
        {
            buckets[index] = bucketOf(cellOf(points[index]));
            ++starts[buckets[index]];
        }
        for (auto bucket = std::size_t{1}; bucket < starts.size(); ++bucket) starts[bucket] += starts[bucket - 1];
        for (auto index = points.size(); index-- > 0;)
            entries[--starts[buckets[index]]] = {cellOf(points[index]), static_cast<std::uint32_t>(index)};
    }
    // Every point in the cell of `point` and the 26 around it, itself too.
    template <class Visit>
    void visitNear(const LiberaCpuParticleSnapshot& point, Visit&& visit) const
    {
        const auto home = cellOf(point);
        for (auto x = -1; x <= 1; ++x)
            for (auto y = -1; y <= 1; ++y)
                for (auto z = -1; z <= 1; ++z)
                {
                    const auto cell = Cell{home[0] + x, home[1] + y, home[2] + z};
                    const auto bucket = bucketOf(cell);
                    for (auto at = starts[bucket]; at < starts[bucket + 1]; ++at)
                        if (entries[at].cell == cell) visit(entries[at].point);
                }
    }

private:
    auto cellOf(const LiberaCpuParticleSnapshot& point) const noexcept -> Cell
    {
        const auto cell = [this](double value) { return static_cast<std::int64_t>(std::floor(value / radius_)); };
        return {cell(point.position[0]), cell(point.position[1]), cell(point.position[2])};
    }
    auto bucketOf(const Cell& cell) const noexcept -> std::uint32_t
    {
        const auto mixed = static_cast<std::uint64_t>(cell[0]) * 73856093u ^ static_cast<std::uint64_t>(cell[1]) * 19349663u ^
            static_cast<std::uint64_t>(cell[2]) * 83492791u;
        return static_cast<std::uint32_t>((mixed ^ mixed >> 17) & mask_);
    }
    double radius_ = 1;
    std::size_t mask_ = 0;
};
}
