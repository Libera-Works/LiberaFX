#include "liberafx/engine/PointSets/LbPointSet.h"
#include "../Math/LbDeterministicMath.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/LiberaFX.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <new>

namespace liberafx::point_set {
namespace point_set_detail {
constexpr std::uint32_t kWidths[] = {3, 3, 4, 2, 2, 4};
constexpr const char* kNames[] = {"Position", "Normal", "Tangent", "UV0", "UV1", "Color"};
constexpr std::uint32_t kMaxPoints = 1000000, kMaxIndices = 6000000;

auto unit(double* value) noexcept -> bool {
    const auto length = liberafx::math::deterministic::hypot(value[0], value[1], value[2]);
    if (!(length > 0) || !std::isfinite(length)) return false;
    for (auto lane = 0u; lane < 3; ++lane) value[lane] /= length;
    return true;
}
auto inUnit(double value) noexcept { return std::isfinite(value) && value >= 0 && value < 1; }
} // namespace point_set_detail
using namespace point_set_detail;

auto builtInWidth(Attribute attribute) noexcept -> std::uint32_t {
    const auto index = static_cast<std::uint32_t>(attribute);
    return index < static_cast<std::uint32_t>(Attribute::BuiltInCount) ? kWidths[index] : 0;
}

auto findBuiltIn(const char* name, Attribute& attribute) noexcept -> bool {
    if (!name) return false;
    for (auto index = 0u; index < static_cast<std::uint32_t>(Attribute::BuiltInCount); ++index)
        if (std::strcmp(name, kNames[index]) == 0) { attribute = static_cast<Attribute>(index); return true; }
    return false;
}

void encode(const Location& location, double* lanes) noexcept {
    lanes[0] = static_cast<double>(location.set) * 4 + static_cast<double>(location.domain);
    lanes[1] = location.index;
    lanes[2] = location.u;
    lanes[3] = location.v;
}

auto decode(const double* lanes, Location& location) noexcept -> Result {
    for (auto lane = 0u; lane < 4; ++lane) if (!std::isfinite(lanes[lane])) return Result::NonFinite;
    if (lanes[0] < 0 || lanes[0] > 4.0 * UINT32_MAX || lanes[1] < 0 || lanes[1] > UINT32_MAX ||
        lanes[0] != std::floor(lanes[0]) || lanes[1] != std::floor(lanes[1])) return Result::InvalidArgument;
    const auto packed = static_cast<std::uint64_t>(lanes[0]);
    if (packed % 4 >= kLbDomainCount) return Result::InvalidArgument;
    location.set = static_cast<std::uint32_t>(packed / 4);
    location.domain = static_cast<Domain>(packed % 4);
    location.index = static_cast<std::uint32_t>(lanes[1]);
    location.u = static_cast<float>(lanes[2]);
    location.v = static_cast<float>(lanes[3]);
    return Result::Ok;
}

auto PointSet::configure(const LiberaProceduralModelView& view, bool lines) noexcept -> Result {
    // A point cloud has no indices; an empty set (no points yet, e.g. particles) is valid too.
    if ((!view.vertices && view.vertexCount) || (!view.indices && view.indexCount) || view.vertexCount > kMaxPoints ||
        (view.vertexCount == 0 && view.indexCount) || view.indexCount % 3 != 0 || view.indexCount > kMaxIndices)
        return Result::InvalidArgument;
    // An empty set that shares nothing is filled where it is; a failure leaves it empty.
    auto* const own = geometry_->points == 0 ? ownGeometry() : nullptr;
    const auto fail = [own](Result result) {
        if (own) *own = Geometry{};
        return result;
    };
    try {
        auto candidate = own ? std::const_pointer_cast<Geometry>(geometry_) : std::make_shared<Geometry>();
        candidate->clear();
        candidate->points = view.vertexCount;
        candidate->lines = lines;
        candidate->columns.resize(static_cast<std::size_t>(Attribute::BuiltInCount));
        for (auto column = 0u; column < candidate->columns.size(); ++column) {
            candidate->columns[column].width = kWidths[column];
            candidate->columns[column].values.resize(std::size_t{kWidths[column]} * view.vertexCount);
        }
        for (auto i = 0u; i < view.vertexCount; ++i) {
            const auto& vertex = view.vertices[i];
            const float position[3] = {vertex.position[0] - view.pivot[0], vertex.position[1] - view.pivot[1],
                vertex.position[2] - view.pivot[2]};
            const float* sources[] = {position, vertex.normal, vertex.tangent, vertex.uv, vertex.uv2, vertex.color};
            for (auto column = 0u; column < candidate->columns.size(); ++column)
                for (auto lane = 0u; lane < kWidths[column]; ++lane) {
                    const auto value = sources[column][lane];
                    if (!std::isfinite(value)) return fail(Result::NonFinite);
                    candidate->columns[column].values[std::size_t{i} * kWidths[column] + lane] = value;
                }
        }
        const auto& positions = candidate->columns[0].values;
        candidate->triangles.reserve(view.indexCount / 3);
        candidate->areaEnd.reserve(view.indexCount / 3);
        for (auto i = 0u; i < view.indexCount; i += 3) {
            const auto triangle = std::array<std::uint32_t, 3>{view.indices[i], view.indices[i + 1], view.indices[i + 2]};
            if (triangle[0] >= view.vertexCount || triangle[1] >= view.vertexCount || triangle[2] >= view.vertexCount)
                return fail(Result::InvalidArgument);
            if (lines && triangle[1] != triangle[2]) return fail(Result::InvalidArgument);
            double ab[3], ac[3];
            for (auto lane = 0u; lane < 3; ++lane) {
                ab[lane] = double(positions[triangle[1] * 3 + lane]) - positions[triangle[0] * 3 + lane];
                ac[lane] = double(positions[triangle[2] * 3 + lane]) - positions[triangle[0] * 3 + lane];
            }
            const double normal[3] = {ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]};
            candidate->area += lines ? liberafx::math::deterministic::hypot(ab[0], ab[1], ab[2]) : .5 * liberafx::math::deterministic::hypot(normal[0], normal[1], normal[2]);
            if (!std::isfinite(candidate->area)) return fail(Result::NonFinite);
            candidate->triangles.push_back(triangle);
            candidate->areaEnd.push_back(candidate->area);
        }
        geometry_ = std::move(candidate);
        pose_.reset();
        morphWeights_.reset();
        weights_.reset();
        colors_.reset();
        normals_.reset();
        user_.reset();
        strips_.reset();
        parts_.reset();
        chains_.reset();
        merged_.reset();
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return fail(Result::InsufficientWork); }
}

