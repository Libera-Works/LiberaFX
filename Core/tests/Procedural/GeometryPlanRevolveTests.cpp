// #192: a Sweep whose path is a profile that turns round +Y (SweepSection::Revolve): it is closed where the profile touches the
// axis, it faces outside, and the other steps take it as they take a shape.
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "../TestCheck.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

namespace revolve_tests {

using namespace liberafx::geometry_plan;
using liberafx::Result;
using liberafx::point_set::CurveKnot;
using liberafx::point_set::CurveType;
using liberafx::point_set::PointSet;
using Steps = std::vector<Step>;
static constexpr auto kLbWinding = 1.0; // the front side of a triangle

struct Point {
    double x = 0, y = 0, z = 0;
};
static auto operator-(Point a, Point b) -> Point { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static auto dot(Point a, Point b) -> double { return a.x * b.x + a.y * b.y + a.z * b.z; }
static auto length(Point a) -> double { return std::sqrt(dot(a, a)); }
static auto wide(Point a) -> double { return std::sqrt(a.x * a.x + a.z * a.z); }

static auto revolve(SweepPath path, SweepSection section = SweepSection::Revolve) -> Step
{
    auto out = Step{};
    out.operation = Operation::Sweep;
    out.sweep.path = path;
    out.sweep.section = section;
    out.sweep.values[0] = path == SweepPath::Flat ? 0.0f : 1.0f;
    std::fill_n(out.sweep.radiusCurve, kLbSweepCurveSamples, 1.0f);
    std::fill_n(out.sweep.twistCurve, kLbSweepCurveSamples, 1.0f);
    return out;
}

static auto create(const Steps& steps, const PointSet* curve = nullptr) -> Instance
{
    auto plan = Plan{};
    auto failure = Failure{};
    auto counts = Counts{};
    auto points = Points{};
    points.curve = curve;
    const auto count = static_cast<std::uint32_t>(steps.size());
    LIBERAFX_CHECK(Plan::create(steps.data(), count, {}, plan, &failure, &points, curve != nullptr ? 1 : 0) == Result::Ok);
    LIBERAFX_CHECK(failure.problem == Problem::None && predict(steps.data(), count, {}, counts) == Result::Ok);
    auto out = Instance{};
    LIBERAFX_CHECK(Instance::create(plan, out) == Result::Ok);
    LIBERAFX_CHECK(out.view().vertexCount <= counts.vertices && out.view().indexCount <= counts.indices);
    LIBERAFX_CHECK(out.statistics().planBytes + out.statistics().instanceBytes <= counts.retainedBytes);
    return out;
}

static auto at(const LiberaProceduralModelView& view, std::uint32_t vertex) -> Point
{
    const auto* p = view.vertices[vertex].position;
    return {p[0], p[1], p[2]};
}

static auto normalAt(const LiberaProceduralModelView& view, std::uint32_t vertex) -> Point
{
    const auto* n = view.vertices[vertex].normal;
    return {n[0], n[1], n[2]};
}

static auto refused(const Step& step) -> bool
{
    auto counts = Counts{};
    auto failure = Failure{};
    return predict(&step, 1, {}, counts, &failure) != Result::Ok && failure.problem == Problem::Parameters;
}

// A line through these points, x and y, with corners that are not rounded.
static auto profile(const std::vector<Point>& places, bool closed = false) -> PointSet
{
    auto knots = std::vector<CurveKnot>(places.size());
    for (auto i = std::size_t{}; i < knots.size(); ++i)
    {
        auto& knot = knots[i];
        const auto next = places[(i + 1) % places.size()] - places[i], back = places[(i + places.size() - 1) % places.size()] - places[i];
        const double position[3]{places[i].x, places[i].y, places[i].z}, leave[3]{next.x, next.y, next.z}, arrive[3]{back.x, back.y, back.z};
        for (auto axis = 0u; axis < 3; ++axis)
        {
            knot.position[axis] = static_cast<float>(position[axis]);
            knot.leave[axis] = static_cast<float>(leave[axis] / 3);
            knot.arrive[axis] = static_cast<float>(arrive[axis] / 3);
        }
        knot.up[2] = 1;
        std::fill_n(knot.scale, 3, 1.0f);
    }
    auto out = PointSet{};
    LIBERAFX_CHECK(out.configureCurve(knots.data(), static_cast<std::uint32_t>(knots.size()), CurveType::Bezier, closed) == Result::Ok);
    return out;
}

// Every triangle has the side of its three normals, and is not a line.
static void facesItsNormals(const LiberaProceduralModelView& view, bool poles)
{
    auto lines = 0u;
    for (auto i = 0u; i < view.indexCount; i += 3)
    {
        const std::uint32_t corner[3]{view.indices[i], view.indices[i + 1], view.indices[i + 2]};
        const auto u = at(view, corner[1]) - at(view, corner[0]), v = at(view, corner[2]) - at(view, corner[0]);
        const auto side = Point{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
        if (length(side) < 1.e-9)
        {
            ++lines;
            continue;
        }
        for (const auto vertex : corner)
        {
            LIBERAFX_CHECK(std::abs(length(normalAt(view, vertex)) - 1) < 1.e-5);
            LIBERAFX_CHECK(dot(normalAt(view, vertex), side) * kLbWinding > 0);
        }
    }
    LIBERAFX_CHECK(poles || lines == 0);
}

// An upright profile with one radius is what a round section makes along a line, bit for bit, caps too.
static void uprightIsACylinder()
{
    auto step = revolve(SweepPath::Line);
    step.sweep.capped = 1;
    step.sweep.segments = 5;
    step.sweep.length = 2;
    step.sweep.values[1] = 30;
    auto round = step;
    round.sweep.section = SweepSection::Round;
    const auto a = create({step}), b = create({round});
    LIBERAFX_CHECK(a.view().vertexCount == b.view().vertexCount && a.view().indexCount == b.view().indexCount);
    LIBERAFX_CHECK(std::memcmp(a.view().indices, b.view().indices, b.view().indexCount * 4) == 0);
    for (auto i = 0u; i < b.view().vertexCount; ++i)
    {
        LIBERAFX_CHECK(length(at(a.view(), i) - at(b.view(), i)) < 1.e-6 && length(normalAt(a.view(), i) - normalAt(b.view(), i)) < 1.e-5);
    }
    // The other side: the same points, and every normal turned round.
    step.sweep.section = SweepSection::RevolveInside;
    const auto inside = create({step});
    facesItsNormals(inside.view(), false);
    for (auto i = 0u; i < b.view().vertexCount; ++i)
    {
        const auto n = normalAt(inside.view(), i), m = normalAt(a.view(), i);
        LIBERAFX_CHECK(length(at(inside.view(), i) - at(a.view(), i)) == 0 && std::abs(dot(n, m) + 1) < 1.e-5);
    }
}

// A profile that begins and ends on the axis is a sphere: each pole is one place with one normal, along the axis.
static void poles()
{
    auto knots = std::vector<CurveKnot>(2);
    knots[0].position[1] = -1;
    knots[1].position[1] = 1;
    knots[0].leave[0] = knots[1].arrive[0] = 4.0f / 3;
    for (auto& knot : knots)
    {
        knot.up[2] = 1;
        std::fill_n(knot.scale, 3, 1.0f);
    }
    auto half = PointSet{};
    LIBERAFX_CHECK(half.configureCurve(knots.data(), 2, CurveType::Bezier, false) == Result::Ok);
    auto step = revolve(SweepPath::Given);
    step.sweep.segments = 16;
    step.sweep.sides = 24;
    const auto ball = create({step}, &half);
    const auto view = ball.view();
    LIBERAFX_CHECK(view.vertexCount == 17 * 25);
    facesItsNormals(view, true);
    for (auto x = 0u; x <= 24; ++x)
    {
        const auto low = at(view, x), high = at(view, 16 * 25 + x);
        LIBERAFX_CHECK(low.x == 0 && low.z == 0 && high.x == 0 && high.z == 0);
        LIBERAFX_CHECK(normalAt(view, x).y < -.9999 && normalAt(view, 16 * 25 + x).y > .9999);
    }
    for (auto i = 25u; i < 16 * 25; ++i)
    {
        LIBERAFX_CHECK(dot(at(view, i), normalAt(view, i)) > .9); // away from the middle
    }
    // Without a border a shell has no side walls, and a copy stands on a pole once.
    auto shell = Step{};
    shell.operation = Operation::Modifier;
    shell.inputCount = 1;
    auto& m = shell.modifier;
    m.kind = LIBERA_MOD_SOLIDIFY; m.axis = 1; m.flags = LIBERA_MOD_ENABLED; m.count = 1;
    m.values[0] = .02f;
    LIBERAFX_CHECK(create({step, shell}, &half).view().vertexCount == 2 * view.vertexCount);
    auto copies = Step{};
    copies.operation = Operation::CopyToPoints;
    copies.inputCount = 2;
    copies.inputs[1] = 1;
    auto small = revolve(SweepPath::Line);
    small.sweep.sides = 3;
    small.sweep.segments = 1;
    LIBERAFX_CHECK(create({small, step, copies}, &half).view().vertexCount == 8 * (15 * 24 + 2));
    // A radius that changes does not move a pole; a Start that changes does, so there is none then.
    step.sweep.animated = 1;
    LIBERAFX_CHECK(create({small, step, copies}, &half).view().vertexCount == 8 * (15 * 24 + 2));
    step.sweep.animated = 2;
    LIBERAFX_CHECK(create({small, step, copies}, &half).view().vertexCount == 8 * 17 * 24);
    // A radius curve that is 0 at the top closes an upright profile.
    auto cone = revolve(SweepPath::Line);
    cone.sweep.segments = 4;
    for (auto i = 0u; i < kLbSweepCurveSamples; ++i)
    {
        cone.sweep.radiusCurve[i] = 1 - static_cast<float>(i) / (kLbSweepCurveSamples - 1);
    }
    LIBERAFX_CHECK(create({small, cone, copies}).view().vertexCount == 8 * (4 * 12 + 1));
    facesItsNormals(create({cone}).view(), true);
}

// A flat ring looks up, from the inner to the outer radius and the other way round, and its curve lifts it.
static void flatRing()
{
    auto step = revolve(SweepPath::Flat);
    step.sweep.pathRadius[0] = .5f;
    step.sweep.pathRadius[1] = 2;
    step.sweep.segments = 6;
    for (const auto turn : {false, true})
    {
        if (turn)
        {
            std::swap(step.sweep.pathRadius[0], step.sweep.pathRadius[1]);
        }
        const auto made = create({step});
        const auto view = made.view();
        LIBERAFX_CHECK(view.vertexCount == 7 * 13);
        facesItsNormals(view, false);
        for (auto i = 0u; i < view.vertexCount; ++i)
        {
            const auto part = (i / 13) / 6.0;
            LIBERAFX_CHECK(at(view, i).y == 0 && normalAt(view, i).y > .9999);
            LIBERAFX_CHECK(std::abs(wide(at(view, i)) - (turn ? 2 - 1.5 * part : .5 + 1.5 * part)) < 1.e-5);
        }
    }
    step.sweep.section = SweepSection::RevolveInside;
    LIBERAFX_CHECK(normalAt(create({step}).view(), 0).y < -.9999);
    step.sweep.section = SweepSection::Revolve;
    // Its radius is a height, which can be below the ground, as its curve can.
    step.sweep.values[0] = -2;
    step.sweep.radiusCurve[0] = -.5f;
    const auto low = create({step});
    LIBERAFX_CHECK(at(low.view(), 0).y == 1 && at(low.view(), 6 * 13).y == -2);
    // From the axis it is a disc with one place in the middle. It has no caps.
    step = revolve(SweepPath::Flat);
    step.sweep.pathRadius[0] = 0;
    step.sweep.pathRadius[1] = 1;
    step.sweep.capped = 1;
    const auto disc = create({step});
    LIBERAFX_CHECK(disc.view().vertexCount == 33 * 13);
    facesItsNormals(disc.view(), true);
}

// A profile with a corner keeps it, a closed one meets itself, and a slice has two open sides.
static void splineProfiles()
{
    const auto step3 = profile({{.2, 0, 0}, {1, 0, 0}, {1, 1, 0}});
    auto step = revolve(SweepPath::Given);
    step.sweep.segments = 8;
    LIBERAFX_CHECK(describeCurves(step3, step.sweep) == Result::Ok && step.sweep.corners == 1);
    const auto cup = create({step}, &step3);
    auto corner = false;
    for (auto i = 0u; i < cup.view().vertexCount; ++i)
    {
        const auto p = at(cup.view(), i);
        corner = corner || (std::abs(wide(p) - 1) < 1.e-5 && std::abs(p.y) < 1.e-5);
        LIBERAFX_CHECK(wide(p) < 1 + 1.e-5); // the skin of a Sweep would be wider here, a profile is not
    }
    LIBERAFX_CHECK(corner);
    facesItsNormals(cup.view(), false);
    // The factor of the radius moves the profile away from the axis, and not up.
    step.sweep.values[0] = 3;
    const auto large = create({step}, &step3);
    LIBERAFX_CHECK(std::abs(large.view().boundsMax[0] - 3) < 1.e-5 && std::abs(large.view().boundsMax[1] - 1) < 1.e-6);
    // Up on the outside and down on the inside: the outside of a ring with a square section.
    const auto square = profile({{1, 0, 0}, {1.5, 0, 0}, {1.5, .5, 0}, {1, .5, 0}}, true);
    auto ring = revolve(SweepPath::Given);
    ring.sweep.segments = 8;
    ring.sweep.capped = 1;
    LIBERAFX_CHECK(describeCurves(square, ring.sweep) == Result::Ok && ring.sweep.closed == 1);
    const auto closed = create({ring}, &square);
    const auto rings = closed.view().vertexCount / 13;
    LIBERAFX_CHECK(closed.view().vertexCount == rings * 13 && rings == 8 + ring.sweep.corners + 1); // no caps
    facesItsNormals(closed.view(), false);
    for (auto x = 0u; x < 13; ++x)
    {
        LIBERAFX_CHECK(length(normalAt(closed.view(), x) - normalAt(closed.view(), (rings - 1) * 13 + x)) < 1.e-6);
    }
    // A quarter: from +X to +Z, without caps.
    auto slice = revolve(SweepPath::Line);
    slice.sweep.sweepDegrees = 90;
    slice.sweep.capped = 1;
    slice.sweep.segments = 1;
    const auto quarter = create({slice});
    LIBERAFX_CHECK(quarter.view().vertexCount == 2 * 13);
    LIBERAFX_CHECK(length(at(quarter.view(), 0) - Point{1, 0, 0}) < 1.e-6 && length(at(quarter.view(), 12) - Point{0, 0, 1}) < 1.e-6);
}

// An End before the Start draws nothing: caps and a wide profile collapse too.
static void changesWhilePlaying()
{
    for (const auto path : {SweepPath::Line, SweepPath::Flat})
    {
        auto step = revolve(path);
        step.sweep.pathRadius[0] = .5f;
        step.sweep.pathRadius[1] = 2;
        step.sweep.animated = 3;
        step.sweep.capped = 1;
        step.sweep.values[0] = 1;
        auto made = create({step});
        auto changed = std::uint32_t{};
        step.sweep.values[3] = .5f;
        LIBERAFX_CHECK(made.evaluate(&step, 1, 0, changed) == Result::Ok && changed != 0);
        LIBERAFX_CHECK(std::abs(made.view().boundsMax[0] - (path == SweepPath::Flat ? 1.25 : 1)) < 1.e-5);
        LIBERAFX_CHECK(std::abs(made.view().boundsMax[1] - (path == SweepPath::Flat ? 1 : .5)) < 1.e-6);
        step.sweep.values[2] = .8f;
        LIBERAFX_CHECK(made.evaluate(&step, 1, 0, changed) == Result::Ok);
        for (auto axis = 0; axis < 3; ++axis)
        {
            LIBERAFX_CHECK(made.view().boundsMin[axis] == made.view().boundsMax[axis]);
        }
    }
}

static void limits()
{
    LIBERAFX_CHECK(refused(revolve(SweepPath::Circle)) && refused(revolve(SweepPath::Helix)));
    LIBERAFX_CHECK(refused(revolve(SweepPath::Flat))); // both radii are the same
    auto flat = revolve(SweepPath::Flat);
    flat.sweep.pathRadius[1] = 1;
    LIBERAFX_CHECK(!refused(flat));
    flat.sweep.section = SweepSection::Round;
    LIBERAFX_CHECK(refused(flat));
    auto line = revolve(SweepPath::Line);
    LIBERAFX_CHECK(!refused(line));
    line.sweep.values[0] = -1;
    LIBERAFX_CHECK(refused(line));
    line = revolve(SweepPath::Line);
    line.sweep.sides = 2;
    LIBERAFX_CHECK(refused(line));
    line = revolve(SweepPath::Line, static_cast<SweepSection>(4));
    LIBERAFX_CHECK(refused(line));
}

}

int main()
{
    using namespace revolve_tests;
    uprightIsACylinder();
    poles();
    flatRing();
    splineProfiles();
    changesWhilePlaying();
    limits();
    std::cout << "geometry plan revolve tests passed\n";
    return 0;
}
