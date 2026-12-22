#include "liberafx/engine/PointSets/LbPointSet.h"
#include "../TestCheck.h"
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

// Curve Point Sets (#105, docs/design/spline-point-sets.md).
using namespace liberafx;
using namespace liberafx::point_set;

namespace {
auto knot(float x, float y, float z) {
    auto k = CurveKnot{};
    k.position[0] = x; k.position[1] = y; k.position[2] = z;
    k.scale[0] = k.scale[1] = k.scale[2] = 1;
    return k;
}
auto near(double a, double b, double tolerance = 1e-4) { return std::abs(a - b) < tolerance; }
auto frameAt(const PointSet& set, double u) {
    auto location = Location{};
    LIBERAFX_CHECK(set.curveLocation(0, u, location) == Result::Ok);
    auto frame = CurveFrame{};
    LIBERAFX_CHECK(set.curveFrame(location, frame) == Result::Ok);
    return frame;
}
auto dot3(const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
}

int main() {
    // A straight Bezier with uneven handles: u is by length, not by the Bezier parameter.
    auto line = std::vector<CurveKnot>{knot(0, 0, 0), knot(10, 0, 0)};
    line[0].leave[0] = 9; line[1].arrive[0] = -1;
    auto set = PointSet{};
    LIBERAFX_CHECK(set.configureCurve(line.data(), 2, CurveType::Bezier, false) == Result::Ok);
    LIBERAFX_CHECK(set.curve() && set.count(Domain::Point) == 2 && set.count(Domain::Primitive) == 1 && near(set.area(), 10, 1e-3));
    for (const auto u : {0.0, .25, .5, .75, 1.0}) {
        const auto frame = frameAt(set, u);
        LIBERAFX_CHECK(near(frame.position[0], 10 * u, .02) && near(frame.position[1], 0) && near(frame.position[2], 0));
        LIBERAFX_CHECK(near(frame.tangent[0], 1) && near(frame.normal[1], 1) && near(frame.binormal[2], 1));
        LIBERAFX_CHECK(near(frame.length, 10 * u, .02) && near(frame.curveU, u, 2e-3) && frame.scale[0] == 1);
    }
    // Reads through the generic path: Position, Tangent (w 1), UV0 = (global u, segment u), Color from the knots.
    auto location = Location{};
    LIBERAFX_CHECK(set.curveLocation(3, .5, location) == Result::Ok && location.set == 3 && location.domain == Domain::Primitive);
    double value[4] = {};
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(Attribute::Position), value) == Result::Ok && near(value[0], 5, .02));
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(Attribute::Tangent), value) == Result::Ok && near(value[0], 1) && value[3] == 1);
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(Attribute::UV0), value) == Result::Ok && near(value[0], .5, 2e-3));
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(Attribute::Color), value) == Result::Ok && value[0] == 1 && value[3] == 1);
    // Columns 6 and 7 (CurveAttribute): Binormal = tangent x normal, Scale from the knots; knots read their frame too.
    LIBERAFX_CHECK(set.width(static_cast<std::uint32_t>(CurveAttribute::Binormal)) == 3 && set.width(static_cast<std::uint32_t>(CurveAttribute::Scale)) == 3);
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(CurveAttribute::Binormal), value) == Result::Ok && near(value[2], 1));
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(CurveAttribute::Scale), value) == Result::Ok && value[0] == 1 && value[2] == 1);
    LIBERAFX_CHECK(set.read(Location{0, Domain::Point, 1, 0, 0}, static_cast<std::uint32_t>(CurveAttribute::Binormal), value) == Result::Ok && near(value[2], 1));
    // Column 8 (CurveAttribute::End) is the first user column since #107; the bone columns follow them (#101) and
    // past those is invalid.
    LIBERAFX_CHECK(set.read(location, liberafx::point_set::kLbBoneWeightsAttribute + 1, value) == Result::InvalidArgument);
    LIBERAFX_CHECK(!set.curveClosed());
    // Knots read as points; an open curve clamps u, sampling picks u along the segment.
    LIBERAFX_CHECK(set.read(Location{0, Domain::Point, 1, 0, 0}, 0, value) == Result::Ok && value[0] == 10);
    LIBERAFX_CHECK(near(frameAt(set, 2).position[0], 10, 1e-3) && near(frameAt(set, -1).position[0], 0));
    LIBERAFX_CHECK(set.sample(0, Domain::Primitive, -1, .3, .4, .5, location) == Result::Ok && location.u == .4f);

    // Up and roll: an up of +Z turns the normal to +Z; a roll of pi/2 turns +Y about +X into +Z as well.
    line[0].up[2] = line[1].up[2] = 1;
    LIBERAFX_CHECK(set.configureCurve(line.data(), 2, CurveType::Bezier, false) == Result::Ok);
    LIBERAFX_CHECK(near(frameAt(set, .5).normal[2], 1) && near(frameAt(set, .5).binormal[1], -1));
    line[0].up[2] = line[1].up[2] = 0;
    line[0].roll = line[1].roll = 1.5707963f;
    LIBERAFX_CHECK(set.configureCurve(line.data(), 2, CurveType::Bezier, false) == Result::Ok);
    LIBERAFX_CHECK(near(frameAt(set, .3).normal[2], 1) && near(frameAt(set, .3).roll, 1.5707963));
    line[1].roll = 0; // rolls blend along u
    LIBERAFX_CHECK(set.configureCurve(line.data(), 2, CurveType::Bezier, false) == Result::Ok && near(frameAt(set, .5).roll, .785398, 1e-3));
    line[0].roll = 0;
    line[1].scale[0] = 3; // scale too
    LIBERAFX_CHECK(set.configureCurve(line.data(), 2, CurveType::Bezier, false) == Result::Ok && near(frameAt(set, .5).scale[0], 2, 1e-2));

    // Catmull-Rom passes through every knot; a closed square loop comes back to its start with the same frame.
    auto square = std::vector<CurveKnot>{knot(0, 0, 0), knot(4, 0, 0), knot(4, 0, 4), knot(0, 0, 4)};
    LIBERAFX_CHECK(set.configureCurve(square.data(), 4, CurveType::CatmullRom, true) == Result::Ok);
    LIBERAFX_CHECK(set.count(Domain::Primitive) == 4);
    for (auto k = 0u; k < 4; ++k) {
        auto frame = CurveFrame{};
        LIBERAFX_CHECK(set.curveFrame(Location{0, Domain::Point, k, 0, 0}, frame) == Result::Ok);
        LIBERAFX_CHECK(near(frame.position[0], square[k].position[0]) && near(frame.position[2], square[k].position[2]));
    }
    const auto start = frameAt(set, 0), end = frameAt(set, 1 - 1e-9);
    LIBERAFX_CHECK(dot3(start.normal, end.normal) > .999 && dot3(start.tangent, end.tangent) > .999);
    LIBERAFX_CHECK(near(frameAt(set, 1.25).position[0], frameAt(set, .25).position[0], 1e-6)); // closed wraps

    // A helix: the frame stays orthonormal and turns smoothly (no flips).
    auto helix = std::vector<CurveKnot>{};
    for (auto i = 0; i < 24; ++i)
        helix.push_back(knot(static_cast<float>(3 * std::cos(i * .5)), static_cast<float>(i * .4), static_cast<float>(3 * std::sin(i * .5))));
    LIBERAFX_CHECK(set.configureCurve(helix.data(), 24, CurveType::CatmullRom, false) == Result::Ok);
    auto previous = frameAt(set, 0);
    for (auto i = 1; i <= 2000; ++i) {
        const auto frame = frameAt(set, i / 2000.0);
        LIBERAFX_CHECK(near(dot3(frame.tangent, frame.normal), 0, 1e-6) && near(dot3(frame.normal, frame.normal), 1, 1e-6));
        LIBERAFX_CHECK(dot3(frame.normal, previous.normal) > .98);
        previous = frame;
    }

    // Validation: too few knots, a non-finite value, wrong set kind; failure keeps the previous curve.
    const auto before = set.revision();
    LIBERAFX_CHECK(set.configureCurve(helix.data(), 1, CurveType::Bezier, false) == Result::InvalidArgument);
    helix[3].position[1] = std::numeric_limits<float>::quiet_NaN();
    LIBERAFX_CHECK(set.configureCurve(helix.data(), 24, CurveType::Bezier, false) == Result::NonFinite);
    LIBERAFX_CHECK(set.revision() == before && set.curve());
    LIBERAFX_CHECK(set.curveLocation(0, std::numeric_limits<double>::infinity(), location) == Result::NonFinite);
    auto plain = PointSet{};
    LIBERAFX_CHECK(plain.curveLocation(0, .5, location) == Result::InvalidArgument);
    // Skin and morphs are not for curves. The GPU block keeps the lines bit and adds the curve words (PointSet.lsl).
    const std::uint16_t bones[8] = {};
    const float weights[8] = {1, 0, 0, 0, 1, 0, 0, 0};
    LIBERAFX_CHECK(set.configureCurve(line.data(), 2, CurveType::Bezier, false) == Result::Ok);
    LIBERAFX_CHECK(set.setSkin(bones, weights, 1) == Result::InvalidArgument);
    auto words = std::vector<std::uint32_t>{};
    const PointSet* sets[] = {&set};
    const auto block = packGpu(sets, 1, words);
    const auto header = block + 1;
    LIBERAFX_CHECK(words[header + 11] == (1u | 8u) && words[header + 1] == 1 && words[header + 21] == 0);
    auto f = [&](std::uint32_t index) { float value; std::memcpy(&value, &words[index], 4); return value; };
    const auto segment = block + words[header + 22], knots = block + words[header + 23];
    // A segment: running length, P0..P3, then (t, normal) at 33 step ends; knots: twist, total, 5 floats a knot
    // (knot 1 has scale.x 3 from above).
    LIBERAFX_CHECK(knots - segment == kLbCurveSegmentFloats && near(f(segment), f(knots + 1), 1e-6));
    LIBERAFX_CHECK(f(segment + 13) == 0 && near(f(segment + 13 + kLbCurveSteps * 4), 1, 1e-6));
    LIBERAFX_CHECK(near(f(knots + 2 + 5 + 2), 3, 1e-6) && words.size() == knots + 2 + 2 * 5);
    return 0;
}
