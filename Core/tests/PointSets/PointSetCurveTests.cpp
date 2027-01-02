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

// #429: at a knot where the curve turns at once the frame turns with it by the smallest turn. In the plane of the bend that
// keeps the binormal, whatever the angle; a tangent that differs by rounding alone changes nothing.
void frameTurnsAtACorner()
{
    for (const auto angle : {1e-6, .1, 1.5707963, 3.0})
    {
        const auto x = static_cast<float>(4 * std::cos(angle)), y = static_cast<float>(4 * std::sin(angle));
        const CurveKnot knots[] = {knot(0, 0, 0), knot(4, 0, 0), knot(4 + x, y, 0)};
        auto set = PointSet{};
        LIBERAFX_CHECK(set.configureCurve(knots, 3, CurveType::Bezier, false) == Result::Ok);
        const auto before = frameAt(set, .25), after = frameAt(set, .75);
        LIBERAFX_CHECK(near(before.binormal[2], 1) && near(after.binormal[2], 1));
        LIBERAFX_CHECK(near(after.normal[0], -std::sin(angle)) && near(after.normal[1], std::cos(angle)));
    }
    const CurveKnot back[] = {knot(0, 0, 0), knot(4, 0, 0), knot(1, 0, 0)}; // straight back every turn is as small: the normal stays
    auto set = PointSet{};
    LIBERAFX_CHECK(set.configureCurve(back, 3, CurveType::Bezier, false) == Result::Ok && near(frameAt(set, .9).normal[1], 1));
}

