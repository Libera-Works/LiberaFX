// #192: the Sweep step of a geometry plan: its rings stand where docs/design/geometry-plan.md says, its ends meet or are
// closed, and what changes while playing changes nothing else.
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "../TestCheck.h"
#include "../LibraryAllocations.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <vector>

static std::atomic<std::size_t> allocations{0};
void* operator new(std::size_t bytes)
{
    if (!liberafx::test_check::isOfTheLibrary(bytes)) ++allocations;
    if (auto* data = std::malloc(bytes == 0 ? 1 : bytes))
    {
        return data;
    }
    throw std::bad_alloc();
}
void operator delete(void* data) noexcept { std::free(data); }
void operator delete(void* data, std::size_t) noexcept { std::free(data); }

namespace sweep_tests {

using namespace liberafx::geometry_plan;
using liberafx::Result;
using Steps = std::vector<Step>;
static constexpr auto kPi = 3.14159265358979323846;

struct Point {
    double x = 0, y = 0, z = 0;
};
static auto operator-(Point a, Point b) -> Point { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static auto length(Point a) -> double { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }

static auto sweep(SweepPath path, SweepSection section = SweepSection::Round) -> Step
{
    auto out = Step{};
    out.operation = Operation::Sweep;
    out.sweep.path = path;
    out.sweep.section = section;
    std::fill_n(out.sweep.radiusCurve, kLbSweepCurveSamples, 1.0f);
    std::fill_n(out.sweep.twistCurve, kLbSweepCurveSamples, 1.0f);
    return out;
}

// 0 to 1 along the path.
static void ramp(float (&curve)[kLbSweepCurveSamples])
{
    for (auto i = 0u; i < kLbSweepCurveSamples; ++i)
    {
        curve[i] = static_cast<float>(i) / (kLbSweepCurveSamples - 1);
    }
}

static auto create(const Steps& steps) -> Instance
{
    auto plan = Plan{};
    auto failure = Failure{};
    auto counts = Counts{};
    const auto count = static_cast<std::uint32_t>(steps.size());
    LIBERAFX_CHECK(Plan::create(steps.data(), count, {}, plan, &failure) == Result::Ok && failure.problem == Problem::None);
    LIBERAFX_CHECK(predict(steps.data(), count, {}, counts) == Result::Ok);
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

// The middle of a ring: of its first `sides` points, which all count once.
static auto center(const LiberaProceduralModelView& view, const SweepRule& rule, std::uint32_t ring) -> Point
{
    auto out = Point{};
    for (auto x = 0u; x < rule.sides; ++x)
    {
        const auto p = at(view, ring * (rule.sides + 1) + x);
        out = {out.x + p.x / rule.sides, out.y + p.y / rule.sides, out.z + p.z / rule.sides};
    }
    return out;
}

static auto refused(const Steps& steps) -> Problem
{
    auto counts = Counts{};
    auto failure = Failure{};
    LIBERAFX_CHECK(predict(steps.data(), static_cast<std::uint32_t>(steps.size()), {}, counts, &failure) != Result::Ok);
    auto plan = Plan{};
    auto built = Failure{};
    LIBERAFX_CHECK(Plan::create(steps.data(), static_cast<std::uint32_t>(steps.size()), {}, plan, &built) != Result::Ok);
    LIBERAFX_CHECK(built.problem == failure.problem && !plan);
    return failure.problem;
}

// A line with one radius is the Cylinder shape with its base at the origin: points, normals, UVs and triangles.
static void lineIsACylinder()
{
    auto line = sweep(SweepPath::Line);
    line.sweep.segments = 5;
    line.sweep.capped = 1;
    line.sweep.length = 2;
    line.sweep.values[0] = .5f;
    auto cylinder = Step{};
    auto& d = cylinder.shape;
    d.version = 1; d.shape = LIBERA_SHAPE_CYLINDER; d.segmentsU = 12; d.segmentsV = 5;
    d.size[0] = d.size[2] = 1; d.size[1] = 2;
    d.innerRadius = .5f; d.sweepDegrees = 360; d.turns = 1; d.tubeRadius = .1f;
    d.flags = LIBERA_PROCEDURAL_CAPPED | LIBERA_PROCEDURAL_TANGENTS;
    const auto a = create({line}), b = create({cylinder});
    const auto swept = a.view(), shape = b.view();
    LIBERAFX_CHECK(swept.vertexCount == shape.vertexCount && swept.indexCount == shape.indexCount);
    LIBERAFX_CHECK(std::memcmp(swept.indices, shape.indices, shape.indexCount * 4) == 0);
    for (auto i = 0u; i < shape.vertexCount; ++i)
    {
        const auto p = at(shape, i);
        LIBERAFX_CHECK(length(at(swept, i) - Point{p.x, p.y + 1, p.z}) < 2.e-6);
        LIBERAFX_CHECK(length(normalAt(swept, i) - normalAt(shape, i)) < 2.e-5);
        LIBERAFX_CHECK(std::abs(swept.vertices[i].uv[0] - shape.vertices[i].uv[0]) < 1.e-6);
        LIBERAFX_CHECK(std::abs(swept.vertices[i].uv[1] - shape.vertices[i].uv[1]) < 1.e-6);
    }
    LIBERAFX_CHECK(swept.pivot[0] == 0 && swept.pivot[1] == 0 && swept.pivot[2] == 0);
}

// The knots of a circle and a helix are near enough to the true curve, and the rings are evenly spaced on it.
static void circleAndHelixAreRound()
{
    auto circle = sweep(SweepPath::Circle);
    circle.sweep.segments = 48;
    circle.sweep.pathRadius[0] = 2;
    const auto made = create({circle});
    auto worst = 0.0, uneven = 0.0;
    for (auto ring = 0u; ring <= 48; ++ring)
    {
        const auto c = center(made.view(), circle.sweep, ring);
        const auto angle = 2 * kPi * ring / 48;
        LIBERAFX_CHECK(std::abs(c.y) < 1.e-6);
        worst = std::max(worst, std::abs(std::hypot(c.x, c.z) - 2));
        uneven = std::max(uneven, length(c - Point{2 * std::cos(angle), 0, 2 * std::sin(angle)}));
    }
    std::cout << "circle of 2 m: " << worst * 1.e6 << " um off the radius, " << uneven * 1.e6 << " um off the place\n";
    LIBERAFX_CHECK(worst < 2.e-5 && uneven < 5.e-5);

    auto helix = sweep(SweepPath::Helix);
    helix.sweep.segments = 200;
    helix.sweep.pathRadius[0] = helix.sweep.pathRadius[1] = 1;
    helix.sweep.length = 3;
    helix.sweep.turns = 2.5f;
    const auto coil = create({helix});
    worst = uneven = 0;
    for (auto ring = 0u; ring <= 200; ++ring)
    {
        const auto c = center(coil.view(), helix.sweep, ring);
        const auto angle = 2 * kPi * 2.5 * ring / 200;
        worst = std::max(worst, std::abs(std::hypot(c.x, c.z) - 1));
        uneven = std::max(uneven, length(c - Point{std::cos(angle), 3.0 * ring / 200, std::sin(angle)}));
    }
    std::cout << "helix of 1 m: " << worst * 1.e6 << " um off the radius, " << uneven * 1.e6 << " um off the place\n";
    LIBERAFX_CHECK(worst < 2.e-5 && uneven < 1.e-3);

    helix.sweep.pathRadius[0] = 0;
    helix.sweep.length = 0; // a flat spiral from the middle
    const auto spiral = create({helix});
    LIBERAFX_CHECK(length(center(spiral.view(), helix.sweep, 0)) < 1.e-6);
    const auto last = center(spiral.view(), helix.sweep, 200);
    LIBERAFX_CHECK(std::abs(last.x + 1) < 1.e-5 && std::abs(last.y) < 1.e-6);
}

// A closed path has no seam: the ends are one ring for the normals, also when the twist turns whole sides.
static void closedPathMeets()
{
    for (const auto turn : {0.0f, 90.0f, -180.0f, 720.0f})
    {
        auto ring = sweep(SweepPath::Circle);
        ring.sweep.sides = 4;
        ring.sweep.capped = 1; // there is nothing to close
        ring.sweep.values[1] = turn;
        ramp(ring.sweep.twistCurve);
        const auto made = create({ring});
        const auto view = made.view();
        LIBERAFX_CHECK(view.vertexCount == 33 * 5);
        const auto shift = (static_cast<int>(turn / 90) % 4 + 4) % 4;
        for (auto x = 0; x < 4; ++x)
        {
            const auto first = static_cast<std::uint32_t>((x + shift) % 4), last = static_cast<std::uint32_t>(32 * 5 + x);
            LIBERAFX_CHECK(length(at(view, first) - at(view, last)) < 2.e-6);
            LIBERAFX_CHECK(length(normalAt(view, first) - normalAt(view, last)) < 1.e-6);
        }
    }
    auto open = sweep(SweepPath::Circle);
    open.sweep.sides = 4;
    open.sweep.capped = 1;
    open.sweep.values[1] = 45; // half a side: the ends do not meet, so they are closed
    ramp(open.sweep.twistCurve);
    LIBERAFX_CHECK(create({open}).view().vertexCount == 33 * 5 + 2 * 6);
    open.sweep.values[1] = 0;
    open.sweep.animated = 2; // the part may shrink
    LIBERAFX_CHECK(create({open}).view().vertexCount == 33 * 5 + 2 * 6);
}

static void stripIsFlat()
{
    auto strip = sweep(SweepPath::Line, SweepSection::Strip);
    strip.sweep.sides = 1;
    strip.sweep.segments = 4;
    strip.sweep.capped = 1; // a Strip has no ends to close
    const auto made = create({strip});
    const auto view = made.view();
    LIBERAFX_CHECK(view.vertexCount == 10 && view.indexCount == 24);
    for (auto i = 0u; i < view.vertexCount; ++i)
    {
        LIBERAFX_CHECK(std::abs(at(view, i).z) < 1.e-7 && std::abs(std::abs(at(view, i).x) - .1) < 1.e-7);
        LIBERAFX_CHECK(normalAt(view, i).z > .9999);
    }
    LIBERAFX_CHECK(at(view, 0).x < 0 && at(view, 1).x > 0);
    // A whole turn around the path.
    strip.sweep.values[1] = 360;
    ramp(strip.sweep.twistCurve);
    const auto turned = create({strip});
    LIBERAFX_CHECK(std::abs(at(turned.view(), 3).z - .1) < 1.e-6);  // a quarter up: from +X to +Z
    LIBERAFX_CHECK(std::abs(at(turned.view(), 5).x + .1) < 1.e-6);  // half way: to the other side
    // On a circle it lies on the ground.
    const auto ground = create({sweep(SweepPath::Circle, SweepSection::Strip)});
    for (auto i = 0u; i < ground.view().vertexCount; ++i)
    {
        LIBERAFX_CHECK(std::abs(at(ground.view(), i).y) < 1.e-6 && std::abs(normalAt(ground.view(), i).y) > .9999);
    }
}

// The curves belong to the whole path, so a part of it is cut out and not pressed together.
static void partOfAPath()
{
    auto line = sweep(SweepPath::Line);
    line.sweep.segments = 8;
    line.sweep.length = 4;
    line.sweep.values[0] = 1;
    ramp(line.sweep.radiusCurve);
    line.sweep.values[2] = .25f;
    line.sweep.values[3] = .75f;
    line.sweep.tile = 1;
    line.sweep.tileLength = .5f;
    const auto made = create({line});
    const auto view = made.view();
    for (auto ring = 0u; ring <= 8; ++ring)
    {
        const auto part = .25 + .5 * ring / 8;
        const auto p = at(view, ring * 13);
        LIBERAFX_CHECK(std::abs(p.y - part * 4) < 1.e-6 && std::abs(p.x - part) < 1.e-6);
        LIBERAFX_CHECK(std::abs(view.vertices[ring * 13].uv[1] - .5 * ring) < 1.e-5); // two metres, half a metre each
    }
}

static void changesWhilePlaying()
{
    auto steps = Steps{sweep(SweepPath::Line)};
    auto& rule = steps[0].sweep;
    rule.animated = 3;
    rule.segments = 4;
    rule.values[0] = 1;
    ramp(rule.radiusCurve);
    auto instance = create(steps);
    auto changed = std::uint32_t{};
    auto failure = Failure{};
    const auto evaluate = [&] { return instance.evaluate(steps.data(), 1, 0, changed, &failure); };
    LIBERAFX_CHECK(evaluate() == Result::Ok && changed == 0);
    const auto before = allocations.load();
    rule.values[3] = .5f;
    LIBERAFX_CHECK(evaluate() == Result::Ok);
    LIBERAFX_CHECK(changed == (LIBERA_PROCEDURAL_CHANGED_VERTICES | LIBERA_PROCEDURAL_CHANGED_BOUNDS));
    LIBERAFX_CHECK(std::abs(instance.view().boundsMax[1] - .5f) < 1.e-6 && std::abs(instance.view().boundsMax[0] - .5f) < 1.e-6);
    rule.values[0] = -2; // held at 0
    LIBERAFX_CHECK(evaluate() == Result::Ok && instance.view().boundsMax[0] < 1.e-6);
    rule.values[0] = 1;
    rule.values[2] = .8f; // the end is not after the start: nothing is drawn
    LIBERAFX_CHECK(evaluate() == Result::Ok);
    for (auto axis = 0; axis < 3; ++axis)
    {
        LIBERAFX_CHECK(instance.view().boundsMin[axis] == instance.view().boundsMax[axis]);
    }
    LIBERAFX_CHECK(allocations.load() == before);
    // The same numbers give the same bits whether they were planned or came while playing.
    rule.values[2] = .1f;
    rule.values[1] = 200;
    LIBERAFX_CHECK(evaluate() == Result::Ok);
    const auto planned = create(steps);
    LIBERAFX_CHECK(std::memcmp(planned.view().vertices, instance.view().vertices,
        planned.view().vertexCount * sizeof(LiberaProceduralModelVertex)) == 0);
    // Only those numbers may move, and only those that were promised.
    rule.length = 2;
    LIBERAFX_CHECK(evaluate() == Result::InvalidArgument && failure.problem == Problem::NotAnimated);
    rule.length = 1;
    rule.values[0] = std::nanf("");
    LIBERAFX_CHECK(evaluate() == Result::InvalidArgument && failure.problem == Problem::Parameters);
    auto part = Steps{sweep(SweepPath::Line)};
    part[0].sweep.animated = 2;
    auto partOnly = create(part);
    part[0].sweep.values[0] = .3f;
    LIBERAFX_CHECK(partOnly.evaluate(part.data(), 1, 0, changed, &failure) == Result::InvalidArgument);
    LIBERAFX_CHECK(failure.problem == Problem::NotAnimated);
}

// Other steps take a Sweep as they take a shape.
static void withOtherSteps()
{
    auto noise = Step{};
    noise.operation = Operation::Modifier;
    noise.inputCount = 1;
    auto& m = noise.modifier;
    m.kind = LIBERA_MOD_SOLIDIFY; m.axis = 1; m.flags = LIBERA_MOD_ENABLED; m.count = 1;
    m.values[0] = .02f;
    auto closed = sweep(SweepPath::Circle);
    const auto shell = create({closed, noise});
    LIBERAFX_CHECK(shell.view().vertexCount == 2 * 33 * 13); // no border, so no side walls
    auto copies = Step{};
    copies.operation = Operation::CopyToPoints;
    copies.inputCount = 2;
    copies.inputs[1] = 1;
    auto small = sweep(SweepPath::Line);
    small.sweep.sides = 3;
    small.sweep.segments = 1;
    closed.sweep.sides = 3;
    closed.sweep.segments = 4;
    LIBERAFX_CHECK(create({small, closed, copies}).view().vertexCount == 8 * 12); // a place for each corner of four rings
}

// A curve from outside, as a spline Point Set hands it over.
static void givenCurve()
{
    auto knots = std::vector<liberafx::point_set::CurveKnot>(2);
    for (auto& knot : knots)
    {
        knot.up[2] = 1;
        std::fill_n(knot.scale, 3, 1.0f);
    }
    knots[0].leave[1] = 1;
    knots[1].arrive[1] = -1;
    knots[1].position[1] = 3;
    auto sets = std::vector<Points>(3);
    auto spline = liberafx::point_set::PointSet{};
    const auto configure = [&](bool closed)
    {
        LIBERAFX_CHECK(spline.configureCurve(knots.data(), static_cast<std::uint32_t>(knots.size()),
            liberafx::point_set::CurveType::Bezier, closed) == Result::Ok);
    };
    configure(false);
    sets[2].curve = &spline;
    auto step = sweep(SweepPath::Given);
    step.sweep.slot = 2;
    auto failure = Failure{};
    const auto build = [&](Plan& plan)
    {
        return Plan::create(&step, 1, {}, plan, &failure, sets.data(), static_cast<std::uint32_t>(sets.size()));
    };
    auto plan = Plan{};
    auto made = Instance{};
    LIBERAFX_CHECK(build(plan) == Result::Ok && Instance::create(plan, made) == Result::Ok);
    auto line = sweep(SweepPath::Line);
    line.sweep.length = 3;
    const auto wanted = create({line});
    LIBERAFX_CHECK(made.view().vertexCount == wanted.view().vertexCount && std::memcmp(made.view().vertices, wanted.view().vertices,
        wanted.view().vertexCount * sizeof(LiberaProceduralModelVertex)) == 0);
    // One plan for each curve; it keeps its curve when the Point Set takes another.
    auto same = Plan{}, other = Plan{};
    auto first = Instance{}, second = Instance{};
    LIBERAFX_CHECK(build(same) == Result::Ok && Instance::create(same, first) == Result::Ok);
    LIBERAFX_CHECK(first.view().definitionId == made.view().definitionId);
    knots[1].position[1] = 6;
    knots[1].scale[0] = knots[1].scale[1] = 2; // of the radius
    configure(false);
    LIBERAFX_CHECK(build(other) == Result::Ok && Instance::create(other, second) == Result::Ok);
    LIBERAFX_CHECK(second.view().definitionId != made.view().definitionId && made.view().boundsMax[1] == 3);
    LIBERAFX_CHECK(second.view().boundsMax[1] == 6 && std::abs(at(second.view(), 32 * 13).x - .2) < 1.e-6);
    // A closed curve: the ends meet, and the step has to say that it is closed.
    knots.resize(4, knots[0]);
    for (auto i = 0u; i < 4; ++i)
    {
        auto& knot = knots[i];
        std::fill_n(knot.up, 3, 0.0f);
        knot.up[1] = 1;
        std::fill_n(knot.scale, 3, 1.0f);
        const float place[4][2]{{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
        for (auto axis = 0u; axis < 2; ++axis)
        {
            knot.position[axis * 2] = place[i][axis];
            knot.leave[axis * 2] = place[(i + 1) % 4][axis] * .55f;
            knot.arrive[axis * 2] = -knot.leave[axis * 2];
        }
        knot.position[1] = knot.leave[1] = knot.arrive[1] = 0;
    }
    configure(true);
    LIBERAFX_CHECK(build(other) == Result::InvalidArgument && failure.problem == Problem::Points);
    step.sweep.closed = step.sweep.capped = 1;
    LIBERAFX_CHECK(build(other) == Result::Ok && Instance::create(other, second) == Result::Ok);
    const auto ring = second.view();
    LIBERAFX_CHECK(ring.vertexCount == 33 * 13);
    for (auto x = 0u; x <= 12; ++x)
    {
        LIBERAFX_CHECK(length(at(ring, x) - at(ring, 32 * 13 + x)) < 2.e-6 && length(normalAt(ring, x) - normalAt(ring, 32 * 13 + x)) < 1.e-6);
    }
    // No curve: a place that was not handed over, points, or none at all.
    step.sweep.closed = 0;
    const auto missing = [&](std::uint32_t slot)
    {
        step.sweep.slot = slot;
        LIBERAFX_CHECK(build(other) == Result::InvalidArgument && failure.problem == Problem::Points);
    };
    const float place[3]{};
    sets[1].positions = place;
    sets[1].count = 1;
    missing(0);
    missing(1);
    missing(3);
    LIBERAFX_CHECK(Plan::create(&step, 1, {}, other, &failure) == Result::InvalidArgument && failure.problem == Problem::Points);
}

// #116 several curves in one set: the skin of each is, bit for bit, the one it has alone, one after the other.
static void severalCurves()
{
    using liberafx::point_set::CurveKnot;
    using liberafx::point_set::CurveType;
    using liberafx::point_set::PointSet;
    auto knots = std::vector<CurveKnot>(7);
    const float places[7][3]{{0, 0, 0}, {1, 2, 0}, {3, 2, 1}, {5, 0, 0}, {6, 0, 0}, {6, 1, 0}, {5, 1, 0}};
    for (auto i = 0u; i < 7; ++i)
    {
        std::copy_n(places[i], 3, knots[i].position);
        std::fill_n(knots[i].scale, 3, 1.0f);
        knots[i].up[2] = i < 3 ? 0.0f : -1.0f;
    }
    // An open curve, one without knots, and a closed one.
    const std::uint32_t counts[]{3, 0, 4};
    const std::uint8_t closed[]{0, 1, 1};
    auto all = PointSet{}, alone = PointSet{};
    LIBERAFX_CHECK(all.configureCurves(knots.data(), counts, closed, 3, CurveType::CatmullRom) == Result::Ok);
    const auto make = [](const PointSet& set, Step step, Instance& out)
    {
        LIBERAFX_CHECK(describeCurves(set, step.sweep) == Result::Ok);
        auto points = Points{};
        points.curve = &set;
        auto plan = Plan{};
        auto failure = Failure{};
        auto expected = Counts{};
        LIBERAFX_CHECK(Plan::create(&step, 1, {}, plan, &failure, &points, 1) == Result::Ok && Instance::create(plan, out) == Result::Ok);
        LIBERAFX_CHECK(predict(&step, 1, {}, expected) == Result::Ok && out.view().vertexCount == expected.vertices);
        LIBERAFX_CHECK(out.view().indexCount == expected.indices);
        LIBERAFX_CHECK(out.statistics().planBytes + out.statistics().instanceBytes <= expected.retainedBytes);
    };
    for (auto mode = 0u; mode < 4; ++mode)
    {
        auto step = sweep(SweepPath::Given);
        step.sweep.capped = 1; // the open curve has caps, the ends of the closed one meet
        step.sweep.tile = mode == 0 ? 0 : 1;
        step.sweep.tileLength = .5f;
        step.sweep.animated = mode >= 2 ? 2 : 0; // then V is multiplied at the end
        step.sweep.values[2] = mode == 3 ? .25f : 0;
        auto several = Instance{};
        make(all, step, several);
        const auto whole = several.view();
        auto vertex = 0u, index = 0u;
        for (const auto strip : {0u, 2u})
        {
            LIBERAFX_CHECK(alone.configureCurve(knots.data() + (strip == 0 ? 0 : 3), counts[strip], CurveType::CatmullRom, closed[strip] != 0) == Result::Ok);
            auto single = Instance{};
            make(alone, step, single);
            const auto one = single.view();
            for (auto i = 0u; i < one.vertexCount; ++i)
            {
                const auto &x = whole.vertices[vertex + i], &y = one.vertices[i];
                LIBERAFX_CHECK(std::memcmp(x.position, y.position, sizeof(x.position)) == 0 && std::memcmp(x.normal, y.normal, sizeof(x.normal)) == 0);
                LIBERAFX_CHECK(x.uv[0] == y.uv[0] && std::abs(x.uv[1] - y.uv[1]) < (mode == 0 ? 1.e-30f : 4.e-6f));
            }
            for (auto i = 0u; i < one.indexCount; ++i)
            {
                LIBERAFX_CHECK(whole.indices[index + i] == one.indices[i] + vertex);
            }
            vertex += one.vertexCount;
            index += one.indexCount;
        }
        LIBERAFX_CHECK(vertex == whole.vertexCount && index == whole.indexCount);
    }
    // The step says how many curves there are; a wrong number is refused, and only a curve set has any.
    auto step = sweep(SweepPath::Given);
    LIBERAFX_CHECK(describeCurves(all, step.sweep) == Result::Ok && step.sweep.strips == 2 && step.sweep.closed == 1);
    auto points = Points{};
    points.curve = &all;
    auto plan = Plan{};
    auto failure = Failure{};
    step.sweep.strips = 3;
    LIBERAFX_CHECK(Plan::create(&step, 1, {}, plan, &failure, &points, 1) == Result::InvalidArgument && failure.problem == Problem::Points);
    LIBERAFX_CHECK(describeCurves(PointSet{}, step.sweep) == Result::InvalidArgument);
    step.sweep.strips = 0;
    LIBERAFX_CHECK(refused({step}) == Problem::Parameters);
    step.sweep.strips = 2;
    step.sweep.closed = 3;
    LIBERAFX_CHECK(refused({step}) == Problem::Parameters);
    step.sweep.closed = 0;
    step.sweep.moving = 1;
    LIBERAFX_CHECK(refused({step}) == Problem::Parameters);
}

// The game moves the curve: as a plan of that curve, without memory, and V keeps the length of a repeat.
static void movingCurve()
{
    auto knots = std::vector<liberafx::point_set::CurveKnot>(3);
    for (auto i = 0u; i < 3; ++i)
    {
        std::fill_n(knots[i].scale, 3, 1.0f);
        knots[i].position[0] = static_cast<float>(i);
    }
    const auto curveOf = [&]
    {
        auto out = liberafx::point_set::PointSet{};
        LIBERAFX_CHECK(out.configureCurve(knots.data(), static_cast<std::uint32_t>(knots.size()),
            liberafx::point_set::CurveType::CatmullRom, false) == Result::Ok);
        return out;
    };
    const auto first = curveOf();
    knots[1].position[2] = 1.5f;
    knots.push_back(knots[2]);
    knots[3].position[1] = 2;
    const auto second = curveOf();
    auto points = Points{};
    auto step = sweep(SweepPath::Given);
    step.sweep.tile = 1;
    step.sweep.tileLength = .25f;
    step.sweep.capped = 1;
    step.sweep.animated = 2;
    step.sweep.moving = 1;
    step.sweep.values[2] = .2f;
    step.sweep.values[3] = .7f;
    step.sweep.length = 0; // of another path: it does nothing
    auto split = Step{}, shell = Step{}, merge = Step{}, resting = sweep(SweepPath::Line);
    const auto modifier = [](Step& out, std::uint32_t kind, std::uint32_t input)
    {
        out.operation = Operation::Modifier;
        out.inputCount = 1;
        out.inputs[0] = input;
        out.modifier.kind = kind; out.modifier.axis = 1; out.modifier.flags = LIBERA_MOD_ENABLED; out.modifier.count = 1;
        if (kind != LIBERA_MOD_SUBDIVIDE) out.modifier.values[0] = .02f;
    };
    resting.sweep.tile = 1;
    resting.sweep.tileLength = .5f;
    modifier(split, LIBERA_MOD_SUBDIVIDE, 0);
    modifier(shell, LIBERA_MOD_SOLIDIFY, 1);
    merge.operation = Operation::Merge;
    merge.inputCount = 2;
    merge.inputs[0] = 2;
    merge.inputs[1] = 3;
    const auto steps = Steps{step, split, shell, resting, merge};
    const auto count = static_cast<std::uint32_t>(steps.size());
    auto plan = Plan{};
    auto instance = Instance{};
    auto failure = Failure{};
    LIBERAFX_CHECK(Plan::create(steps.data(), count, {}, plan, &failure) == Result::Ok && Instance::create(plan, instance) == Result::Ok);
    auto changed = std::uint32_t{};
    LIBERAFX_CHECK(instance.evaluate(nullptr, 0, 0, changed, &failure) == Result::InvalidArgument && failure.problem == Problem::Points);
    const auto before = allocations.load();
    const auto follow = [&](const liberafx::point_set::PointSet& curve)
    {
        points.curve = &curve;
        return instance.evaluate(nullptr, 0, 0, changed, &failure, &points, 1);
    };
    LIBERAFX_CHECK(follow(first) == Result::Ok && changed != 0);
    LIBERAFX_CHECK(follow(first) == Result::Ok && changed == 0); // the same curve: nothing to do
    LIBERAFX_CHECK(follow(second) == Result::Ok && changed == (LIBERA_PROCEDURAL_CHANGED_VERTICES | LIBERA_PROCEDURAL_CHANGED_BOUNDS));
    LIBERAFX_CHECK(instance.evaluate(nullptr, 0, 0, changed) == Result::Ok && changed == 0); // keeps the last one
    LIBERAFX_CHECK(allocations.load() == before);
    // A plan of the same curve at rest has the same points; V is the same but for the last bits.
    auto still = steps;
    still[0].sweep.animated = still[0].sweep.moving = 0;
    auto wantedPlan = Plan{};
    auto wanted = Instance{};
    LIBERAFX_CHECK(Plan::create(still.data(), count, {}, wantedPlan, &failure, &points, 1) == Result::Ok &&
        Instance::create(wantedPlan, wanted) == Result::Ok);
    const auto a = instance.view(), b = wanted.view();
    LIBERAFX_CHECK(a.vertexCount == b.vertexCount && a.indexCount == b.indexCount);
    auto longest = 0.0f;
    for (auto i = 0u; i < a.vertexCount; ++i)
    {
        const auto &x = a.vertices[i], &y = b.vertices[i];
        LIBERAFX_CHECK(std::memcmp(x.position, y.position, sizeof(x.position)) == 0 && std::memcmp(x.normal, y.normal, sizeof(x.normal)) == 0);
        LIBERAFX_CHECK(x.uv[0] == y.uv[0] && std::abs(x.uv[1] - y.uv[1]) < 2.e-6f && x.uv2[1] == x.uv[1]);
        LIBERAFX_CHECK(length({double{x.tangent[0]} - y.tangent[0], double{x.tangent[1]} - y.tangent[1], double{x.tangent[2]} - y.tangent[2]}) < 1.e-3);
        LIBERAFX_CHECK(x.tangent[3] == y.tangent[3]);
        longest = std::max(longest, x.uv[1]);
    }
    LIBERAFX_CHECK(std::abs(longest - second.area() * .5 / .25) < 1.e-4);
    const auto missing = Points{};
    LIBERAFX_CHECK(instance.evaluate(nullptr, 0, 0, changed, &failure, &missing, 1) == Result::InvalidArgument && failure.problem == Problem::Points);
    // Start and End move V too.
    auto line = Steps{sweep(SweepPath::Line)};
    line[0].sweep.tile = 1;
    line[0].sweep.animated = 2;
    line[0].sweep.length = 4;
    auto growing = create(line);
    line[0].sweep.values[3] = .5f;
    LIBERAFX_CHECK(growing.evaluate(line.data(), 1, 0, changed) == Result::Ok);
    LIBERAFX_CHECK(growing.view().vertices[32 * 13].uv[1] == 2 && growing.view().vertices[16 * 13].uv[1] == 1);
}

static void refusals()
{
    const auto bad = [](auto edit)
    {
        auto step = sweep(SweepPath::Helix);
        edit(step.sweep);
        LIBERAFX_CHECK(refused({step}) == Problem::Parameters);
    };
    bad([](SweepRule& r) { r.path = static_cast<SweepPath>(4); });
    bad([](SweepRule& r) { r.slot = 1; }); // only for a curve from outside
    bad([](SweepRule& r) { r.closed = 1; });
    bad([](SweepRule& r) { r.moving = 1; });
    bad([](SweepRule& r) { r.path = SweepPath::Given; r.slot = kLbMaxGeometryPointSets; });
    bad([](SweepRule& r) { r.path = SweepPath::Given; r.closed = 2; });
    bad([](SweepRule& r) { r.path = SweepPath::Given; r.moving = 2; });
    bad([](SweepRule& r) { r.section = static_cast<SweepSection>(2); });
    bad([](SweepRule& r) { r.segments = 0; });
    bad([](SweepRule& r) { r.segments = kLbMaxSweepSegments + 1; });
    bad([](SweepRule& r) { r.sides = 2; });
    bad([](SweepRule& r) { r.sides = kLbMaxSweepSides + 1; });
    bad([](SweepRule& r) { r.capped = 2; });
    bad([](SweepRule& r) { r.tile = 2; });
    bad([](SweepRule& r) { r.animated = 4; });
    bad([](SweepRule& r) { r.length = -1; });
    bad([](SweepRule& r) { r.length = std::nanf(""); });
    bad([](SweepRule& r) { r.pathRadius[1] = -1; });
    bad([](SweepRule& r) { r.turns = 65; });
    bad([](SweepRule& r) { r.sweepDegrees = 0; });
    bad([](SweepRule& r) { r.tileLength = 0; });
    bad([](SweepRule& r) { r.values[0] = -.1f; });
    bad([](SweepRule& r) { r.values[1] = std::nanf(""); });
    bad([](SweepRule& r) { r.values[2] = 1; });
    bad([](SweepRule& r) { r.values[3] = 1.1f; });
    bad([](SweepRule& r) { r.radiusCurve[64] = -1; });
    bad([](SweepRule& r) { r.twistCurve[0] = std::nanf(""); });
    bad([](SweepRule& r) { r.length = 0; r.pathRadius[0] = r.pathRadius[1] = 0; });
    bad([](SweepRule& r) { r.path = SweepPath::Line; r.length = 0; });
    auto input = sweep(SweepPath::Line);
    input.inputCount = 1;
    LIBERAFX_CHECK(refused({sweep(SweepPath::Line), input}) == Problem::Parameters);
    auto shape = sweep(SweepPath::Line);
    shape.shape.version = 1;
    LIBERAFX_CHECK(refused({shape}) == Problem::Parameters);
    // 257 x 129 vertices: too many only for a model that changes.
    auto large = sweep(SweepPath::Line);
    large.sweep.segments = kLbMaxSweepSegments;
    large.sweep.sides = kLbMaxSweepSides;
    LIBERAFX_CHECK(create({large}).view().vertexCount == 257 * 129);
    large.sweep.animated = 1;
    LIBERAFX_CHECK(refused({large}) == Problem::Limit);
}

// The same number on every platform and in every engine. The Unity, Unreal and Godot tests of SweepShapes compare their
// vertices with Core's again.
static void sameBitsEverywhere()
{
    auto hash = std::uint64_t{14695981039346656037ull};
    for (const auto path : {SweepPath::Line, SweepPath::Circle, SweepPath::Helix})
    {
        for (const auto section : {SweepSection::Round, SweepSection::Strip})
        {
            auto step = sweep(path, section);
            step.sweep.capped = 1;
            step.sweep.pathRadius[1] = 1.25f;
            step.sweep.turns = 1.7f;
            step.sweep.values[1] = 130;
            step.sweep.values[2] = .05f;
            ramp(step.sweep.radiusCurve);
            ramp(step.sweep.twistCurve);
            const auto made = create({step});
            const auto view = made.view();
            for (auto i = std::size_t{}; i < view.vertexCount * sizeof(*view.vertices); i += 4)
            {
                auto word = std::uint32_t{};
                std::memcpy(&word, reinterpret_cast<const std::uint8_t*>(view.vertices) + i, 4);
                hash = (hash ^ word) * 1099511628211ull;
            }
        }
    }
    std::cout << "hash " << hash << '\n';
    LIBERAFX_CHECK(hash == 2550476810173620452ull);
}

}

int main()
{
    using namespace sweep_tests;
    lineIsACylinder();
    circleAndHelixAreRound();
    closedPathMeets();
    stripIsFlat();
    partOfAPath();
    changesWhilePlaying();
    withOtherSteps();
    givenCurve();
    severalCurves();
    movingCurve();
    refusals();
    sameBitsEverywhere();
    std::cout << "sweep tests passed\n";
    return 0;
}