void PointSet::Geometry::clear() noexcept {
    points = 0;
    triangles.clear();
    areaEnd.clear();
    for (auto& column : columns) column.values.clear();
    area = 0;
    lines = false;
    boneCount = 0;
    bones.clear();
    weights.clear();
    boneNames.clear();
    sectionFirst.clear();
    sectionNames.clear();
    morphCount = 0;
    morphs.clear();
    curve.reset();
}

auto PointSet::Geometry::measure() noexcept -> Result {
    const auto& positions = columns[0].values;
    area = 0;
    for (auto t = std::size_t{}; t < triangles.size(); ++t) {
        const auto& triangle = triangles[t];
        double ab[3], ac[3];
        for (auto lane = 0u; lane < 3; ++lane) {
            ab[lane] = double(positions[triangle[1] * 3 + lane]) - positions[triangle[0] * 3 + lane];
            ac[lane] = double(positions[triangle[2] * 3 + lane]) - positions[triangle[0] * 3 + lane];
        }
        const double normal[3] = {ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]};
        area += lines ? liberafx::math::deterministic::hypot(ab[0], ab[1], ab[2]) : .5 * liberafx::math::deterministic::hypot(normal[0], normal[1], normal[2]);
        if (!std::isfinite(area)) return Result::NonFinite;
        areaEnd[t] = area;
    }
    return Result::Ok;
}

auto PointSet::ownGeometry() noexcept -> Geometry* {
    if (geometry_.use_count() != 1) return nullptr;
    std::atomic_thread_fence(std::memory_order_acquire); // the last other owner may have read it on another thread
    return std::const_pointer_cast<Geometry>(geometry_).get();
}

void PointSet::reuse() noexcept {
    static const std::shared_ptr<const Geometry> empty = std::make_shared<Geometry>();
    if (auto* own = ownGeometry()) own->clear();
    else geometry_ = empty;
    weights_.reset();
    colors_.reset();
    normals_.reset();
    user_.reset();
    strips_.reset();
    parts_.reset();
    chains_.reset();
    merged_.reset();
    pose_.reset();
    morphWeights_.reset();
}

auto PointSet::configureMoved(const PointSet& from, const float* xyz, std::uint32_t count, bool ownColumns) noexcept -> Result {
    if (&from == this || count != from.geometry_->points || (count && !xyz) || from.curve() || from.animated()) return Result::InvalidArgument;
    if (!std::all_of(xyz, xyz + std::size_t{count} * 3, [](float value) { return std::isfinite(value); })) return Result::NonFinite;
    try {
        auto geometry = ownGeometry() ? std::const_pointer_cast<Geometry>(geometry_) : std::make_shared<Geometry>();
        auto user = std::shared_ptr<std::vector<std::vector<float>>>{};
        if (ownColumns && from.user_) {
            if (user_ && user_.use_count() == 1) {
                std::atomic_thread_fence(std::memory_order_acquire);
                user = std::const_pointer_cast<std::vector<std::vector<float>>>(user_);
            } else user = std::make_shared<std::vector<std::vector<float>>>();
            *user = *from.user_;
        }
        *geometry = *from.geometry_;
        if (count) std::copy_n(xyz, std::size_t{count} * 3, geometry->columns[0].values.begin());
        const auto measured = geometry->measure();
        const auto revision = std::max(revision_, from.revision_);
        *this = from;
        revision_ = revision;
        geometry_ = std::move(geometry);
        if (user) user_ = std::move(user);
        weights_.reset();
        ++revision_;
        if (measured != Result::Ok) reuse();
        return measured;
    } catch (const std::bad_alloc&) {
        reuse();
        return Result::InsufficientWork;
    }
}

