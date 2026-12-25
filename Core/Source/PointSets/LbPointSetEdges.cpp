#include "liberafx/engine/PointSets/LbPointSet.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <new>
#include <vector>

// #479 the edges of a Point Set's surface (docs/design/point-sets-attributes.md, Surface Edges).
namespace liberafx::point_set {
// The first of the points at one place stands for all of them: a mesh has a point for each side of a UV seam or a hard edge, and the
// points of a sphere's pole differ in their last digits. The rest pose decides, so a pose never changes who is joined.
static auto firstAtPlace(const std::vector<float>& position, std::uint32_t points) -> std::vector<std::uint32_t>
{
    auto first = std::vector<std::uint32_t>(points);
    auto large = 0.0f;
    for (auto lane = std::size_t{}; lane < std::size_t{points} * 3; ++lane) large = std::max(large, std::abs(position[lane]));
    const auto near = std::max(double{large} * 1.e-6, 1.e-30); // this close is one place
    const auto cell = near * 16;
    auto known = std::map<std::array<std::int64_t, 3>, std::vector<std::uint32_t>>{};
    for (auto point = 0u; point < points; ++point)
    {
        const auto* at = &position[std::size_t{point} * 3];
        auto low = std::array<std::int64_t, 3>{}, high = low, own = low;
        for (auto lane = 0u; lane < 3; ++lane)
        {
            low[lane] = static_cast<std::int64_t>(std::floor((at[lane] - near) / cell));
            high[lane] = static_cast<std::int64_t>(std::floor((at[lane] + near) / cell));
            own[lane] = static_cast<std::int64_t>(std::floor(at[lane] / cell));
        }
        first[point] = point;
        for (auto x = low[0]; x <= high[0]; ++x)
            for (auto y = low[1]; y <= high[1]; ++y)
                for (auto z = low[2]; z <= high[2]; ++z)
                {
                    const auto found = known.find({x, y, z});
                    if (found == known.end()) continue;
                    for (const auto other : found->second)
                    {
                        const auto* to = &position[std::size_t{other} * 3];
                        const auto same = std::abs(double{at[0]} - to[0]) <= near && std::abs(double{at[1]} - to[1]) <= near && std::abs(double{at[2]} - to[2]) <= near;
                        if (same) first[point] = std::min(first[point], other);
                    }
                }
        if (first[point] == point) known[own].push_back(point);
    }
    return first;
}

Result PointSet::surfaceEdges(SurfaceEdges& output) const noexcept
{
    try
    {
        output = {};
        output.points = geometry_->points;
        if (geometry_->columns.empty() || geometry_->columns[0].values.size() / 3 < geometry_->points) return Result::Ok;
        const auto& position = geometry_->columns[0].values;
        const auto points = geometry_->points;
        const auto first = firstAtPlace(position, points);
        auto edges = std::vector<std::array<std::uint32_t, 2>>{};
        edges.reserve(geometry_->triangles.size() * 3);
        for (const auto& triangle : geometry_->triangles)
            for (auto side = 0u; side < 3; ++side)
            {
                const auto a = first[triangle[side]], b = first[triangle[(side + 1) % 3]];
                if (a != b) edges.push_back({std::min(a, b), std::max(a, b)});
            }
        std::sort(edges.begin(), edges.end());
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
        output.edges = std::move(edges);
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

Result packSurface(const SurfaceEdges& surface, std::vector<float>& rows) noexcept
{
    rows.clear();
    if (surface.points > kLbSurfaceMaxPoints || surface.edges.size() > std::size_t{kLbSurfaceMaxPoints} * 3) return Result::InsufficientWork;
    try
    {
        // The edges rise, so the lists of the points lie behind one another in the order of the points.
        const auto starts = std::size_t{surface.points} + 1;
        rows.reserve((starts + surface.edges.size() + 3) / 4 * 4);
        auto edge = std::size_t{};
        for (auto point = std::uint32_t{}; point < starts; ++point)
        {
            while (edge < surface.edges.size() && surface.edges[edge][0] < point) ++edge;
            rows.push_back(static_cast<float>(edge));
        }
        for (const auto& pair : surface.edges) rows.push_back(static_cast<float>(pair[1]));
        while (rows.size() % 4 != 0) rows.push_back(0.0f);
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}
}