// #116: a ring, nothing, an open curve and a second ring in one set read as sets of one curve each.
void strips()
{
    auto knots = std::vector<CurveKnot>{};
    for (auto i = 0; i < 5; ++i) knots.push_back(knot(static_cast<float>(std::cos(i * 1.2566)), static_cast<float>(std::sin(i * 1.2566)), i * .1f));
    for (auto i = 0; i < 3; ++i) knots.push_back(knot(5.0f + i, i * i * .5f, static_cast<float>(-i)));
    for (auto i = 0; i < 4; ++i) knots.push_back(knot(static_cast<float>(9 + 2 * std::cos(i * 1.5708)), .3f * i, static_cast<float>(2 * std::sin(i * 1.5708))));
    knots[6].roll = .7f;
    knots[9].up[2] = 1;
    knots[10].scale[1] = 4;
    const std::uint32_t counts[] = {5, 0, 3, 4};
    const std::uint8_t closed[] = {1, 1, 0, 1};
    auto all = PointSet{};
    LIBERAFX_CHECK(all.configureCurves(knots.data(), counts, closed, 4, CurveType::CatmullRom) == Result::Ok);
    LIBERAFX_CHECK(all.curve() && all.stripCount() == 4 && all.count(Domain::Point) == 12 && all.count(Domain::Primitive) == 5 + 2 + 4);
    LIBERAFX_CHECK((all.strips()->first == std::vector<std::uint32_t>{0, 5, 5, 8, 12}));
    LIBERAFX_CHECK(all.strip(4) == 0 && all.strip(5) == 2 && all.strip(8) == 3 && all.strip(11) == 3 && all.strip(12) == 0);
    LIBERAFX_CHECK(all.curveClosed(0) && !all.curveClosed(2) && all.curveClosed(3) && !all.curveClosed(4));
    auto first = 0u, segments = 0u;
    auto length = 0.0;
    for (auto strip = 0u; strip < 4; ++strip) {
        auto location = Location{};
        if (counts[strip] == 0) { // empty: a location that reads zeros
            auto value = std::vector<double>(4, 7.0);
            LIBERAFX_CHECK(all.curveLength(strip) == 0 && all.curveLocation(0, .5, location, strip) == Result::Ok);
            LIBERAFX_CHECK(all.read(location, 0, value.data()) == Result::Ok && value[0] == 0 && value[1] == 0);
            continue;
        }
        auto one = PointSet{};
        LIBERAFX_CHECK(one.configureCurve(&knots[first], counts[strip], CurveType::CatmullRom, closed[strip] != 0) == Result::Ok);
        LIBERAFX_CHECK(one.stripCount() == 1 && one.strips() == nullptr && near(one.curveLength(), all.curveLength(strip), 1e-9));
        const auto same = [&](const Location& a, const Location& b) {
            auto x = CurveFrame{}, y = CurveFrame{};
            LIBERAFX_CHECK(all.curveFrame(a, x) == Result::Ok && one.curveFrame(b, y) == Result::Ok);
            for (auto lane = 0; lane < 3; ++lane)
                LIBERAFX_CHECK(near(x.position[lane], y.position[lane], 1e-6) && near(x.tangent[lane], y.tangent[lane], 1e-6) &&
                    near(x.normal[lane], y.normal[lane], 1e-6) && near(x.scale[lane], y.scale[lane], 1e-6));
            LIBERAFX_CHECK(near(x.length, y.length, 1e-6) && near(x.curveU, y.curveU, 1e-6) && near(x.roll, y.roll, 1e-6));
        };
        for (const auto u : {-.3, 0.0, .1, .25, .5, .77, 1.0, 1.4}) {
            auto alone = Location{};
            LIBERAFX_CHECK(all.curveLocation(0, u, location, strip) == Result::Ok && one.curveLocation(0, u, alone) == Result::Ok);
            LIBERAFX_CHECK(location.index == alone.index + segments && near(location.u, alone.u, 1e-5));
            same(location, alone);
        }
        for (auto k = 0u; k < counts[strip]; ++k) {
            same(Location{0, Domain::Point, first + k, 0, 0}, Location{0, Domain::Point, k, 0, 0});
            for (auto attribute = 0u; attribute < 6; ++attribute) {
                double x[4] = {}, y[4] = {};
                LIBERAFX_CHECK(all.read(Location{0, Domain::Point, first + k, 0, 0}, attribute, x) == Result::Ok &&
                    one.read(Location{0, Domain::Point, k, 0, 0}, attribute, y) == Result::Ok);
                for (auto lane = 0; lane < 4; ++lane) LIBERAFX_CHECK(near(x[lane], y[lane], 1e-6));
            }
        }
        first += counts[strip];
        segments += one.count(Domain::Primitive);
        length += one.area();
    }
    LIBERAFX_CHECK(near(all.area(), length, 1e-9));
    auto location = Location{};
    LIBERAFX_CHECK(all.curveLocation(0, .5, location, 4) == Result::Ok && location.index == all.count(Domain::Primitive)); // no such strip

    // The handles of smoothHandles make the same curves as Bezier; an open curve keeps the outer handles of its ends.
    auto handles = knots;
    handles[5].arrive[0] = handles[7].leave[0] = 3;
    LIBERAFX_CHECK(smoothHandles(handles.data(), 5, true) == Result::Ok && smoothHandles(&handles[5], 3, false) == Result::Ok &&
        smoothHandles(&handles[8], 4, true) == Result::Ok);
    LIBERAFX_CHECK(handles[5].arrive[0] == 3 && handles[7].leave[0] == 3 && handles[6].arrive[0] != 0 && handles[0].arrive[0] != 0);
    auto bezier = PointSet{};
    LIBERAFX_CHECK(bezier.configureCurves(handles.data(), counts, closed, 4, CurveType::Bezier) == Result::Ok);
    for (auto segment = 0u; segment < all.count(Domain::Primitive); ++segment)
        for (const auto u : {0.0f, .2f, .5f, .9f}) {
            auto x = CurveFrame{}, y = CurveFrame{};
            LIBERAFX_CHECK(all.curveFrame(Location{0, Domain::Primitive, segment, u, 0}, x) == Result::Ok &&
                bezier.curveFrame(Location{0, Domain::Primitive, segment, u, 0}, y) == Result::Ok);
            for (auto lane = 0; lane < 3; ++lane) LIBERAFX_CHECK(near(x.position[lane], y.position[lane], 1e-5) && near(x.tangent[lane], y.tangent[lane], 1e-5));
        }
    LIBERAFX_CHECK(smoothHandles(handles.data(), 1, false) == Result::InvalidArgument && smoothHandles(nullptr, 2, false) == Result::InvalidArgument);
    handles[2].position[1] = std::numeric_limits<float>::quiet_NaN();
    LIBERAFX_CHECK(smoothHandles(handles.data(), 5, true) == Result::NonFinite);

    // The table lies behind the knots, and only a set with strips has it.
    const PointSet* sets[] = {&all};
    auto words = std::vector<std::uint32_t>{};
    const auto block = packGpu(sets, 1, words);
    const auto table = block + words[block + 1 + 23] + 2 + 12 * 5;
    LIBERAFX_CHECK(words[block + 1 + 21] == (1u | 256u | 512u) && words[table] == 4 && words.size() == table + 1 + 5 * 4);
    LIBERAFX_CHECK(words[table + 1 + 2 * 4] == 5 && words[table + 2 + 2 * 4] == 5 && words[table + 3 + 2 * 4] == 0);
    LIBERAFX_CHECK(words[table + 1 + 4 * 4] == 12 && words[table + 2 + 4 * 4] == 11);

    // One strip is the plain curve, to the last word.
    auto plain = PointSet{}, single = PointSet{};
    LIBERAFX_CHECK(plain.configureCurve(knots.data(), 5, CurveType::CatmullRom, true) == Result::Ok);
    LIBERAFX_CHECK(single.configureCurves(knots.data(), counts, closed, 1, CurveType::CatmullRom) == Result::Ok && single.strips() == nullptr);
    auto a = std::vector<std::uint32_t>{}, b = std::vector<std::uint32_t>{};
    const PointSet* onePlain[] = {&plain};
    const PointSet* oneSingle[] = {&single};
    packGpu(onePlain, 1, a);
    packGpu(oneSingle, 1, b);
    LIBERAFX_CHECK(a == b);

    // A curve of one knot is refused, and the set stays; strips are part of what two sets share.
    const std::uint32_t lonely[] = {5, 1};
    LIBERAFX_CHECK(all.configureCurves(knots.data(), lonely, closed, 2, CurveType::CatmullRom) == Result::InvalidArgument && all.stripCount() == 4);
    LIBERAFX_CHECK(all.setStrips(Strips{{0, 12}, {0}}) == Result::InvalidArgument);
    auto copy = all;
    LIBERAFX_CHECK(copy.shares(all));
    LIBERAFX_CHECK(copy.configureCurve(knots.data(), 5, CurveType::CatmullRom, true) == Result::Ok && copy.stripCount() == 1 && !copy.shares(all));
}
}

int main() {
    frameTurnsAtACorner();
    strips();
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
    // 8 and 9 are the bones of a skin (#101), then the user columns (#107); past the numbers of those is invalid.
    LIBERAFX_CHECK(set.read(location, liberafx::point_set::kLbUserColumnBase + liberafx::point_set::kLbMaxUserColumns, value) == Result::InvalidArgument);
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
