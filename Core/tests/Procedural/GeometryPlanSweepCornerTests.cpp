// #429: a path that turns at once has a ring in each corner, as wide as the section on both sides, and V goes on by length.
// docs/design/geometry-plan.md has the rules.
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

namespace sweep_corner_tests {

using namespace liberafx::geometry_plan;
using liberafx::Result;
using liberafx::point_set::CurveKnot;
using liberafx::point_set::CurveType;
using liberafx::point_set::PointSet;
using Steps = std::vector<Step>;

struct Place {
    double x = 0, y = 0, z = 0;
};
static auto operator-(Place a, Place b) -> Place { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static auto dot(Place a, Place b) -> double { return a.x * b.x + a.y * b.y + a.z * b.z; }
static auto length(Place a) -> double { return std::sqrt(dot(a, a)); }

static auto knotsOf(const std::vector<Place>& places) -> std::vector<CurveKnot>
{
    auto out = std::vector<CurveKnot>(places.size());
    for (auto i = std::size_t{}; i < places.size(); ++i)
    {
        out[i].position[0] = static_cast<float>(places[i].x);
        out[i].position[1] = static_cast<float>(places[i].y);
        out[i].position[2] = static_cast<float>(places[i].z);
        std::fill_n(out[i].scale, 3, 1.0f);
    }
    return out;
}

// Straight lines from place to place.
static auto lines(const std::vector<Place>& places, bool closed) -> PointSet
{
    auto out = PointSet{};
    const auto knots = knotsOf(places);
    LIBERAFX_CHECK(out.configureCurve(knots.data(), static_cast<std::uint32_t>(knots.size()), CurveType::Bezier, closed) == Result::Ok);
    return out;
}

static auto sweep(std::uint32_t segments) -> Step
{
    auto out = Step{};
    out.operation = Operation::Sweep;
    out.sweep.path = SweepPath::Given;
    out.sweep.segments = segments;
    std::fill_n(out.sweep.radiusCurve, kLbSweepCurveSamples, 1.0f);
    std::fill_n(out.sweep.twistCurve, kLbSweepCurveSamples, 1.0f);
    return out;
}

static auto create(const Steps& steps, const PointSet& set) -> Instance
{
    auto points = Points{};
    points.curve = &set;
    auto plan = Plan{};
    auto failure = Failure{};
    auto counts = Counts{};
    const auto count = static_cast<std::uint32_t>(steps.size());
    LIBERAFX_CHECK(Plan::create(steps.data(), count, {}, plan, &failure, &points, 1) == Result::Ok);
    LIBERAFX_CHECK(predict(steps.data(), count, {}, counts) == Result::Ok);
    auto out = Instance{};
    LIBERAFX_CHECK(Instance::create(plan, out) == Result::Ok);
    LIBERAFX_CHECK(out.view().vertexCount == counts.vertices && out.view().indexCount == counts.indices);
    LIBERAFX_CHECK(out.statistics().planBytes + out.statistics().instanceBytes <= counts.retainedBytes);
    return out;
}

static auto at(const LiberaProceduralModelView& view, std::uint32_t vertex) -> Place
{
    const auto* p = view.vertices[vertex].position;
    return {p[0], p[1], p[2]};
}

static auto center(const LiberaProceduralModelView& view, std::uint32_t sides, std::uint32_t ring, std::uint32_t first = 0) -> Place
{
    auto out = Place{};
    for (auto x = 0u; x < sides; ++x)
    {
        const auto p = at(view, first + ring * (sides + 1) + x);
        out = {out.x + p.x / sides, out.y + p.y / sides, out.z + p.z / sides};
    }
    return out;
}

static auto fromLine(Place p, Place a, Place b) -> double
{
    const auto along = b - a, d = p - a;
    const auto t = dot(d, along) / dot(along, along);
    return length({d.x - along.x * t, d.y - along.y * t, d.z - along.z * t});
}

// How far along the lines the nearest place to p is.
static auto lengthTo(Place p, const std::vector<Place>& places) -> double
{
    auto best = 1.e30, out = 0.0, before = 0.0;
    for (auto i = std::size_t{1}; i < places.size(); ++i)
    {
        const auto along = places[i] - places[i - 1];
        const auto all = length(along), t = std::clamp(dot(p - places[i - 1], along) / all, 0.0, all);
        const auto d = p - places[i - 1];
        const auto off = length({d.x - along.x / all * t, d.y - along.y / all * t, d.z - along.z / all * t});
        if (off < best - 1.e-6)
        {
            best = off;
            out = before + t;
        }
        before += all;
    }
    return out;
}

static auto isAt(Place a, Place b) -> bool { return length(a - b) < 1.e-5; }

// A square: with few and with many segments the tube is as thick everywhere, and its four corners are alike.
static void squareIsAsThickEverywhere()
{
    const auto places = std::vector<Place>{{0, 0, 0}, {4, 0, 0}, {4, 0, 4}, {0, 0, 4}};
    const auto set = lines(places, true);
    for (const auto segments : {1u, 4u, 7u, 64u})
    {
        auto step = sweep(segments);
        LIBERAFX_CHECK(describeCurves(set, step.sweep) == Result::Ok && step.sweep.corners == 3 && step.sweep.closed == 1);
        const auto made = create({step}, set);
        const auto view = made.view();
        const auto row = step.sweep.sides + 1, rings = view.vertexCount / row;
        LIBERAFX_CHECK(rings == segments + 4);
        auto corners = 0u;
        for (auto ring = 0u; ring < rings; ++ring)
        {
            const auto middle = center(view, 12, ring);
            for (auto k = 0u; k < 4; ++k)
            {
                const auto corner = isAt(middle, places[k]);
                corners += corner ? 1 : 0;
                for (auto x = 0u; corner && x < row; ++x)
                {
                    const auto p = at(view, ring * row + x); // it lies on the tubes of both sides
                    LIBERAFX_CHECK(std::abs(fromLine(p, places[k], places[(k + 1) % 4]) - .1) < 1.e-5);
                    LIBERAFX_CHECK(std::abs(fromLine(p, places[k], places[(k + 3) % 4]) - .1) < 1.e-5);
                }
            }
            for (auto x = 0u; x < row; ++x)
            {
                auto off = 1.0;
                for (auto k = 0u; k < 4; ++k)
                {
                    off = std::min(off, std::abs(fromLine(at(view, ring * row + x), places[k], places[(k + 1) % 4]) - .1));
                }
                LIBERAFX_CHECK(off < 1.e-5);
            }
        }
        LIBERAFX_CHECK(corners == 5); // the first one is also the last
        for (auto x = 0u; x < row; ++x)
        {
            LIBERAFX_CHECK(isAt(at(view, x), at(view, (rings - 1) * row + x)));
        }
    }
}

// V is the length from the start of the drawn part, in repeats or as a part of it, whether the ends may change or not.
static void vFollowsTheLength()
{
    const auto places = std::vector<Place>{{0, 0, 0}, {1, 0, 0}, {1, 3, 0}, {1.5, 3, 0}};
    const auto set = lines(places, false);
    const double parts[][2]{{0, 1}, {.1, .9}, {.3, .8}, {0, .2}, {.95, 1}, {.5, .5}};
    auto split = Step{}, merge = Step{}, resting = Step{};
    split.operation = Operation::Modifier;
    split.inputCount = 1;
    split.modifier.kind = LIBERA_MOD_SUBDIVIDE;
    split.modifier.flags = LIBERA_MOD_ENABLED;
    split.modifier.count = 1;
    for (const auto tile : {0u, 1u})
    {
        auto step = sweep(9);
        step.sweep.tile = tile;
        step.sweep.tileLength = .25f;
        LIBERAFX_CHECK(describeCurves(set, step.sweep) == Result::Ok && step.sweep.corners == 2);
        auto live = step;
        live.sweep.animated = 2;
        resting = step;
        merge = {};
        merge.operation = Operation::Merge;
        merge.inputCount = 2;
        merge.inputs[0] = 1; // the resting one first, so that the rings of the other do not begin at 0
        merge.inputs[1] = 2;
        split.inputs[0] = 0;
        auto steps = Steps{live, resting, split, merge};
        auto instance = create(steps, set);
        for (const auto& part : parts)
        {
            steps[0].sweep.values[2] = static_cast<float>(part[0]);
            steps[0].sweep.values[3] = static_cast<float>(part[1]);
            auto changed = std::uint32_t{};
            const auto before = allocations.load();
            LIBERAFX_CHECK(instance.evaluate(steps.data(), 4, 0, changed) == Result::Ok && allocations.load() == before);
            const auto check = [&](const LiberaProceduralModelView& view, std::uint32_t first, std::uint32_t rings, double from, double to)
            {
                for (auto ring = 0u; ring < rings; ++ring)
                {
                    const auto middle = lengthTo(center(view, 12, ring, first), places) - from * 4.5;
                    const auto one = tile != 0 ? .25 : (to - from) * 4.5; // metres; the table of lengths is as exact as this
                    LIBERAFX_CHECK(std::abs(view.vertices[first + ring * 13].uv[1] * one - middle) < 2.e-3);
                }
            };
            const auto view = instance.view();
            check(view, 0, 12, 0, 1); // the resting one
            if (part[0] == part[1])
            {
                continue;
            }
            check(view, 12 * 13, 12, part[0], part[1]);
            for (auto i = 24u * 13; i < view.vertexCount; ++i) // the points in the middle of edges
            {
                const auto v = double{view.vertices[i].uv[1]};
                LIBERAFX_CHECK(v > -1.e-4 && v < (tile != 0 ? (part[1] - part[0]) * 18 : 1) + 1.e-4);
            }
            // The corners that lie in the drawn part have their ring, the others have none.
            auto corners = 0;
            for (auto ring = 0u; ring < 12; ++ring)
            {
                const auto middle = center(view, 12, ring, 12 * 13);
                corners += isAt(middle, places[1]) || isAt(middle, places[2]) ? 1 : 0;
            }
            const auto inside = [&](double u) { return u > part[0] && u < part[1] ? 1 : 0; };
            LIBERAFX_CHECK(corners == inside(1 / 4.5) + inside(4 / 4.5));
            if (part[0] < part[1])
            {
                auto still = resting; // and so has a plan that was made with these ends
                still.sweep.values[2] = static_cast<float>(part[0]);
                still.sweep.values[3] = static_cast<float>(part[1]);
                const auto made = create({still}, set);
                check(made.view(), 0, 12, part[0], part[1]);
            }
        }
    }
}

// The game bends the path: a knot that was a corner keeps its ring, also while it is straight.
static void movingPathKeepsItsRings()
{
    auto step = sweep(5);
    step.sweep.moving = 1;
    const auto first = std::vector<Place>{{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {2, 1, 0}};
    auto set = lines(first, false);
    LIBERAFX_CHECK(describeCurves(set, step.sweep) == Result::Ok && step.sweep.corners == 2);
    auto instance = create({step}, set);
    LIBERAFX_CHECK(instance.view().vertexCount == 8 * 13);
    const auto follow = [&](const std::vector<Place>& places, std::uint32_t wanted)
    {
        const auto curve = lines(places, false);
        auto points = Points{};
        points.curve = &curve;
        auto changed = std::uint32_t{};
        const auto before = allocations.load();
        LIBERAFX_CHECK(instance.evaluate(nullptr, 0, 0, changed, nullptr, &points, 1) == Result::Ok && allocations.load() == before);
        const auto view = instance.view();
        auto all = 0.0;
        for (auto i = std::size_t{1}; i < places.size(); ++i)
        {
            all += length(places[i] - places[i - 1]);
        }
        auto found = 0u;
        for (auto ring = 0u; ring < 8; ++ring)
        {
            const auto middle = center(view, 12, ring);
            LIBERAFX_CHECK(std::abs(view.vertices[ring * 13].uv[1] - lengthTo(middle, places) / all) < 1.e-3);
            for (auto i = std::size_t{1}; i + 1 < places.size(); ++i)
            {
                found += isAt(middle, places[i]) ? 1 : 0;
            }
        }
        LIBERAFX_CHECK(found == wanted && isAt(center(view, 12, 0), places.front()) && isAt(center(view, 12, 7), places.back()));
    };
    follow(first, 2);
    follow({{0, 0, 0}, {.31, 0, 0}, {.83, 0, 0}, {2, 0, 0}}, 2); // straight
    follow({{0, 0, 0}, {.4, .2, 0}, {.8, 0, .3}, {2, 1, 0}}, 2);
    // Another number of knots: its corners are found again, as many as there is room for.
    follow({{0, 0, 0}, {.4, 0, 0}, {.4, .6, 0}, {1, .6, 0}, {1, 1.4, 0}}, 2);
    follow({{0, 0, 0}, {0, 3, 0}}, 0);
}

// Up to 60 degrees half the angle the section is as wide as it has to be, and never more than twice its own width.
static void sharpCornersAreLimited()
{
    for (const auto degrees : {30.0, 90.0, 119.0, 121.0, 170.0, 180.0})
    {
        const auto angle = degrees * 3.14159265358979323846 / 180;
        const auto set = lines({{0, 0, 0}, {2, 0, 0}, {2 + 2 * std::cos(angle), 2 * std::sin(angle), 0}}, false);
        auto step = sweep(8);
        LIBERAFX_CHECK(describeCurves(set, step.sweep) == Result::Ok && step.sweep.corners == 1);
        const auto made = create({step}, set);
        auto widest = 0.0;
        for (auto x = 0u; x < 12; ++x)
        {
            for (auto ring = 1u; ring < 9; ++ring)
            {
                if (isAt(center(made.view(), 12, ring), {2, 0, 0}))
                {
                    widest = std::max(widest, length(at(made.view(), ring * 13 + x) - Place{2, 0, 0}));
                }
            }
        }
        const auto wanted = degrees == 180 ? .1 : .1 * std::min(1 / std::cos(angle / 2), 2.0);
        LIBERAFX_CHECK(std::abs(widest - wanted) < 1.e-5);
    }
}

// Several curves: each has the rings of its own corners, and one without corners is, bit for bit, the one it is alone.
static void eachCurveHasItsOwn()
{
    auto knots = knotsOf({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {5, 0, 0}, {6, 0, 0}, {5, 0, 1}, {4, 0, 0}, {5, 0, -1}});
    const std::uint32_t counts[]{3, 0, 1 + 4};
    const std::uint8_t closed[]{0, 1, 0};
    for (auto i = 3u; i < 8; ++i) // smooth
    {
        for (auto axis = 0u; axis < 3; ++axis)
        {
            knots[i].position[axis] = axis == 0 ? static_cast<float>(5 + i) : 0.0f;
            knots[i].leave[axis] = axis == 0 ? .3f : 0.0f;
            knots[i].arrive[axis] = -knots[i].leave[axis];
        }
    }
    auto all = PointSet{}, alone = PointSet{};
    LIBERAFX_CHECK(all.configureCurves(knots.data(), counts, closed, 3, CurveType::Bezier) == Result::Ok);
    LIBERAFX_CHECK(alone.configureCurve(knots.data() + 3, 5, CurveType::Bezier, false) == Result::Ok);
    auto step = sweep(6), one = step;
    step.sweep.capped = one.sweep.capped = 1;
    LIBERAFX_CHECK(describeCurves(all, step.sweep) == Result::Ok && step.sweep.strips == 2 && step.sweep.corners == 1);
    LIBERAFX_CHECK(describeCurves(alone, one.sweep) == Result::Ok && one.sweep.corners == 0);
    const auto whole = create({step}, all), single = create({one}, alone);
    const auto a = whole.view(), b = single.view();
    const auto first = 8u * 13 + 2 * 14;
    LIBERAFX_CHECK(b.vertexCount == 7 * 13 + 2 * 14 && a.vertexCount == first + b.vertexCount);
    LIBERAFX_CHECK(std::memcmp(a.vertices + first, b.vertices, b.vertexCount * sizeof(*b.vertices)) == 0);
    LIBERAFX_CHECK(isAt(center(a, 12, 0), {0, 0, 0}) && isAt(center(a, 12, 7), {1, 1, 0}));
    // The number of corners is part of the step: a wrong one is refused.
    auto points = Points{};
    points.curve = &all;
    auto plan = Plan{};
    auto failure = Failure{};
    step.sweep.corners = 2;
    LIBERAFX_CHECK(Plan::create(&step, 1, {}, plan, &failure, &points, 1) == Result::InvalidArgument && failure.problem == Problem::Points);
    step.sweep.path = SweepPath::Line;
    step.sweep.strips = 1;
    auto expected = Counts{};
    LIBERAFX_CHECK(predict(&step, 1, {}, expected) == Result::InvalidArgument);
}

}

int main()
{
    using namespace sweep_corner_tests;
    squareIsAsThickEverywhere();
    vFollowsTheLength();
    movingPathKeepsItsRings();
    sharpCornersAreLimited();
    eachCurveHasItsOwn();
    std::cout << "sweep corner tests passed\n";
    return 0;
}
