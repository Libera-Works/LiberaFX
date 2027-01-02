#include "liberafx/engine/PointSets/LbPointSet.h"
#include "../Math/LbDeterministicMath.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <new>
#include <tuple>
#include <utility>

// Curve sets (#105, docs/design/spline-point-sets.md): cubic Bezier segments (Catmull-Rom converted at configure),
// an arc-length table of kLbCurveSteps equal-length steps a segment, and rotation-minimising frames.
namespace liberafx::point_set {
// One strip of a curve set (#116): its knots, its segments, and its own twist. The last entry of a table only ends the others.
struct CurveStrip final {
    std::uint32_t knot = 0, segment = 0;
    bool closed = false;
    double twist = 0;
};
struct CurveData final {
    CurveType type = CurveType::Bezier;
    bool closed = false;
    std::vector<std::array<double, 12>> controls; // a segment: P0, P1, P2, P3
    std::vector<float> steps;                     // a segment: (kLbCurveSteps + 1) * 4 floats: t, transported normal
    std::vector<double> upRoll, knotRoll, scale;  // a knot (scale: 3); upRoll aligns the frame with the knot's up
    double twist = 0;                             // closed: transport angle left at the end, spread over the length
    std::vector<CurveStrip> strips;               // #116: count + 1; empty for one curve
};

namespace point_set_curve_detail {
using V = std::array<double, 3>;
constexpr auto kPi = 3.14159265358979323846;
constexpr std::uint32_t kLengthSamples = 256;
constexpr std::uint32_t kStepFloats = (kLbCurveSteps + 1) * 4;

auto add(const V& a, const V& b) noexcept -> V { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
auto sub(const V& a, const V& b) noexcept -> V { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
auto mul(const V& a, double s) noexcept -> V { return {a[0] * s, a[1] * s, a[2] * s}; }
auto dot(const V& a, const V& b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
auto cross(const V& a, const V& b) noexcept -> V {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
auto length(const V& a) noexcept { return std::sqrt(dot(a, a)); }
auto normalized(const V& a, const V& fallback) noexcept -> V {
    const auto l = length(a);
    return l > 1e-12 && std::isfinite(l) ? mul(a, 1 / l) : fallback;
}
// The part of v perpendicular to unit axis t, normalised; any perpendicular when v is parallel to t.
auto perpendicular(const V& v, const V& t) noexcept -> V {
    const auto p = sub(v, mul(t, dot(v, t)));
    if (length(p) > 1e-9) return normalized(p, p);
    const V other = std::abs(t[1]) < .9 ? V{0, 1, 0} : V{1, 0, 0};
    return normalized(sub(other, mul(t, dot(other, t))), V{1, 0, 0});
}
auto rotate(const V& v, const V& axis, double angle) noexcept -> V { // Rodrigues, unit axis
    const auto c = liberafx::math::deterministic::cos(angle), s = liberafx::math::deterministic::sin(angle);
    return add(add(mul(v, c), mul(cross(axis, v), s)), mul(axis, dot(axis, v) * (1 - c)));
}
auto signedAngle(const V& from, const V& to, const V& axis) noexcept {
    return liberafx::math::deterministic::atan2(dot(cross(from, to), axis), dot(from, to));
}
auto point(const std::array<double, 12>& c, double t) noexcept -> V {
    const auto u = 1 - t, b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
    return {b0 * c[0] + b1 * c[3] + b2 * c[6] + b3 * c[9], b0 * c[1] + b1 * c[4] + b2 * c[7] + b3 * c[10],
        b0 * c[2] + b1 * c[5] + b2 * c[8] + b3 * c[11]};
}
auto derivative(const std::array<double, 12>& c, double t) noexcept -> V {
    const auto u = 1 - t, d0 = 3 * u * u, d1 = 6 * u * t, d2 = 3 * t * t;
    V out{};
    for (auto lane = 0u; lane < 3; ++lane)
        out[lane] = d0 * (c[3 + lane] - c[lane]) + d1 * (c[6 + lane] - c[3 + lane]) + d2 * (c[9 + lane] - c[6 + lane]);
    return out;
}
// Unit direction of travel. Where the derivative vanishes (a tangent of zero length at a knot) a nearby one is used,
// then the chord, then +Z.
auto tangent(const std::array<double, 12>& c, double t) noexcept -> V {
    auto d = derivative(c, t);
    if (length(d) > 1e-12) return normalized(d, d);
    d = derivative(c, std::clamp(t < .5 ? t + 1e-3 : t - 1e-3, 0.0, 1.0));
    if (length(d) > 1e-12) return normalized(d, d);
    return normalized(V{c[9] - c[0], c[10] - c[1], c[11] - c[2]}, V{0, 0, 1});
}
// Double reflection (Wang et al. 2008): carries normal n from (p0, t0) to (p1, t1) with minimal rotation.
auto transport(const V& n, const V& p0, const V& t0, const V& p1, const V& t1) noexcept -> V {
    const auto v1 = sub(p1, p0);
    const auto c1 = dot(v1, v1);
    if (c1 <= 1e-18) { // the same place, where one reflection would mirror the frame: the smallest turn of t0 onto t1 (#429)
        const auto facing = 1 + dot(t0, t1);
        return perpendicular(facing > 1e-9 ? sub(n, mul(add(t0, t1), dot(n, t1) / facing)) : n, t1);
    }
    auto r = sub(n, mul(v1, 2 / c1 * dot(v1, n)));
    const auto t = sub(t0, mul(v1, 2 / c1 * dot(v1, t0)));
    const auto v2 = sub(t1, t);
    const auto c2 = dot(v2, v2);
    if (c2 > 1e-18) r = sub(r, mul(v2, 2 / c2 * dot(v2, r)));
    return perpendicular(r, t1);
}
auto vec(const float* f) noexcept -> V { return {f[0], f[1], f[2]}; }
// Where a strip lies in its set. A set without a table is one strip.
struct Part final {
    std::uint32_t knot = 0, knots = 0, segment = 0, segments = 0;
    bool closed = false;
    double twist = 0, before = 0, length = 0; // before: the running length where it starts
};
auto partOf(const CurveData& curve, const std::vector<double>& lengthEnd, std::uint32_t knots, std::uint32_t strip) noexcept -> Part {
    const auto segments = static_cast<std::uint32_t>(lengthEnd.size());
    if (curve.strips.empty())
        return strip == 0 ? Part{0, knots, 0, segments, curve.closed, curve.twist, 0, segments ? lengthEnd.back() : 0.0} : Part{};
    if (strip + std::size_t{1} >= curve.strips.size()) return {};
    const auto& a = curve.strips[strip];
    const auto& b = curve.strips[strip + 1];
    const auto before = a.segment ? lengthEnd[a.segment - 1] : 0.0;
    return {a.knot, b.knot - a.knot, a.segment, b.segment - a.segment, a.closed, a.twist, before,
        b.segment > a.segment ? lengthEnd[b.segment - 1] - before : 0.0};
}
// The strip that holds knot or segment `index` (empty strips hold nothing).
auto stripOf(const CurveData& curve, std::uint32_t index, std::uint32_t CurveStrip::*start) noexcept -> std::uint32_t {
    if (curve.strips.empty()) return 0;
    const auto after = std::upper_bound(curve.strips.begin(), curve.strips.end(), index,
        [&](std::uint32_t value, const CurveStrip& strip) { return value < strip.*start; });
    return static_cast<std::uint32_t>(after - curve.strips.begin()) - 1;
}
// The inner points of segment s of a smooth curve: centripetal Catmull-Rom (alpha 0.5); open ends mirror their neighbour.
auto smoothSegment(const CurveKnot* knots, std::uint32_t count, std::uint32_t s, bool closed) noexcept -> std::pair<V, V> {
    const auto position = [&](std::int64_t k) { return vec(knots[(k % count + count) % count].position); };
    const auto a = position(s), b = position(std::int64_t{s} + 1);
    const auto prev = closed || s > 0 ? position(std::int64_t{s} - 1) : sub(mul(a, 2), b);
    const auto next = closed || s + 2 < count ? position(std::int64_t{s} + 2) : sub(mul(b, 2), a);
    const auto d12 = std::sqrt(length(sub(b, a)));
    if (d12 < 1e-9) return {a, b};
    auto d01 = std::sqrt(length(sub(a, prev))), d23 = std::sqrt(length(sub(next, b)));
    if (d01 < 1e-9) d01 = d12;
    if (d23 < 1e-9) d23 = d12;
    const auto m1 = mul(add(sub(mul(sub(a, prev), 1 / d01), mul(sub(b, prev), 1 / (d01 + d12))), mul(sub(b, a), 1 / d12)), d12);
    const auto m2 = mul(add(sub(mul(sub(b, a), 1 / d12), mul(sub(next, a), 1 / (d12 + d23))), mul(sub(next, b), 1 / d23)), d12);
    return {add(a, mul(m1, 1.0 / 3)), sub(b, mul(m2, 1.0 / 3))};
}
} // namespace point_set_curve_detail
using namespace point_set_curve_detail;

auto smoothHandles(CurveKnot* knots, std::uint32_t count, bool closed) noexcept -> Result {
    if (!knots || count < 2 || count > kLbMaxCurveKnots) return Result::InvalidArgument;
    for (auto k = 0u; k < count; ++k)
        for (const auto value : knots[k].position) if (!std::isfinite(value)) return Result::NonFinite;
    for (auto s = 0u; s < (closed ? count : count - 1); ++s) {
        auto& from = knots[s];
        auto& to = knots[(s + 1) % count];
        const auto [p1, p2] = smoothSegment(knots, count, s, closed);
        const auto leave = sub(p1, vec(from.position)), arrive = sub(p2, vec(to.position));
        for (auto lane = 0u; lane < 3; ++lane) {
            from.leave[lane] = static_cast<float>(leave[lane]);
            to.arrive[lane] = static_cast<float>(arrive[lane]);
        }
    }
    return Result::Ok;
}

auto PointSet::configureCurve(const CurveKnot* knots, std::uint32_t count, CurveType type, bool closed) noexcept -> Result {
    if (!knots || count < 2 || count > kLbMaxCurveKnots ||
        (type != CurveType::Bezier && type != CurveType::CatmullRom))
        return Result::InvalidArgument;
    for (auto k = 0u; k < count; ++k) {
        const auto* f = &knots[k].position[0];
        for (auto i = 0u; i < 16; ++i) if (!std::isfinite(f[i])) return Result::NonFinite;
    }
    try {
        auto data = std::make_shared<CurveData>();
        data->type = type;
        data->closed = closed;
        const auto segments = closed ? count : count - 1;
        auto position = [&](std::int64_t k) { return vec(knots[(k % count + count) % count].position); };
        data->controls.resize(segments);
        for (auto s = 0u; s < segments; ++s) {
            const auto a = position(s), b = position(s + 1);
            V p1, p2;
            if (type == CurveType::Bezier) {
                p1 = add(a, vec(knots[s].leave));
                p2 = add(b, vec(knots[(s + 1) % count].arrive));
            } else {
                std::tie(p1, p2) = smoothSegment(knots, count, s, closed);
            }
            auto& c = data->controls[s];
            for (auto lane = 0u; lane < 3; ++lane) {
                c[lane] = a[lane]; c[3 + lane] = p1[lane]; c[6 + lane] = p2[lane]; c[9 + lane] = b[lane];
            }
        }
        // Arc length: a dense polyline a segment, inverted at kLbCurveSteps equal lengths.
        auto candidate = std::make_shared<Geometry>();
        data->steps.resize(std::size_t{segments} * kStepFloats);
        std::vector<double> run(kLengthSamples + 1);
        for (auto s = 0u; s < segments; ++s) {
            const auto& c = data->controls[s];
            auto previous = point(c, 0);
            run[0] = 0;
            for (auto k = 1u; k <= kLengthSamples; ++k) {
                const auto p = point(c, double(k) / kLengthSamples);
                run[k] = run[k - 1] + length(sub(p, previous));
                previous = p;
            }
            const auto segmentLength = run[kLengthSamples];
            if (!std::isfinite(segmentLength)) return Result::NonFinite;
            auto* step = data->steps.data() + std::size_t{s} * kStepFloats;
            for (auto j = 0u; j <= kLbCurveSteps; ++j) {
                auto t = double(j) / kLbCurveSteps;
                if (segmentLength > 1e-12 && j > 0 && j < kLbCurveSteps) {
                    const auto target = segmentLength * j / kLbCurveSteps;
                    const auto k = static_cast<std::uint32_t>(std::upper_bound(run.begin(), run.end(), target) - run.begin()) - 1;
                    const auto span = run[k + 1] - run[k];
                    t = (k + (span > 0 ? (target - run[k]) / span : 0)) / kLengthSamples;
                }
                step[j * 4] = static_cast<float>(t);
            }
            candidate->area += segmentLength;
            candidate->areaEnd.push_back(candidate->area);
            candidate->triangles.push_back({s, (s + 1) % count, (s + 1) % count});
        }
        // Frames: transport the effect's up along every step end, segment after segment.
        const auto& first = data->controls[0];
        auto t0 = tangent(first, 0);
        auto normal = perpendicular(V{0, 1, 0}, t0);
        const auto start = normal;
        auto p0 = point(first, 0);
        for (auto s = 0u; s < segments; ++s) {
            auto* step = data->steps.data() + std::size_t{s} * kStepFloats;
            for (auto j = 0u; j <= kLbCurveSteps; ++j) {
                const auto t = double(step[j * 4]);
                const auto p = point(data->controls[s], t);
                const auto t1 = tangent(data->controls[s], t);
                normal = transport(normal, p0, t0, p, t1);
                p0 = p; t0 = t1;
                for (auto lane = 0u; lane < 3; ++lane) step[j * 4 + 1 + lane] = static_cast<float>(normal[lane]);
            }
        }
        if (closed) {
            const auto t = tangent(first, 0);
            if (dot(t0, t) < 1 - 1e-9) normal = transport(normal, p0, t0, p0, t); // the curve closes with a corner
            data->twist = signedAngle(normal, start, t);
        }
        // Knot rolls: the angle from the (twist-corrected) transported normal to the knot's up, plus its roll.
        data->upRoll.resize(count);
        data->knotRoll.resize(count);
        data->scale.resize(std::size_t{count} * 3);
        const auto total = candidate->area;
        for (auto k = 0u; k < count; ++k) {
            const auto last = !closed && k == count - 1;
            const auto s = last ? segments - 1 : k;
            const auto* step = data->steps.data() + std::size_t{s} * kStepFloats + (last ? kLbCurveSteps * 4 : 0);
            const auto t = tangent(data->controls[s], step[0]);
            const auto along = (last ? candidate->area : (s ? candidate->areaEnd[s - 1] : 0.0));
            const auto n = rotate(perpendicular(V{step[1], step[2], step[3]}, t), t,
                total > 0 ? data->twist * along / total : 0.0);
            const auto up = vec(knots[k].up);
            data->upRoll[k] = length(up) > 1e-12 && length(sub(up, mul(t, dot(up, t)))) > 1e-9
                ? signedAngle(n, perpendicular(up, t), t) : 0.0;
            data->knotRoll[k] = knots[k].roll;
            for (auto lane = 0u; lane < 3; ++lane) data->scale[std::size_t{k} * 3 + lane] = knots[k].scale[lane];
        }
        // Point columns describe the knots: position, frame normal and tangent, global u in UV0.x, white.
        candidate->points = count;
        candidate->columns.resize(static_cast<std::size_t>(Attribute::BuiltInCount));
        for (auto column = 0u; column < candidate->columns.size(); ++column) {
            candidate->columns[column].width = builtInWidth(static_cast<Attribute>(column));
            candidate->columns[column].values.assign(std::size_t{candidate->columns[column].width} * count, 0.0f);
        }
        candidate->curve = data;
        // The knot columns read frames, so the geometry goes in first; nothing below can fail.
        auto& columns = candidate->columns;
        geometry_ = candidate;
        pose_.reset();
        morphWeights_.reset();
        weights_.reset();
        colors_.reset();
        normals_.reset();
        user_.reset();
        strips_.reset();
        parts_.reset();
        for (auto k = 0u; k < count; ++k) {
            CurveFrame frame;
            const auto last = !closed && k == count - 1;
            curveFrame(Location{0, Domain::Primitive, last ? segments - 1 : k, last ? 1.0f : 0.0f, 0}, frame);
            for (auto lane = 0u; lane < 3; ++lane) {
                columns[0].values[k * 3 + lane] = knots[k].position[lane];
                columns[1].values[k * 3 + lane] = static_cast<float>(frame.normal[lane]);
                columns[2].values[k * 4 + lane] = static_cast<float>(frame.tangent[lane]);
            }
            columns[2].values[k * 4 + 3] = 1;
            columns[3].values[k * 2] = static_cast<float>(frame.curveU);
            std::fill_n(columns[5].values.begin() + k * 4, 4, 1.0f);
        }
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto PointSet::curveLocation(std::uint32_t set, double u, Location& output, std::uint32_t strip) const noexcept -> Result {
    const auto& g = *geometry_;
    if (!g.curve) return Result::InvalidArgument;
    if (!std::isfinite(u)) return Result::NonFinite;
    const auto part = partOf(*g.curve, g.areaEnd, g.points, strip);
    if (part.segments == 0) {
        output = Location{set, Domain::Primitive, static_cast<std::uint32_t>(g.areaEnd.size()), 0, 0};
        return Result::Ok;
    }
    u = part.closed ? u - std::floor(u) : std::clamp(u, 0.0, 1.0);
    const auto target = part.before + u * part.length;
    const auto from = g.areaEnd.begin() + part.segment, to = from + part.segments;
    auto segment = static_cast<std::uint32_t>(std::upper_bound(from, to, target) - g.areaEnd.begin());
    segment = std::min(segment, part.segment + part.segments - 1);
    const auto begin = segment ? g.areaEnd[segment - 1] : 0.0, span = g.areaEnd[segment] - begin;
    output = Location{set, Domain::Primitive, segment,
        static_cast<float>(span > 0 ? std::clamp((target - begin) / span, 0.0, 1.0) : 0.0), 0};
    return Result::Ok;
}

auto PointSet::curveFrame(const Location& location, CurveFrame& output) const noexcept -> Result {
    const auto& g = *geometry_;
    if (!g.curve) return Result::InvalidArgument;
    const auto& curve = *g.curve;
    const auto segments = static_cast<std::uint32_t>(curve.controls.size());
    auto segment = location.index;
    double u = location.u;
    if (location.domain == Domain::Point) {
        // A knot: the start of its segment, or the end of the last one on an open curve.
        if (segment >= g.points) { output = CurveFrame{}; return Result::Ok; }
        const auto part = partOf(curve, g.areaEnd, g.points, stripOf(curve, segment, &CurveStrip::knot));
        segment = part.segment + (segment - part.knot);
        const auto end = part.segment + part.segments;
        if (segment >= end) { segment = end - 1; u = 1; } else u = 0;
    } else if (segment >= segments) { output = CurveFrame{}; return Result::Ok; }
    if (!std::isfinite(u)) return Result::NonFinite;
    u = std::clamp(u, 0.0, 1.0);
    const auto* step = curve.steps.data() + std::size_t{segment} * kStepFloats;
    const auto x = u * kLbCurveSteps;
    const auto j = std::min(static_cast<std::uint32_t>(x), kLbCurveSteps - 1);
    const auto f = x - j;
    const auto t = step[j * 4] + (double(step[j * 4 + 4]) - step[j * 4]) * f;
    const auto& c = curve.controls[segment];
    const auto position = point(c, t);
    const auto tan = tangent(c, t);
    V n{};
    for (auto lane = 0u; lane < 3; ++lane)
        n[lane] = step[j * 4 + 1 + lane] + (double(step[j * 4 + 5 + lane]) - step[j * 4 + 1 + lane]) * f;
    n = perpendicular(n, tan);
    const auto begin = segment ? g.areaEnd[segment - 1] : 0.0;
    const auto part = partOf(curve, g.areaEnd, g.points, stripOf(curve, segment, &CurveStrip::segment));
    const auto along = begin - part.before + (g.areaEnd[segment] - begin) * u;
    const auto place = segment - part.segment;
    const auto a = part.knot + place, b = part.knot + (place + 1) % part.knots;
    const auto upDelta = std::remainder(curve.upRoll[b] - curve.upRoll[a], 2 * kPi);
    const auto roll = curve.upRoll[a] + upDelta * u + curve.knotRoll[a] + (curve.knotRoll[b] - curve.knotRoll[a]) * u;
    n = rotate(n, tan, roll + (part.length > 0 ? part.twist * along / part.length : 0.0));
    const auto binormal = cross(tan, n);
    for (auto lane = 0u; lane < 3; ++lane) {
        output.position[lane] = position[lane];
        output.tangent[lane] = tan[lane];
        output.normal[lane] = n[lane];
        output.binormal[lane] = binormal[lane];
        output.scale[lane] = curve.scale[a * 3 + lane] + (curve.scale[b * 3 + lane] - curve.scale[a * 3 + lane]) * u;
    }
    output.roll = roll;
    output.length = along;
    output.curveU = part.length > 0 ? along / part.length : 0.0;
    return Result::Ok;
}
}

namespace liberafx::point_set {
// GPU words of a curve set (PointSet.lsl LiberaPointSetCurve*): word 21 = type | closed << 8; word 22 = the segment
// table, kLbCurveSegmentFloats a segment: running length at its end, P0-P3 (12), then kLbCurveSteps + 1 step ends of
// (t, transported normal); word 23 = the knot table: twist, total length, then 5 floats a knot (up roll, roll, scale).
// Bit 9 of word 21 (#116): the set has strips. Their count follows the last knot, then 4 words a strip and once more for the
// end: first knot, first segment, closed, twist (float). The length of a strip is the difference of two running lengths.
void PointSet::appendGpuCurve(std::vector<std::uint32_t>& out, std::uint32_t block, std::uint32_t* header) const {
    auto push = [&](double value) {
        const auto f = static_cast<float>(value);
        std::uint32_t word;
        std::memcpy(&word, &f, 4);
        out.push_back(word);
    };
    const auto& g = *geometry_;
    const auto& curve = *g.curve;
    header[21] = static_cast<std::uint32_t>(curve.type) | (curve.closed ? 1u << 8 : 0u);
    header[22] = static_cast<std::uint32_t>(out.size() - block);
    for (auto s = std::size_t{}; s < curve.controls.size(); ++s) {
        push(g.areaEnd[s]);
        for (const auto c : curve.controls[s]) push(c);
        for (auto i = 0u; i < kStepFloats; ++i) push(curve.steps[s * kStepFloats + i]);
    }
    header[23] = static_cast<std::uint32_t>(out.size() - block);
    push(curve.twist);
    push(g.area);
    for (auto k = std::size_t{}; k < g.points; ++k) {
        push(curve.upRoll[k]);
        push(curve.knotRoll[k]);
        for (auto lane = 0u; lane < 3; ++lane) push(curve.scale[k * 3 + lane]);
    }
    if (curve.strips.empty()) return;
    header[21] |= 1u << 9;
    out.push_back(static_cast<std::uint32_t>(curve.strips.size() - 1));
    for (const auto& strip : curve.strips) {
        out.push_back(strip.knot);
        out.push_back(strip.segment);
        out.push_back(strip.closed ? 1u : 0u);
        push(strip.twist);
    }
}
}

namespace liberafx::point_set {
auto curveAttributeWidth(std::uint32_t attribute) noexcept -> std::uint32_t {
    return attribute == static_cast<std::uint32_t>(CurveAttribute::Binormal) ||
        attribute == static_cast<std::uint32_t>(CurveAttribute::Scale) ? 3u : 0u;
}

auto PointSet::readCurve(const Location& location, std::uint32_t attribute, double* output) const noexcept -> Result {
    const auto width = curveAttributeWidth(attribute);
    if (width == 0) return Result::InvalidArgument;
    if (!geometry_->curve) {
        // Other sets: binormal = normal x tangent.xyz * tangent.w, scale 1.
        if (attribute == static_cast<std::uint32_t>(CurveAttribute::Scale)) {
            std::fill_n(output, 3, 1.0);
            return Result::Ok;
        }
        double normal[4] = {}, tangent[4] = {};
        if (const auto result = read(location, static_cast<std::uint32_t>(Attribute::Normal), normal); result != Result::Ok) return result;
        if (const auto result = read(location, static_cast<std::uint32_t>(Attribute::Tangent), tangent); result != Result::Ok) return result;
        output[0] = (normal[1] * tangent[2] - normal[2] * tangent[1]) * tangent[3];
        output[1] = (normal[2] * tangent[0] - normal[0] * tangent[2]) * tangent[3];
        output[2] = (normal[0] * tangent[1] - normal[1] * tangent[0]) * tangent[3];
        return Result::Ok;
    }
    // A location past the end reads zeros, as read() does; a knot reads its segment's start.
    if (location.index >= count(location.domain)) {
        std::fill_n(output, width, 0.0);
        return Result::Ok;
    }
    if (!std::isfinite(location.u)) return Result::NonFinite;
    CurveFrame frame;
    if (const auto result = curveFrame(location, frame); result != Result::Ok) return result;
    std::copy_n(attribute == static_cast<std::uint32_t>(CurveAttribute::Binormal) ? frame.binormal : frame.scale, 3, output);
    return Result::Ok;
}
}

namespace liberafx::point_set {
auto PointSet::curveClosed(std::uint32_t strip) const noexcept -> bool {
    return geometry_->curve && partOf(*geometry_->curve, geometry_->areaEnd, geometry_->points, strip).closed;
}

auto PointSet::curveLength(std::uint32_t strip) const noexcept -> double {
    return geometry_->curve ? partOf(*geometry_->curve, geometry_->areaEnd, geometry_->points, strip).length : 0.0;
}

auto PointSet::curveKnots(std::uint32_t strip) const noexcept -> std::uint32_t {
    return geometry_->curve ? partOf(*geometry_->curve, geometry_->areaEnd, geometry_->points, strip).knots : 0;
}

auto PointSet::curveControls(std::uint32_t strip, std::uint32_t segment, double (&output)[12]) const noexcept -> bool {
    if (!geometry_->curve) return false;
    const auto part = partOf(*geometry_->curve, geometry_->areaEnd, geometry_->points, strip);
    if (segment >= part.segments) return false;
    std::copy_n(geometry_->curve->controls[part.segment + segment].data(), 12, output);
    return true;
}

auto PointSet::curveCorner(std::uint32_t strip, std::uint32_t knot, CurveCorner& output) const noexcept -> bool {
    if (!geometry_->curve) return false;
    const auto& curve = *geometry_->curve;
    const auto& ends = geometry_->areaEnd;
    const auto part = partOf(curve, ends, geometry_->points, strip);
    if (knot >= part.segments || (knot == 0 && !part.closed)) return false;
    const auto hasLength = [&](std::uint32_t segment) { return ends[segment] - (segment ? ends[segment - 1] : 0.0) > 1e-9; };
    const auto leave = part.segment + knot;
    auto arrive = part.segment + (knot ? knot : part.segments) - 1;
    while (!hasLength(arrive) && arrive > part.segment) --arrive; // knots at one place are one corner, the last of them
    if (!hasLength(leave) || !hasLength(arrive)) return false;
    output.u = part.length > 0 && knot ? (ends[leave - 1] - part.before) / part.length : 0;
    output.arrive = Location{0, Domain::Primitive, arrive, 1, 0};
    output.leave = Location{0, Domain::Primitive, leave, 0, 0};
    output.cosine = dot(tangent(curve.controls[arrive], 1), tangent(curve.controls[leave], 0));
    return true;
}

auto CurveParts::Column::at(std::uint32_t part, double x, double y) const noexcept -> std::array<float, 4>
{
    const auto& v = values[part];
    return place ? std::array{static_cast<float>(std::clamp((x - v[0]) * v[2], 0.0, 1.0)), static_cast<float>(std::clamp((y - v[1]) * v[3], 0.0, 1.0)), 0.0f, 0.0f} : v;
}

auto PointSet::setCurveParts(CurveParts parts) noexcept -> Result
{
    const auto& first = parts.first;
    if (!curve() || first.size() < 2 || first.front() != 0 || first.back() != stripCount() ||
        std::adjacent_find(first.begin(), first.end(), std::greater_equal<>{}) != first.end())
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto columns = std::vector<std::vector<float>>{};
        for (const auto& column : parts.columns)
        {
            if (column.column >= kLbMaxUserColumns || column.values.size() != parts.count() ||
                (column.column < columns.size() && !columns[column.column].empty()))
            {
                return Result::InvalidArgument;
            }
            columns.resize(std::max<std::size_t>(columns.size(), column.column + 1));
            auto& values = columns[column.column];
            values.reserve(std::size_t{geometry_->points} * 4);
            auto part = 0u;
            for (auto knot = 0u; knot < geometry_->points; ++knot)
            {
                while (strip(knot) >= first[part + 1])
                {
                    ++part;
                }
                const auto* position = geometry_->columns[0].values.data() + std::size_t{knot} * 3;
                const auto value = column.at(part, position[0], position[1]);
                values.insert(values.end(), value.begin(), value.end());
            }
        }
        auto held = std::make_shared<const CurveParts>(std::move(parts));
        if (!columns.empty())
        {
            if (const auto status = setUserColumns(std::move(columns)); status != Result::Ok)
            {
                return status;
            }
        }
        parts_ = std::move(held);
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

auto PointSet::configureCurves(const CurveKnot* knots, const std::uint32_t* counts, const std::uint8_t* closed, std::uint32_t strips,
    CurveType type) noexcept -> Result {
    if (!counts || !closed || strips == 0 || strips > kLbMaxStrips) return Result::InvalidArgument;
    auto total = std::uint64_t{};
    for (auto strip = 0u; strip < strips; ++strip) {
        if (counts[strip] == 1) return Result::InvalidArgument;
        total += counts[strip];
    }
    if (total > kLbMaxCurveKnots || (total && !knots)) return Result::InvalidArgument;
    if (strips == 1 && total) return configureCurve(knots, counts[0], type, closed[0] != 0);
    try {
        // Each strip is built as a set of its own and joined: the numbers inside it are those of that curve alone.
        auto data = std::make_shared<CurveData>();
        auto candidate = std::make_shared<Geometry>();
        auto table = std::make_shared<Strips>();
        data->type = type;
        data->closed = closed[0] != 0;
        candidate->columns.resize(static_cast<std::size_t>(Attribute::BuiltInCount));
        for (auto column = 0u; column < candidate->columns.size(); ++column)
            candidate->columns[column].width = builtInWidth(static_cast<Attribute>(column));
        const auto join = [](auto& to, const auto& from) { to.insert(to.end(), from.begin(), from.end()); };
        for (auto strip = 0u; strip < strips; ++strip) {
            const auto first = candidate->points;
            auto entry = CurveStrip{first, static_cast<std::uint32_t>(data->controls.size()), closed[strip] != 0, 0};
            table->first.push_back(first);
            table->closed.push_back(closed[strip] != 0 ? 1 : 0);
            if (counts[strip]) {
                auto alone = PointSet{};
                if (const auto status = alone.configureCurve(knots + first, counts[strip], type, closed[strip] != 0); status != Result::Ok)
                    return status;
                const auto& g = *alone.geometry_;
                const auto& c = *g.curve;
                entry.twist = c.twist;
                join(data->controls, c.controls);
                join(data->steps, c.steps);
                join(data->upRoll, c.upRoll);
                join(data->knotRoll, c.knotRoll);
                join(data->scale, c.scale);
                for (const auto end : g.areaEnd) candidate->areaEnd.push_back(candidate->area + end);
                for (const auto& segment : g.triangles)
                    candidate->triangles.push_back({segment[0] + first, segment[1] + first, segment[2] + first});
                for (auto column = std::size_t{}; column < g.columns.size(); ++column)
                    join(candidate->columns[column].values, g.columns[column].values);
                candidate->area += g.area;
                candidate->points += g.points;
            }
            data->strips.push_back(entry);
        }
        data->strips.push_back({candidate->points, static_cast<std::uint32_t>(data->controls.size()), false, 0});
        table->first.push_back(candidate->points);
        candidate->curve = std::move(data);
        geometry_ = std::move(candidate);
        pose_.reset();
        morphWeights_.reset();
        weights_.reset();
        colors_.reset();
        normals_.reset();
        user_.reset();
        strips_ = std::move(table);
        parts_.reset();
        ++revision_;
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}
}
