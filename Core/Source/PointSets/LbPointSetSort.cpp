#include "liberafx/engine/PointSets/LbPointSet.h"
#include "../Math/LbDeterministicMath.h"
#include <algorithm>
#include <cmath>
#include <new>
#include <numeric>

// #183 Sort Points (docs/design/point-sets-attributes.md, Sort Points): the order a topology joins a Point Set's
// points in, and the strips it splits them into.
namespace liberafx::point_set {
namespace point_set_sort_detail {
constexpr double kLbTwoPi = 6.283185307179586476925286766559;

// The value a point sorts by (SortOrder::key).
auto sortValue(const PointSet& set, const SortOrder& order, std::uint32_t point, double& value) noexcept -> Result
{
    const auto location = Location{0, Domain::Point, point, 0, 0};
    if (order.key == 4) {
        double lanes[4]{};
        if (const auto status = set.read(location, order.attribute, lanes); status != Result::Ok) return status;
        value = lanes[order.lane];
        return std::isfinite(value) ? Result::Ok : Result::NonFinite;
    }
    double position[4]{};
    if (const auto status = set.read(location, static_cast<std::uint32_t>(Attribute::Position), position); status != Result::Ok)
        return status;
    double offset[3];
    for (auto lane = 0u; lane < 3; ++lane) offset[lane] = position[lane] - order.center[lane];
    if (order.key == 1) value = position[order.axis];
    else if (order.key == 3) value = liberafx::math::deterministic::hypot(offset[0], offset[1], offset[2]);
    else {
        // Counter-clockwise about the axis (right hand): from the next axis towards the one after it.
        const auto first = (order.axis + 1u) % 3u, second = (order.axis + 2u) % 3u;
        value = liberafx::math::deterministic::atan2(offset[second], offset[first]);
        if (value < 0) value += kLbTwoPi;
        if (value >= kLbTwoPi) value = 0;
    }
    return std::isfinite(value) ? Result::Ok : Result::NonFinite;
}

auto validOrder(const PointSet& set, const SortOrder& order) noexcept -> bool
{
    const auto lanes = [&set](std::uint32_t attribute, std::uint32_t lane) {
        return isUserColumn(attribute) ? lane < 4 : attribute < static_cast<std::uint32_t>(Attribute::BuiltInCount) &&
            lane < set.width(attribute);
    };
    if (order.key > 4 || order.axis > 2 || order.strips > 2) return false;
    if ((order.key == 2 || order.key == 3) && !(std::isfinite(order.center[0]) && std::isfinite(order.center[1]) &&
        std::isfinite(order.center[2]))) return false;
    if (order.key == 4 && !lanes(order.attribute, order.lane)) return false;
    if (order.strips == 1 && (order.parts < 1 || order.parts > kLbMaxSortParts)) return false;
    if (order.strips == 2 && (!lanes(order.stripAttribute, order.stripLane) || !std::isfinite(order.stripStep) ||
        !(order.stripStep > 0))) return false;
    return true;
}
} // namespace point_set_sort_detail
using namespace point_set_sort_detail;

auto PointSet::sort(const SortOrder& order) noexcept -> Result
{
    if (curve() || !validOrder(*this, order)) return Result::InvalidArgument;
    const auto count = geometry_->points;
    try {
        // Each point's strip key (by value: the rounded value) and sort key, then a stable sort by both.
        auto keys = std::vector<double>(count), groups = std::vector<double>(count);
        for (auto point = 0u; point < count; ++point) {
            if (order.key != 0)
                if (const auto status = sortValue(*this, order, point, keys[point]); status != Result::Ok) return status;
            if (order.descending) keys[point] = -keys[point];
            if (order.strips == 2) {
                double lanes[4]{};
                const auto location = Location{0, Domain::Point, point, 0, 0};
                if (const auto status = read(location, order.stripAttribute, lanes); status != Result::Ok) return status;
                groups[point] = std::round(lanes[order.stripLane] / order.stripStep);
                if (!std::isfinite(groups[point])) return Result::NonFinite;
            }
        }
        auto sorted = std::vector<std::uint32_t>(count);
        std::iota(sorted.begin(), sorted.end(), 0u);
        std::stable_sort(sorted.begin(), sorted.end(), [&](std::uint32_t a, std::uint32_t b) {
            return groups[a] != groups[b] ? groups[a] < groups[b] : keys[a] < keys[b];
        });
        auto strips = std::vector<std::uint32_t>(count);
        auto strip = 0u;
        for (auto index = 0u; index < count; ++index) {
            if (order.strips == 1)
                strip = static_cast<std::uint32_t>(std::uint64_t{index} * order.parts / std::max(count, 1u));
            else if (order.strips == 2 && index > 0 && groups[sorted[index]] != groups[sorted[index - 1]]) ++strip;
            strips[index] = strip;
        }
        auto table = std::shared_ptr<Strips>{}; // one strip needs none
        if (order.strips != 0 && count != 0) {
            table = std::make_shared<Strips>();
            table->closed.resize(order.strips == 1 ? order.parts : strip + 1);
            for (auto next = std::size_t{}, index = std::size_t{}; next <= table->closed.size(); ++next) {
                while (index < count && strips[index] < next) ++index;
                table->first.push_back(static_cast<std::uint32_t>(index));
            }
        }
        // The new place of every old point, for the primitives' corners.
        auto place = std::vector<std::uint32_t>(count);
        for (auto index = 0u; index < count; ++index) place[sorted[index]] = index;
        const auto permute = [&](const std::vector<float>& values, std::size_t width) {
            auto out = std::vector<float>(values.size());
            for (auto index = 0u; index < count; ++index)
                std::copy_n(values.begin() + static_cast<std::ptrdiff_t>(sorted[index] * width), width,
                    out.begin() + static_cast<std::ptrdiff_t>(index * width));
            return out;
        };
        auto candidate = std::make_shared<Geometry>(*geometry_);
        for (auto& column : candidate->columns) column.values = permute(column.values, column.width);
        for (auto& triangle : candidate->triangles)
            for (auto& corner : triangle) corner = place[corner];
        if (!candidate->bones.empty()) {
            auto bones = std::vector<std::uint16_t>(candidate->bones.size());
            for (auto index = 0u; index < count; ++index)
                std::copy_n(candidate->bones.begin() + sorted[index] * 4, 4, bones.begin() + index * 4);
            candidate->bones = std::move(bones);
            candidate->weights = permute(candidate->weights, 4);
        }
        if (candidate->morphCount != 0) {
            auto morphs = std::vector<float>(candidate->morphs.size());
            for (auto morph = std::size_t{}; morph < candidate->morphCount; ++morph)
                for (auto index = 0u; index < count; ++index)
                    std::copy_n(candidate->morphs.begin() + static_cast<std::ptrdiff_t>((morph * count + sorted[index]) * 6), 6,
                        morphs.begin() + static_cast<std::ptrdiff_t>((morph * count + index) * 6));
            candidate->morphs = std::move(morphs);
        }
        auto colors = colors_ ? std::make_shared<const std::vector<float>>(permute(*colors_, 4)) : nullptr;
        auto normals = normals_ ? std::make_shared<const std::vector<float>>(permute(*normals_, 3)) : nullptr;
        auto user = std::shared_ptr<const std::vector<std::vector<float>>>{};
        if (user_) {
            auto columns = *user_;
            for (auto& column : columns)
                if (!column.empty()) column = permute(column, 4);
            user = std::make_shared<const std::vector<std::vector<float>>>(std::move(columns));
        }
        // #193 Shared Points: the points that exist join in the new order; each keeps who it is.
        auto chains = std::shared_ptr<const Chains>{};
        if (chains_) {
            auto next = Chains{};
            std::copy_n(chains_->origin, 3, next.origin);
            next.leaveOutGone = chains_->leaveOutGone;
            next.keys.resize(count);
            auto exists = std::vector<std::uint8_t>(count);
            for (const auto point : chains_->points) exists[point] = 1;
            for (auto index = 0u; index < count; ++index) {
                next.keys[index] = chains_->keys[sorted[index]];
                if (!exists[sorted[index]]) continue;
                next.points.push_back(index);
                next.strips.push_back(strips[index]);
            }
            chains = std::make_shared<const Chains>(std::move(next));
        }
        geometry_ = std::move(candidate);
        chains_ = std::move(chains);
        colors_ = std::move(colors);
        normals_ = std::move(normals);
        user_ = std::move(user);
        strips_ = std::move(table);
        weights_.reset();
        merged_.reset();
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

}
