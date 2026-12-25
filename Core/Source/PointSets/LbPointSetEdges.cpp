#include "liberafx/engine/PointSets/LbPointSet.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <new>
#include <vector>

// #479 the points of a Point Set that are at one place, and the edges of its surface (docs/design/point-sets-attributes.md).
namespace liberafx::point_set {
// The first of the points at one place stands for all of them: a mesh has a point for each side of a UV seam or a hard edge, and the
// points of a sphere's pole differ in their last digits. The rest pose decides, so a pose never changes who is joined.
// distance: how far a point may be from the one that stands for it. exists: null, or 0 for a point that takes no part.
static auto firstAtPlace(const std::vector<float>& position, std::uint32_t points, double distance, const std::uint8_t* exists)
    -> std::vector<std::uint32_t>
{
    auto first = std::vector<std::uint32_t>(points);
    auto large = 0.0f;
    for (auto lane = std::size_t{}; lane < std::size_t{points} * 3; ++lane) large = std::max(large, std::abs(position[lane]));
    const auto place = std::max(double{large} * 1.e-6, 1.e-30); // this close is one place
    const auto near = std::max(place, distance);
    // The points that stay are farther apart than `near`, so a small cell never holds many.
    const auto cell = near > place ? near * 2 : near * 16;
    auto known = std::map<std::array<std::int64_t, 3>, std::vector<std::uint32_t>>{};
    for (auto point = 0u; point < points; ++point)
    {
        first[point] = point;
        if (exists && !exists[point]) continue;
        const auto* at = &position[std::size_t{point} * 3];
        auto low = std::array<std::int64_t, 3>{}, high = low, own = low;
        for (auto lane = 0u; lane < 3; ++lane)
        {
            low[lane] = static_cast<std::int64_t>(std::floor((at[lane] - near) / cell));
            high[lane] = static_cast<std::int64_t>(std::floor((at[lane] + near) / cell));
            own[lane] = static_cast<std::int64_t>(std::floor(at[lane] / cell));
        }
        for (auto x = low[0]; x <= high[0]; ++x)
            for (auto y = low[1]; y <= high[1]; ++y)
                for (auto z = low[2]; z <= high[2]; ++z)
                {
                    const auto found = known.find({x, y, z});
                    if (found == known.end()) continue;
                    for (const auto other : found->second)
                    {
                        const auto* to = &position[std::size_t{other} * 3];
                        const double away[3] = {std::abs(double{at[0]} - to[0]), std::abs(double{at[1]} - to[1]), std::abs(double{at[2]} - to[2])};
                        const auto same = (away[0] <= place && away[1] <= place && away[2] <= place) ||
                            away[0] * away[0] + away[1] * away[1] + away[2] * away[2] <= distance * distance;
                        if (same) first[point] = std::min(first[point], other);
                    }
                }
        if (first[point] == point) known[own].push_back(point);
    }
    return first;
}

Result PointSet::merge(double distance) noexcept
{
    if (curve() || !std::isfinite(distance) || distance < 0) return Result::InvalidArgument;
    const auto points = geometry_->points;
    if (points == 0) return Result::Ok;
    try
    {
        auto exists = std::vector<std::uint8_t>(points, chains_ ? 0 : 1);
        if (chains_)
            for (const auto point : chains_->points) exists[point] = 1;
        auto first = firstAtPlace(geometry_->columns[0].values, points, distance, exists.data());
        // The points that are left are a chain of their own in each strip, so every line over the set leaves the others out.
        auto left = Chains{};
        left.leaveOutGone = true;
        if (chains_)
        {
            std::copy_n(chains_->origin, 3, left.origin);
            left.keys = chains_->keys;
        }
        else
            for (auto point = 0u; point < points; ++point) left.keys.push_back(std::uint64_t{point} + 1);
        for (auto index = std::size_t{}; index < (chains_ ? chains_->points.size() : std::size_t{points}); ++index)
        {
            const auto point = chains_ ? chains_->points[index] : static_cast<std::uint32_t>(index);
            if (first[point] != point) continue;
            left.points.push_back(point);
            left.strips.push_back(chains_ ? chains_->strips[index] : strip(point));
        }
        auto merged = std::make_shared<const std::vector<std::uint32_t>>(std::move(first));
        auto chains = std::make_shared<const Chains>(std::move(left));
        merged_.swap(merged);
        if (const auto status = weighMerged(); status != Result::Ok)
        {
            merged_.swap(merged);
            return status;
        }
        chains_ = std::move(chains);
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

bool PointSet::shareMerged(const PointSet& other) noexcept
{
    if (other.geometry_ != geometry_ || !other.merged_) return false;
    merged_ = other.merged_;
    chains_ = other.chains_;
    weights_ = other.weights_;
    return true;
}

Result PointSet::surfaceEdges(SurfaceEdges& output) const noexcept
{
    try
    {
        output = {};
        output.points = geometry_->points;
        if (geometry_->columns.empty() || geometry_->columns[0].values.size() / 3 < geometry_->points) return Result::Ok;
        const auto points = geometry_->points;
        auto first = merged_ ? *merged_ : firstAtPlace(geometry_->columns[0].values, points, 0, nullptr);
        if (merged_)
        {
            // The number of a point among those that are left.
            auto place = std::vector<std::uint32_t>(points);
            output.points = 0;
            for (auto point = 0u; point < points; ++point)
                if (first[point] == point) place[point] = output.points++;
            for (auto& point : first) point = place[point];
        }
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