auto PointSet::reposition(const float* xyz, std::uint32_t count) noexcept -> Result {
    if (count != geometry_->points || (count && !xyz) || curve() || animated()) return Result::InvalidArgument;
    if (!std::all_of(xyz, xyz + std::size_t{count} * 3, [](float value) { return std::isfinite(value); })) return Result::NonFinite;
    // #165: points alone, in a geometry that no other set shares, are written where they are: nothing below can fail.
    if (auto* own = count && geometry_->triangles.empty() ? ownGeometry() : nullptr) {
        std::copy_n(xyz, std::size_t{count} * 3, own->columns[0].values.begin());
        weights_.reset();
        ++revision_;
        return Result::Ok;
    }
    try {
        auto candidate = std::make_shared<Geometry>(*geometry_);
        std::copy_n(xyz, std::size_t{count} * 3, candidate->columns[0].values.begin());
        if (const auto measured = candidate->measure(); measured != Result::Ok) return measured;
        geometry_ = std::move(candidate);
        weights_.reset();
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto matchesPattern(const std::string& pattern, const std::string& name, bool ignoreCase) noexcept -> bool {
    const auto same = [ignoreCase](char a, char b) {
        const auto fold = [](char letter) { return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter; };
        return ignoreCase ? fold(a) == fold(b) : a == b;
    };
    auto at = std::size_t{}, from = std::size_t{}, star = std::string::npos, letter = std::size_t{};
    while (letter < name.size()) {
        if (at < pattern.size() && pattern[at] == '*') {
            star = at++;
            from = letter;
        } else if (at < pattern.size() && same(pattern[at], name[letter])) {
            ++at;
            ++letter;
        } else if (star != std::string::npos) { // the last '*' takes one letter more
            at = star + 1;
            letter = ++from;
        } else return false;
    }
    while (at < pattern.size() && pattern[at] == '*') ++at;
    return at == pattern.size();
}

auto matchesName(const std::vector<std::string>& patterns, const std::string& name) noexcept -> bool {
    for (const auto& pattern : patterns)
        if (matchesPattern(pattern, name)) return true;
    return false;
}

auto PointSet::setSections(const std::uint32_t* first, std::uint32_t count, const std::vector<std::string>& names) noexcept -> Result {
    const auto primitives = static_cast<std::uint32_t>(geometry_->triangles.size());
    if ((count && !first) || count > kLbMaxSections || (!names.empty() && names.size() != count) || (count && first[0] != 0))
        return Result::InvalidArgument;
    for (auto k = 1u; k < count; ++k)
        if (first[k] < first[k - 1] || first[k] > primitives) return Result::InvalidArgument;
    try {
        auto candidate = std::make_shared<Geometry>(*geometry_);
        candidate->sectionFirst.assign(first, first + count);
        candidate->sectionNames = names;
        candidate->sectionNames.resize(count);
        geometry_ = std::move(candidate);
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

// The volume of each triangle's pyramid to the middle of the volume; empty when the set has no volume.
auto pyramids(const std::vector<std::array<std::uint32_t, 3>>& triangles, const std::vector<float>& positions) -> std::vector<double> {
    auto result = std::vector<double>(triangles.size());
    if (triangles.empty()) return result;
    double middle[3];
    for (auto lane = 0u; lane < 3; ++lane) middle[lane] = positions[triangles[0][0] * 3 + lane];
    const auto volume = [&](const std::array<std::uint32_t, 3>& triangle) {
        double side[3][3];
        for (auto corner = 0u; corner < 3; ++corner)
            for (auto lane = 0u; lane < 3; ++lane) side[corner][lane] = positions[triangle[corner] * 3 + lane] - middle[lane];
        const auto& [a, b, c] = side;
        return (a[0] * (b[1] * c[2] - b[2] * c[1]) + a[1] * (b[2] * c[0] - b[0] * c[2]) + a[2] * (b[0] * c[1] - b[1] * c[0])) / 6;
    };
    double total = 0, moment[3] = {};
    for (const auto& triangle : triangles) {
        const auto part = volume(triangle);
        total += part;
        for (auto lane = 0u; lane < 3; ++lane)
            moment[lane] += part * (middle[lane] + double(positions[triangle[0] * 3 + lane]) + positions[triangle[1] * 3 + lane] + positions[triangle[2] * 3 + lane]) / 4;
    }
    if (!std::isfinite(total) || std::abs(total) < 1e-12) return {};
    for (auto lane = 0u; lane < 3; ++lane) middle[lane] = moment[lane] / total;
    for (auto t = std::size_t{}; t < triangles.size(); ++t) result[t] = std::max(0.0, total > 0 ? volume(triangles[t]) : -volume(triangles[t]));
    return result;
}

auto PointSet::section(std::uint32_t index) const noexcept -> std::uint32_t {
    const auto& first = geometry_->sectionFirst;
    return first.empty() ? 0 : static_cast<std::uint32_t>(std::upper_bound(first.begin(), first.end(), index) - first.begin()) - 1;
}

auto PointSet::weight(const Weighting& weighting) noexcept -> Result {
    if (weighting.attribute == kLbVolumeWeight) return weightByVolume();
    const auto& g = *geometry_;
    const auto bones = weighting.attribute == kLbBoneWeight;
    const auto sections = weighting.attribute == kLbSectionWeight;
    const auto segments = g.lines || g.curve; // primitives (a, b, b)
    if ((!bones && !sections && (weighting.attribute >= g.columns.size() || weighting.lane >= g.columns[weighting.attribute].width)) ||
        ((bones || sections) && weighting.names.empty()) ||
        !std::isfinite(weighting.low) || !std::isfinite(weighting.high) || weighting.high < weighting.low)
        return Result::InvalidArgument;
    // Bone groups need the skin and its names; until the engine gives them the set picks unweighted.
    try {
        if (bones && (!skinned() || g.boneNames.size() != g.boneCount)) {
            weights_.reset();
            return weighMerged();
        }
        auto weights = std::make_shared<Weights>();
        std::vector<char> grouped;
        if (bones) {
            grouped.resize(g.boneCount);
            for (auto bone = std::size_t{}; bone < g.boneCount; ++bone) grouped[bone] = matchesName(weighting.names, g.boneNames[bone]);
        }
        // Sections: a selected flag a primitive, from the section names ("#k" = section k).
        std::vector<char> chosen;
        if (sections) {
            const auto sectionCount = this->sectionCount();
            std::vector<char> picked(sectionCount);
            for (auto k = 0u; k < sectionCount; ++k) {
                const auto name = g.sectionNames.empty() ? std::string{} : g.sectionNames[k];
                picked[k] = matchesName(weighting.names, name) || matchesName(weighting.names, "#" + std::to_string(k));
            }
            chosen.resize(g.triangles.size());
            for (auto k = 0u; k < sectionCount; ++k) {
                const auto begin = g.sectionFirst.empty() ? 0u : g.sectionFirst[k];
                const auto end = k + 1 < g.sectionFirst.size() ? g.sectionFirst[k + 1] : static_cast<std::uint32_t>(g.triangles.size());
                for (auto t = begin; t < end && t < chosen.size(); ++t) chosen[t] = picked[k];
            }
        }
        const auto* column = bones || sections ? nullptr : &g.columns[weighting.attribute];
        std::vector<double> point(g.points);
        if (sections)
            for (auto t = std::size_t{}; t < g.triangles.size(); ++t)
                if (chosen[t]) for (const auto corner : g.triangles[t]) point[corner] = 1;
        for (auto i = std::size_t{}; i < g.points; ++i) {
            double value = 0;
            if (sections) value = point[i];
            else if (bones)
                for (auto lane = 0u; lane < 4; ++lane)
                    value += grouped[g.bones[i * 4 + lane]] ? g.weights[i * 4 + lane] : 0.0f;
            else value = values(weighting.attribute)[i * column->width + weighting.lane];
            if (!sections)
                point[i] = weighting.high == weighting.low ? (value >= weighting.low ? 1.0 : 0.0)
                                                           : std::clamp((value - weighting.low) / (double(weighting.high) - weighting.low), 0.0, 1.0);
        }
        weighPoints(*weights, point);
        weights->primitiveEnd.reserve(g.triangles.size());
        for (auto t = std::size_t{}; t < g.triangles.size(); ++t) {
            const auto& triangle = g.triangles[t];
            const auto area = g.areaEnd[t] - (t ? g.areaEnd[t - 1] : 0.0);
            // A segment (a, b, b) weighs its two ends equally.
            const auto mean = sections ? (chosen[t] ? 1.0 : 0.0)
                              : segments ? (point[triangle[0]] + point[triangle[1]]) / 2
                                         : (point[triangle[0]] + point[triangle[1]] + point[triangle[2]]) / 3;
            weights->primitives += area * mean;
            weights->primitiveEnd.push_back(weights->primitives);
            if (mean > 0) weights->primitivePicks.push_back(static_cast<std::uint32_t>(t));
        }
        weights_ = std::move(weights);
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

// The running weights and the picks of the points. Merged points count once, with the largest weight among them.
void PointSet::weighPoints(Weights& weights, std::vector<double> point) const {
    if (merged_) {
        for (auto i = std::size_t{}; i < point.size(); ++i) {
            const auto first = (*merged_)[i];
            if (first == i) continue;
            point[first] = std::max(point[first], point[i]);
            point[i] = 0;
        }
        // Nothing weighs anything: every place that is left counts the same.
        if (std::all_of(point.begin(), point.end(), [](double value) { return value == 0; }))
            for (auto i = std::size_t{}; i < point.size(); ++i) point[i] = (*merged_)[i] == i ? 1.0 : 0.0;
    }
    weights.pointEnd.reserve(point.size());
    for (auto i = std::size_t{}; i < point.size(); ++i) {
        weights.points += point[i];
        weights.pointEnd.push_back(weights.points);
        if (point[i] > 0) weights.pointPicks.push_back(static_cast<std::uint32_t>(i));
    }
}

auto PointSet::weighMerged() noexcept -> Result {
    if (!merged_) return Result::Ok;
    try {
        auto places = std::make_shared<Weights>();
        weighPoints(*places, std::vector<double>(geometry_->points, 1.0));
        weights_ = std::move(places);
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::weightByVolume() noexcept -> Result {
    const auto& g = *geometry_;
    try {
        const auto volumes = g.lines || g.curve ? std::vector<double>{} : pyramids(g.triangles, g.columns[0].values);
        if (volumes.empty() && !merged_) { weights_.reset(); return Result::Ok; }
        auto weights = std::make_shared<Weights>();
        weighPoints(*weights, std::vector<double>(g.points, 1.0));
        weights->primitiveEnd.reserve(volumes.size());
        for (auto t = 0u; t < volumes.size(); ++t) {
            weights->primitives += volumes[t];
            weights->primitiveEnd.push_back(weights->primitives);
            if (volumes[t] > 0) weights->primitivePicks.push_back(t);
        }
        weights_ = std::move(weights);
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::shareWeights(const PointSet& other) noexcept -> bool {
    if (other.geometry_ != geometry_ || !other.weights_) return false;
    weights_ = other.weights_;
    return true;
}

auto PointSet::setColors(const float* rgba, std::uint32_t count) noexcept -> Result {
    if (count != geometry_->points || (count && !rgba)) return Result::InvalidArgument;
    if (!std::all_of(rgba, rgba + std::size_t{count} * 4, [](float value) { return std::isfinite(value); }))
        return Result::NonFinite;
    try {
        colors_ = std::make_shared<const std::vector<float>>(rgba, rgba + std::size_t{count} * 4);
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::setNormals(const float* xyz, std::uint32_t count) noexcept -> Result {
    if (count != geometry_->points || (count && !xyz) || curve()) return Result::InvalidArgument;
    if (!std::all_of(xyz, xyz + std::size_t{count} * 3, [](float value) { return std::isfinite(value); }))
        return Result::NonFinite;
    try {
        normals_ = std::make_shared<const std::vector<float>>(xyz, xyz + std::size_t{count} * 3);
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::values(std::uint32_t attribute) const noexcept -> const std::vector<float>& {
    if (colors_ && attribute == static_cast<std::uint32_t>(Attribute::Color)) return *colors_;
    if (normals_ && attribute == static_cast<std::uint32_t>(Attribute::Normal)) return *normals_;
    return geometry_->columns[attribute].values;
}

auto PointSet::shareColors(const PointSet& other) noexcept -> bool {
    if (other.geometry_ != geometry_ || !other.colors_) return false;
    colors_ = other.colors_;
    normals_ = other.normals_;
    user_ = other.user_; // the same rule made them all (#107)
    return true;
}

auto PointSet::setUserColumns(std::vector<std::vector<float>> columns) noexcept -> Result {
    if (columns.size() > kLbMaxUserColumns) return Result::InvalidArgument;
    const auto expected = std::size_t{geometry_->points} * 4;
    for (const auto& column : columns) {
        if (!column.empty() && column.size() != expected) return Result::InvalidArgument;
        if (!std::all_of(column.begin(), column.end(), [](float value) { return std::isfinite(value); })) return Result::NonFinite;
    }
    try {
        user_ = std::make_shared<std::vector<std::vector<float>>>(std::move(columns));
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::writeUserColumn(std::uint32_t column, const float* values) noexcept -> Result {
    if (!values || !hasUserColumn(column)) return Result::InvalidArgument;
    const auto count = std::size_t{geometry_->points} * 4;
    if (!std::all_of(values, values + count, [](float value) { return std::isfinite(value); })) return Result::NonFinite;
    try {
        if (user_.use_count() == 1) std::atomic_thread_fence(std::memory_order_acquire); // the last other owner may have read it on another thread
        else user_ = std::make_shared<std::vector<std::vector<float>>>(*user_);
        std::copy_n(values, count, (*std::const_pointer_cast<std::vector<std::vector<float>>>(user_))[column].begin());
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::setStrips(Strips strips) noexcept -> Result {
    if (curve() || strips.closed.empty() || strips.closed.size() > kLbMaxStrips || strips.first.size() != strips.closed.size() + 1 ||
        strips.first.front() != 0 || strips.first.back() != geometry_->points || !std::is_sorted(strips.first.begin(), strips.first.end()))
        return Result::InvalidArgument;
    try {
        strips_ = std::make_shared<const Strips>(std::move(strips));
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::strip(std::uint32_t point) const noexcept -> std::uint32_t {
    if (!strips_ || point >= strips_->first.back()) return 0;
    const auto& first = strips_->first;
    return static_cast<std::uint32_t>(std::upper_bound(first.begin(), first.end(), point) - first.begin()) - 1;
}

auto PointSet::setChains(Chains chains) noexcept -> Result {
    if (chains.keys.size() != geometry_->points || chains.points.size() != chains.strips.size() ||
        !std::is_sorted(chains.strips.begin(), chains.strips.end()) ||
        std::any_of(chains.points.begin(), chains.points.end(), [&](std::uint32_t point) { return point >= geometry_->points; }))
        return Result::InvalidArgument;
    try {
        chains_ = std::make_shared<const Chains>(std::move(chains));
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::shareUserColumns(const PointSet& other) noexcept -> bool {
    if (other.geometry_ != geometry_ || !other.user_) return false;
    user_ = other.user_;
    return true;
}

auto PointSet::hasUserColumn(std::uint32_t column) const noexcept -> bool {
    return user_ && column < user_->size() && !(*user_)[column].empty();
}

auto PointSet::setSkin(const std::uint16_t* bones, const float* weights, std::uint32_t boneCount,
    const std::vector<std::string>& names) noexcept -> Result {
    const auto points = geometry_->points;
    if (boneCount == 0 || boneCount > kLbMaxSkinBones || (points && (!bones || !weights)) || geometry_->lines || geometry_->curve ||
        (!names.empty() && names.size() != boneCount))
        return Result::InvalidArgument;
    try {
        auto candidate = std::make_shared<Geometry>(*geometry_);
        candidate->boneCount = boneCount;
        candidate->boneNames = names;
        candidate->bones.assign(bones, bones + std::size_t{points} * 4);
        candidate->weights.resize(std::size_t{points} * 4);
        for (auto point = std::size_t{}; point < points; ++point) {
            auto total = 0.0;
            for (auto lane = 0u; lane < 4; ++lane) {
                const auto weight = weights[point * 4 + lane];
                if (!std::isfinite(weight) || weight < 0 || bones[point * 4 + lane] >= boneCount) return Result::InvalidArgument;
                total += weight;
            }
            for (auto lane = 0u; lane < 4; ++lane)
                candidate->weights[point * 4 + lane] = total > 0 ? static_cast<float>(weights[point * 4 + lane] / total) : 0.0f;
        }
        auto identity = std::make_shared<std::vector<float>>(std::size_t{boneCount} * 12, 0.0f);
        for (auto bone = std::size_t{}; bone < boneCount; ++bone)
            for (auto row = 0u; row < 3; ++row) (*identity)[bone * 12 + row * 4 + row] = 1;
        geometry_ = std::move(candidate);
        pose_ = std::move(identity);
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::setMorphs(const float* deltas, std::uint32_t morphCount) noexcept -> Result {
    const auto points = std::size_t{geometry_->points};
    if (morphCount == 0 || morphCount > kLbMaxMorphs || (points && !deltas) || geometry_->lines || geometry_->curve ||
        points * morphCount * 6 > std::size_t{64} * 1024 * 1024) return Result::InvalidArgument;
    for (auto i = std::size_t{}; i < points * morphCount * 6; ++i)
        if (!std::isfinite(deltas[i])) return Result::NonFinite;
    try {
        auto candidate = std::make_shared<Geometry>(*geometry_);
        candidate->morphCount = morphCount;
        candidate->morphs.assign(deltas, deltas + points * morphCount * 6);
        geometry_ = std::move(candidate);
        morphWeights_ = std::make_shared<const std::vector<float>>(morphCount, 0.0f);
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::setMorphWeights(const float* weights, std::uint32_t morphCount) noexcept -> Result {
    if (geometry_->morphCount == 0 || morphCount != geometry_->morphCount || !weights) return Result::InvalidArgument;
    for (auto i = 0u; i < morphCount; ++i)
        if (!std::isfinite(weights[i])) return Result::NonFinite;
    try {
        morphWeights_ = std::make_shared<const std::vector<float>>(weights, weights + morphCount);
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::setPose(const float* matrices, std::uint32_t boneCount) noexcept -> Result {
    if (!skinned() || boneCount != geometry_->boneCount || !matrices) return Result::InvalidArgument;
    for (auto i = std::size_t{}; i < std::size_t{boneCount} * 12; ++i)
        if (!std::isfinite(matrices[i])) return Result::NonFinite;
    try {
        pose_ = std::make_shared<const std::vector<float>>(matrices, matrices + std::size_t{boneCount} * 12);
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

// One point's attribute, skinned when the set is (Position as a point, Normal and Tangent as directions).
void PointSet::corner(std::uint32_t attribute, std::uint32_t point, double* value) const noexcept {
    const auto& column = geometry_->columns[attribute];
    const auto& stored = values(attribute);
    for (auto lane = 0u; lane < column.width; ++lane) value[lane] = stored[std::size_t{point} * column.width + lane];
    // Morphs first (rest space): Position and the shape's own Normal move by sum(weight * delta).
    const auto moves = attribute == static_cast<std::uint32_t>(Attribute::Position) ||
        (attribute == static_cast<std::uint32_t>(Attribute::Normal) && !normals_);
    if (geometry_->morphCount && morphWeights_ && moves) {
        const auto points = std::size_t{geometry_->points};
        for (auto morph = std::size_t{}; morph < geometry_->morphCount; ++morph) {
            const auto weight = (*morphWeights_)[morph];
            if (weight == 0) continue;
            const auto* delta = geometry_->morphs.data() + (morph * points + point) * 6 + attribute * 3;
            for (auto lane = 0u; lane < 3; ++lane) value[lane] += weight * delta[lane];
        }
    }
    if (!skinned() || attribute > static_cast<std::uint32_t>(Attribute::Tangent) || !pose_) return;
    const auto w = attribute == 0 ? 1.0 : 0.0; // positions translate, directions do not
    double out[3] = {};
    auto any = false;
    for (auto lane = 0u; lane < 4; ++lane) {
        const auto weight = geometry_->weights[std::size_t{point} * 4 + lane];
        if (weight == 0) continue;
        any = true;
        const auto* m = pose_->data() + std::size_t{geometry_->bones[std::size_t{point} * 4 + lane]} * 12;
        for (auto row = 0u; row < 3; ++row)
            out[row] += weight * (m[row * 4] * value[0] + m[row * 4 + 1] * value[1] + m[row * 4 + 2] * value[2] + m[row * 4 + 3] * w);
    }
    if (any) std::copy_n(out, 3, value);
}

auto PointSet::count(Domain domain) const noexcept -> std::uint32_t {
    return domain == Domain::Point ? geometry_->points : static_cast<std::uint32_t>(geometry_->triangles.size());
}

auto PointSet::pickCount(Domain domain) const noexcept -> std::uint32_t {
    if (weights_) {
        const auto& picks = domain == Domain::Point ? weights_->pointPicks : weights_->primitivePicks;
        if (!picks.empty()) return static_cast<std::uint32_t>(picks.size());
    }
    return count(domain);
}

auto PointSet::width(std::uint32_t attribute) const noexcept -> std::uint32_t {
    if (isUserColumn(attribute) || attribute == kLbBoneIndicesAttribute || attribute == kLbBoneWeightsAttribute) return 4;
    if (attribute >= static_cast<std::uint32_t>(CurveAttribute::Binormal)) return curveAttributeWidth(attribute);
    return attribute < geometry_->columns.size() ? geometry_->columns[attribute].width : 0;
}

auto PointSet::sample(std::uint32_t set, Domain domain, double index, double r0, double r1, double r2,
    Location& output) const noexcept -> Result {
    if (!inUnit(r0) || !inUnit(r1) || !inUnit(r2) || std::isnan(index)) return Result::InvalidArgument;
    const auto total = count(domain);
    auto result = Location{set, domain, 0, 0, 0};
    // An empty domain gives the empty location, which reads as zeros (dynamic sets start empty).
    if (total == 0) { output = result; return Result::Ok; }
    const auto picked = std::isfinite(index) && index >= 0;
    // Zero-weight elements have empty intervals, so upper_bound never lands on one.
    auto pick = [r0](const std::vector<double>& ends, double sum) {
        const auto target = std::min(r0 * sum, std::nextafter(sum, 0.0));
        return static_cast<std::uint32_t>(std::upper_bound(ends.begin(), ends.end(), target) - ends.begin());
    };
    // A weighted set numbers only its elements above weight 0 (#101), so index i is the i-th of the selected part.
    auto byIndex = [&](const std::vector<std::uint32_t>* picks) {
        const auto wrapped = [&](std::uint32_t n) { return static_cast<std::uint32_t>(std::fmod(std::floor(index), n)); };
        return picks && !picks->empty() ? (*picks)[wrapped(static_cast<std::uint32_t>(picks->size()))] : wrapped(total);
    };
    if (domain == Domain::Point) {
        if (picked) result.index = byIndex(weights_ ? &weights_->pointPicks : nullptr);
        else if (weights_ && weights_->points > 0) result.index = pick(weights_->pointEnd, weights_->points);
        else result.index = std::min(static_cast<std::uint32_t>(r0 * total), total - 1);
    } else {
        if (picked) result.index = byIndex(weights_ ? &weights_->primitivePicks : nullptr);
        else if (weights_ && weights_->primitives > 0) result.index = pick(weights_->primitiveEnd, weights_->primitives);
        else {
            const auto area = geometry_->area;
            if (!(area > 0)) { output = result; return Result::Ok; }
            result.index = pick(geometry_->areaEnd, area);
        }
        // Uniform along a segment (a curve segment's u is already by length).
        if (geometry_->lines || geometry_->curve) result.u = static_cast<float>(r1);
        else {
            const auto root = std::sqrt(r1);
            result.u = static_cast<float>(root * (1 - r2));
            result.v = static_cast<float>(root * r2);
        }
    }
    output = result;
    return Result::Ok;
}

auto PointSet::read(const Location& location, std::uint32_t attribute, double* output) const noexcept -> Result {
    const auto& g = *geometry_;
    if (output && isUserColumn(attribute)) return readUser(location, attribute - kLbUserColumnBase, output);
    if (output && (attribute == kLbBoneIndicesAttribute || attribute == kLbBoneWeightsAttribute)) {
        std::fill_n(output, 4, 0.0);
        if (!skinned() || location.index >= count(location.domain)) return Result::Ok;
        auto point = location.index;
        if (location.domain == Domain::Primitive) {
            if (!std::isfinite(location.u) || !std::isfinite(location.v)) return Result::NonFinite;
            const auto& triangle = g.triangles[location.index];
            const double weights[3] = {1.0 - location.u - location.v, location.u, location.v};
            const auto corner = weights[1] > weights[0] && weights[1] >= weights[2] ? 1 : weights[2] > weights[0] ? 2 : 0;
            point = triangle[corner];
        }
        for (auto lane = 0u; lane < 4; ++lane)
            output[lane] = attribute == kLbBoneIndicesAttribute ? double(g.bones[std::size_t{point} * 4 + lane]) : double(g.weights[std::size_t{point} * 4 + lane]);
        return Result::Ok;
    }
    if (output && attribute >= static_cast<std::uint32_t>(CurveAttribute::Binormal)) return readCurve(location, attribute, output);
    if (!output || attribute >= g.columns.size()) return Result::InvalidArgument;
    const auto width = g.columns[attribute].width;
    // A location past the end reads zeros: a dynamic set may have shrunk since it was sampled.
    if (location.index >= count(location.domain)) {
        std::fill_n(output, width, 0.0);
        return Result::Ok;
    }
    double value[4] = {};
    if (location.domain == Domain::Point) corner(attribute, location.index, value);
    else if (g.curve) {
        // Curves evaluate the segment: Position, Normal, Tangent (w 1) from the frame, UV0 = (global u, segment u),
        // UV1 = (length, roll); other columns blend the segment's two knots.
        if (!std::isfinite(location.u)) return Result::NonFinite;
        CurveFrame frame;
        if (const auto result = curveFrame(location, frame); result != Result::Ok) return result;
        switch (static_cast<Attribute>(attribute)) {
        case Attribute::Position: std::copy_n(frame.position, 3, value); break;
        case Attribute::Normal: std::copy_n(frame.normal, 3, value); break;
        case Attribute::Tangent: std::copy_n(frame.tangent, 3, value); value[3] = 1; break;
        case Attribute::UV0: value[0] = frame.curveU; value[1] = location.u; break;
        case Attribute::UV1: value[0] = frame.length; value[1] = frame.roll; break;
        default: {
            const auto& segment = g.triangles[location.index];
            const auto u = std::clamp(double(location.u), 0.0, 1.0);
            double a[4] = {}, b[4] = {};
            corner(attribute, segment[0], a);
            corner(attribute, segment[1], b);
            for (auto lane = 0u; lane < width; ++lane) value[lane] = a[lane] + (b[lane] - a[lane]) * u;
        }
        }
        std::copy_n(value, width, output);
        return Result::Ok;
    } else {
        if (!std::isfinite(location.u) || !std::isfinite(location.v)) return Result::NonFinite;
        const auto& triangle = g.triangles[location.index];
        const double weights[3] = {1.0 - location.u - location.v, location.u, location.v};
        for (auto c = 0u; c < 3; ++c) {
            double lanes[4] = {};
            corner(attribute, triangle[c], lanes);
            for (auto lane = 0u; lane < width; ++lane) value[lane] += lanes[lane] * weights[c];
        }
    }
    if (attribute == static_cast<std::uint32_t>(Attribute::Normal) && !unit(value)) {
        // Points and segments have no geometric normal: +Y.
        if (location.domain == Domain::Point || g.lines) { value[0] = 0; value[1] = 1; value[2] = 0; }
        else {
            const auto& triangle = g.triangles[location.index];
            double pa[4] = {}, pb[4] = {}, pc[4] = {};
            corner(0, triangle[0], pa);
            corner(0, triangle[1], pb);
            corner(0, triangle[2], pc);
            double ab[3], ac[3];
            for (auto lane = 0u; lane < 3; ++lane) { ab[lane] = pb[lane] - pa[lane]; ac[lane] = pc[lane] - pa[lane]; }
            value[0] = ab[1] * ac[2] - ab[2] * ac[1];
            value[1] = ab[2] * ac[0] - ab[0] * ac[2];
            value[2] = ab[0] * ac[1] - ab[1] * ac[0];
            if (!unit(value)) return Result::InvalidArgument;
        }
    }
    std::copy_n(value, width, output);
    return Result::Ok;
}

// A user column (#107) at a location: 4 lanes, triangles blend their corners and segments their two ends; zeros when
// the set has no such column or the location is past the end.
auto PointSet::readUser(const Location& location, std::uint32_t column, double* output) const noexcept -> Result {
    std::fill_n(output, 4, 0.0);
    if (!hasUserColumn(column) || location.index >= count(location.domain)) return Result::Ok;
    const auto& values = (*user_)[column];
    auto add = [&](std::uint32_t point, double weight) {
        for (auto lane = 0u; lane < 4; ++lane) output[lane] += weight * values[std::size_t{point} * 4 + lane];
    };
    if (location.domain == Domain::Point) { add(location.index, 1); return Result::Ok; }
    if (!std::isfinite(location.u) || !std::isfinite(location.v)) return Result::NonFinite;
    const auto& triangle = geometry_->triangles[location.index];
    if (geometry_->lines || geometry_->curve) {
        const auto u = std::clamp(double(location.u), 0.0, 1.0);
        add(triangle[0], 1 - u);
        add(triangle[1], u);
        return Result::Ok;
    }
    add(triangle[0], 1.0 - location.u - location.v);
    add(triangle[1], location.u);
    add(triangle[2], location.v);
    return Result::Ok;
}

void PointSet::appendGpu(std::vector<std::uint32_t>& out, std::uint32_t block, std::uint32_t* header) const {
    auto bits = [](float value) { std::uint32_t word; std::memcpy(&word, &value, 4); return word; };
    auto offset = [&] { return static_cast<std::uint32_t>(out.size() - block); };
    const auto& g = *geometry_;
    header[0] = g.points;
    header[1] = static_cast<std::uint32_t>(g.triangles.size());
    for (auto column = 0u; column < 6; ++column) {
        header[2 + column] = offset();
        for (const auto value : values(column)) out.push_back(bits(value));
    }
    header[8] = offset();
    for (const auto& triangle : g.triangles) out.insert(out.end(), triangle.begin(), triangle.end());
    header[9] = offset();
    const auto heavy = weights_ && weights_->primitives > 0;
    for (const auto end : heavy ? weights_->primitiveEnd : g.areaEnd) out.push_back(bits(static_cast<float>(end)));
    header[10] = bits(static_cast<float>(heavy ? weights_->primitives : g.area));
    // Curves keep the lines bit (a segment's u is uniform by length) and add bit 8; see appendGpuCurve.
    header[11] = (g.lines || g.curve ? 1u : 0u) | (skinned() ? 2u : 0u) | (g.curve ? 8u : 0u);
    if (g.curve) appendGpuCurve(out, block, header);
    if (user_ && std::any_of(user_->begin(), user_->end(), [](const auto& column) { return !column.empty(); })) {
        // #107: a table, which is a count and as many offsets (0 = no such column), then the columns, 4 floats a point.
        header[24] = offset();
        out.push_back(static_cast<std::uint32_t>(user_->size()));
        const auto table = out.size();
        out.resize(out.size() + user_->size());
        for (auto column = std::size_t{}; column < user_->size(); ++column) {
            if ((*user_)[column].empty()) continue;
            out[table + column] = offset();
            for (const auto value : (*user_)[column]) out.push_back(bits(value));
        }
    }
    if (weights_ && (!weights_->pointPicks.empty() || !weights_->primitivePicks.empty())) {
        // #101 pick lists: [point list, primitive list] offsets, each list a count then the indices (0 = none).
        header[25] = offset();
        const auto table = out.size();
        out.resize(out.size() + 2);
        const std::vector<std::uint32_t>* lists[] = {&weights_->pointPicks, &weights_->primitivePicks};
        for (auto list = 0u; list < 2; ++list) {
            if (lists[list]->empty()) continue;
            out[table + list] = offset();
            out.push_back(static_cast<std::uint32_t>(lists[list]->size()));
            out.insert(out.end(), lists[list]->begin(), lists[list]->end());
        }
    }
    if (weights_ && weights_->points > 0) {
        header[16] = offset();
        for (const auto end : weights_->pointEnd) out.push_back(bits(static_cast<float>(end)));
        header[17] = bits(static_cast<float>(weights_->points));
    }
    if (g.morphCount) {
        header[18] = offset();
        // #491: no morph moves a written Normal, so its lanes (3 to 5 of 6) are packed as zeros and the shader stays as it is.
        for (auto lane = std::size_t{}; lane < g.morphs.size(); ++lane) out.push_back(normals_ && lane % 6 >= 3 ? 0u : bits(g.morphs[lane]));
        header[19] = g.morphCount;
        header[20] = offset();
        out.resize(out.size() + g.morphCount);
        writeGpuMorphWeights(out.data() + block + header[20]);
    }
    if (!skinned()) return;
    header[12] = offset();
    for (auto point = std::size_t{}; point < g.points; ++point) {
        out.push_back(g.bones[point * 4] | std::uint32_t{g.bones[point * 4 + 1]} << 16);
        out.push_back(g.bones[point * 4 + 2] | std::uint32_t{g.bones[point * 4 + 3]} << 16);
    }
    header[13] = offset();
    for (const auto weight : g.weights) out.push_back(bits(weight));
    header[14] = offset();
    out.resize(out.size() + std::size_t{g.boneCount} * 12);
    writeGpuPose(out.data() + block + header[14]);
    header[15] = g.boneCount;
}

void PointSet::writeGpuMorphWeights(std::uint32_t* words) const noexcept {
    if (!geometry_->morphCount || !morphWeights_) return;
    std::memcpy(words, morphWeights_->data(), morphWeights_->size() * sizeof(float));
}

void PointSet::writeGpuPose(std::uint32_t* words) const noexcept {
    if (!skinned() || !pose_) return;
    std::memcpy(words, pose_->data(), pose_->size() * sizeof(float));
}

auto packGpu(const PointSet* const* sets, std::size_t count, std::vector<std::uint32_t>& out, const GpuReservation* reservations,
    std::uint32_t* tail) -> std::uint32_t {
    const auto block = static_cast<std::uint32_t>(out.size());
    out.resize(out.size() + 1 + kLbGpuSetWords * count);
    out[block] = static_cast<std::uint32_t>(count);
    const auto reserved = [&](std::size_t index) { return reservations && reservations[index].reserved; };
    for (auto index = std::size_t{}; index < count; ++index) {
        std::uint32_t header[kLbGpuSetWords] = {};
        if (sets[index] && !reserved(index)) sets[index]->appendGpu(out, block, header);
        if (reserved(index) && reservations[index].userColumns != 0) {
            // #193: the table of user columns is uploaded; the GPU writes only the columns it points at.
            header[24] = static_cast<std::uint32_t>(out.size() - block);
            const auto& columns = reservations[index].columns;
            const auto length = *std::max_element(columns, columns + reservations[index].userColumns) + 1;
            out.push_back(length);
            out.resize(out.size() + length);
        }
        std::copy_n(header, kLbGpuSetWords, out.begin() + block + 1 + kLbGpuSetWords * index);
    }
    // #140: the GPU-written regions come last, so engines upload only the words before them.
    if (tail) *tail = static_cast<std::uint32_t>(out.size());
    for (auto index = std::size_t{}; index < count; ++index) {
        if (!reserved(index)) continue;
        const auto& r = reservations[index];
        const auto start = static_cast<std::uint32_t>(out.size() - block) + gpu_point_set::kLbRegionHeaderWords;
        auto* header = out.data() + block + 1 + kLbGpuSetWords * index;
        for (auto column = 0u; column < 6; ++column) header[2 + column] = start + gpu_point_set::kLbColumnStart[column] * r.points;
        header[8] = start + gpu_point_set::kLbPointWords * r.points;
        header[9] = header[8] + 3 * r.primitives;
        header[11] = (r.lines ? 1u : 0u) | kLbGpuPublishedFlag;
        for (auto own = 0u; own < r.userColumns; ++own) out[block + header[24] + 1 + r.columns[own]] = header[8] + gpu_point_set::kLbUserColumnWords * r.points * own;
        out.resize(out.size() + gpu_point_set::regionWords(r.points, r.primitives, r.userColumns));
        out[block + start - gpu_point_set::kLbRegionHeaderWords + 3] = r.points;
        out[block + start - gpu_point_set::kLbRegionHeaderWords + 4] = r.primitives;
        out[block + start - gpu_point_set::kLbRegionHeaderWords + 5] =
            r.lines ? gpu_point_set::kLbKindTopology : r.userColumns == 2 ? gpu_point_set::kLbKindLinks : r.userColumns == 1 ? gpu_point_set::kLbKindValues : gpu_point_set::kLbKindParticles;
    }
    return block;
}
}
