// #651 Fill: the lines of a curve set as the mesh of a PointSet step. SurfaceFillTests.cpp asks the triangles themselves.
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "../TestCheck.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <vector>

namespace fill_step_tests {

using namespace liberafx::geometry_plan;
using liberafx::Result;
using liberafx::point_set::CurveKnot;
using liberafx::point_set::CurveType;
using liberafx::point_set::Domain;
using liberafx::point_set::PointSet;
using Place = std::array<float, 3>;
using Mesh = std::shared_ptr<const PointSet>;

struct Shape {
    std::vector<CurveKnot> knots;
    std::vector<std::uint32_t> counts;
    std::vector<std::uint8_t> closed;
    CurveType type = CurveType::Bezier;
    auto line(const std::vector<Place>& places, bool close = true, const Place& up = {0, 0, -1}) -> Shape&
    {
        for (const auto& place : places)
        {
            auto knot = CurveKnot{};
            std::copy(place.begin(), place.end(), knot.position);
            std::copy(up.begin(), up.end(), knot.up);
            knots.push_back(knot);
        }
        counts.push_back(static_cast<std::uint32_t>(places.size()));
        closed.push_back(close ? 1 : 0);
        return *this;
    }
    auto set() const -> PointSet
    {
        auto out = PointSet{};
        LIBERAFX_CHECK(out.configureCurves(knots.data(), counts.data(), closed.data(), static_cast<std::uint32_t>(counts.size()), type) == Result::Ok);
        return out;
    }
};

// Counter-clockwise for somebody who looks along +Z with Y up and X to the right.
static auto square(float half, bool backwards = false) -> std::vector<Place>
{
    auto out = std::vector<Place>{{-half, -half, 0}, {half, -half, 0}, {half, half, 0}, {-half, half, 0}};
    return backwards ? std::vector<Place>(out.rbegin(), out.rend()) : out;
}

static auto rule(float precision = .002f, float distance = 0) -> MeshRule
{
    auto out = MeshRule{};
    out.fill = 1;
    out.precision = precision;
    out.distance = distance;
    return out;
}

static auto filled(const PointSet& lines, const MeshRule& settings, FillNotes* notes = nullptr) -> Mesh
{
    auto mesh = Mesh{};
    auto found = FillNotes{};
    const auto* one = &lines;
    LIBERAFX_CHECK(fillCurves(&one, 1, settings, mesh, found) == Result::Ok && mesh && found.problem == FillProblem::None);
    if (notes != nullptr)
    {
        *notes = found;
    }
    return mesh;
}

static auto refusal(const PointSet& lines, const MeshRule& settings) -> FillProblem
{
    auto mesh = Mesh{};
    auto notes = FillNotes{};
    const auto* one = &lines;
    LIBERAFX_CHECK(fillCurves(&one, 1, settings, mesh, notes) != Result::Ok && !mesh);
    return notes.problem;
}

static auto near(double a, double b, double by = 1.e-5) -> bool { return std::abs(a - b) <= by; }

static auto read(const PointSet& set, liberafx::point_set::Attribute attribute, std::uint32_t point) -> std::array<double, 4>
{
    auto location = liberafx::point_set::Location{};
    location.index = point;
    double lanes[4]{};
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(attribute), lanes) == Result::Ok);
    return {lanes[0], lanes[1], lanes[2], lanes[3]};
}

static void checkNormals(const PointSet& mesh, const Place& front)
{
    for (auto i = 0u; i < mesh.count(Domain::Point); ++i)
    {
        const auto normal = read(mesh, liberafx::point_set::Attribute::Normal, i);
        LIBERAFX_CHECK(near(normal[0], front[0]) && near(normal[1], front[1]) && near(normal[2], front[2]));
    }
    for (auto i = 0u; i < mesh.count(Domain::Primitive); ++i) // the triangles turn the same way
    {
        std::uint32_t c[3]{};
        LIBERAFX_CHECK(mesh.corners(i, c));
        const auto a = read(mesh, liberafx::point_set::Attribute::Position, c[0]), b = read(mesh, liberafx::point_set::Attribute::Position, c[1]),
            d = read(mesh, liberafx::point_set::Attribute::Position, c[2]);
        const double u[]{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[]{d[0] - a[0], d[1] - a[1], d[2] - a[2]};
        const auto along = (u[1] * v[2] - u[2] * v[1]) * front[0] + (u[2] * v[0] - u[0] * v[2]) * front[1] + (u[0] * v[1] - u[1] * v[0]) * front[2];
        LIBERAFX_CHECK(along > 0);
    }
}

static auto checkedNormals(const Shape& shape, const Place& front) -> Mesh
{
    const auto mesh = filled(shape.set(), rule());
    checkNormals(*mesh, front);
    return mesh;
}

// A text stands with its front to -Z: X goes to the right, Y up, and the top of a picture is V = 0.
static void frontAndPicture()
{
    const auto lines = Shape{}.line(square(1)).set();
    const auto mesh = filled(lines, rule());
    LIBERAFX_CHECK(mesh->count(Domain::Point) == 4 && mesh->count(Domain::Primitive) == 2 && near(mesh->area(), 4));
    checkNormals(*mesh, {0, 0, -1});
    for (auto i = 0u; i < 4; ++i)
    {
        const auto place = read(*mesh, liberafx::point_set::Attribute::Position, i), uv = read(*mesh, liberafx::point_set::Attribute::UV0, i);
        LIBERAFX_CHECK(near(uv[0], (place[0] + 1) / 2) && near(uv[1], (1 - place[1]) / 2) && place[2] == 0);
    }
    auto flipped = rule();
    flipped.flip = 1;
    checkNormals(*filled(lines, flipped), {0, 0, 1});
    checkedNormals(Shape{}.line(square(1, true)), {0, 0, -1}); // the direction of the line does not turn the front

    // The Normals of the lines win. Without a clear one: up, or -Z for an upright surface.
    checkedNormals(Shape{}.line(square(1), true, {0, 0, 1}), {0, 0, 1});
    checkedNormals(Shape{}.line(square(1), true, {0, 1, 0}), {0, 0, -1});
    const auto floor = std::vector<Place>{{-1, 2, -1}, {1, 2, -1}, {1, 2, 1}, {-1, 2, 1}};
    const auto lying = checkedNormals(Shape{}.line(floor, true, {0, 1, 0}), {0, 1, 0});
    const auto uv = read(*lying, liberafx::point_set::Attribute::UV0, 2); // the corner at +X, +Z is top right
    LIBERAFX_CHECK(near(uv[0], 1) && near(uv[1], 0));
    checkedNormals(Shape{}.line(floor, true, {0, -1, 0}), {0, -1, 0});
    checkedNormals(Shape{}.line(floor, true, {1, 0, 0}), {0, 1, 0});
}

static void holesAndNotes()
{
    auto notes = FillNotes{};
    const auto ring = Shape{}.line(square(1)).line(square(.5f, true)).set();
    LIBERAFX_CHECK(near(filled(ring, rule(), &notes)->area(), 3) && notes.hiddenLines == 0 && notes.openLines == 0);
    const auto same = Shape{}.line(square(1)).line(square(.5f)).set();
    LIBERAFX_CHECK(near(filled(same, rule(), &notes)->area(), 4) && notes.hiddenLines == 1);
    auto every = rule();
    every.everyInnerLine = 1;
    LIBERAFX_CHECK(near(filled(same, every, &notes)->area(), 3) && notes.hiddenLines == 0);
    // An open line is joined, and the note says so; one that only ends where it starts is closed already.
    LIBERAFX_CHECK(near(filled(Shape{}.line(square(1), false).set(), rule(), &notes)->area(), 4) && notes.openLines == 1);
    auto back = square(1);
    back.push_back(back.front());
    LIBERAFX_CHECK(near(filled(Shape{}.line(back, false).set(), rule(), &notes)->area(), 4) && notes.openLines == 0);
}

// A circle of four cubics: no point of the edge is farther from it than the precision.
static auto circle(float radius) -> Shape
{
    constexpr auto kLbHandle = .5522847498f;
    auto out = Shape{};
    out.line({{radius, 0, 0}, {0, radius, 0}, {-radius, 0, 0}, {0, -radius, 0}});
    for (auto i = std::size_t{}; i < 4; ++i)
    {
        auto& knot = out.knots[i];
        const float along[]{-knot.position[1] * kLbHandle, knot.position[0] * kLbHandle, 0};
        for (auto lane = 0; lane < 3; ++lane)
        {
            knot.arrive[lane] = -along[lane];
            knot.leave[lane] = along[lane];
        }
    }
    return out;
}

static void precisionAndInnerPoints()
{
    const auto lines = circle(1).set();
    auto before = 0u;
    for (const auto precision : {.05f, .005f, .0005f})
    {
        const auto mesh = filled(lines, rule(precision));
        const auto count = mesh->count(Domain::Point);
        const auto half = 3.14159265358979 / count;
        LIBERAFX_CHECK(count > before && count % 4 == 0 && 1 - std::cos(half) <= precision && 1 - std::cos(half * 1.8) > precision * .5);
        before = count;
    }
    const auto net = filled(lines, rule(.002f, .1f));
    LIBERAFX_CHECK(net->count(Domain::Point) > 300 && near(net->area(), 3.14159, .01));
    auto longest = 0.0;
    for (auto i = 0u; i < net->count(Domain::Primitive); ++i)
    {
        std::uint32_t c[3]{};
        net->corners(i, c);
        for (auto k = 0; k < 3; ++k)
        {
            const auto a = read(*net, liberafx::point_set::Attribute::Position, c[k]), b = read(*net, liberafx::point_set::Attribute::Position, c[(k + 1) % 3]);
            longest = std::max(longest, std::hypot(a[0] - b[0], a[1] - b[1]));
        }
    }
    std::cout << "longest edge for a distance of 0.1: " << longest << std::endl;
    LIBERAFX_CHECK(longest < .2);
    // The straight edge that closes an open line gets points too.
    LIBERAFX_CHECK(filled(Shape{}.line(square(1), false).set(), rule(.002f, .25f))->count(Domain::Point) >= 32);
}

// A tilted plane far from the origin, and lines that leave their plane.
static void planes()
{
    auto shape = Shape{};
    auto places = square(1);
    for (auto& p : places)
    {
        p = {p[0] * .6f + 100, p[1] + 50, p[0] * .8f - 30};
    }
    const auto tilted = filled(shape.line(places, true, {.8f, 0, -.6f}).set(), rule());
    LIBERAFX_CHECK(near(tilted->area(), 4, 1.e-4));
    for (auto i = 0u; i < 4; ++i)
    {
        const auto place = read(*tilted, liberafx::point_set::Attribute::Position, i);
        LIBERAFX_CHECK(place[0] == places[i][0] && place[1] == places[i][1] && place[2] == places[i][2]); // exactly where they were
    }
    auto bent = square(1);
    bent[2][2] = .2f;
    const auto mesh = filled(Shape{}.line(bent).set(), rule());
    auto flat = PointSet{*mesh};
    const auto normal = read(flat, liberafx::point_set::Attribute::Normal, 0);
    const auto depth = [&](std::uint32_t i)
    {
        const auto place = read(flat, liberafx::point_set::Attribute::Position, i);
        return place[0] * normal[0] + place[1] * normal[1] + place[2] * normal[2];
    };
    for (auto i = 1u; i < flat.count(Domain::Point); ++i)
    {
        LIBERAFX_CHECK(near(depth(i), depth(0)));
    }
}

static void refusals()
{
    LIBERAFX_CHECK(refusal(Shape{}.line({{0, 0, 0}, {1, 0, 0}, {2, 0, 0}}).set(), rule()) == FillProblem::NoSurface);
    LIBERAFX_CHECK(refusal(*filled(Shape{}.line(square(1)).set(), rule()), rule()) == FillProblem::NotCurves);
    LIBERAFX_CHECK(refusal(circle(1000).set(), rule(.002f, .01f)) == FillProblem::TooMany);
    LIBERAFX_CHECK(refusal(Shape{}.line(square(1000)).set(), rule(.002f, .01f)) == FillProblem::TooMany);
    LIBERAFX_CHECK(refusal(Shape{}.line(square(1)).set(), rule(0)) == FillProblem::None); // settings out of range
    LIBERAFX_CHECK(refusal(Shape{}.line(square(1)).set(), rule(std::numeric_limits<float>::quiet_NaN())) == FillProblem::None);
}

static auto step(const PointSet& lines, const MeshRule& settings) -> Step
{
    auto out = Step{};
    out.operation = Operation::PointSet;
    out.mesh = settings;
    LIBERAFX_CHECK(describeMesh(*filled(lines, settings), out.mesh) == Result::Ok && out.mesh.fill == 1 && out.mesh.precision == settings.precision);
    return out;
}

static auto create(const std::vector<Step>& steps, const PointSet& lines, Plan& plan) -> Instance
{
    auto points = Points{};
    points.curve = &lines;
    auto failure = Failure{};
    auto counts = Counts{};
    const auto count = static_cast<std::uint32_t>(steps.size());
    LIBERAFX_CHECK(Plan::create(steps.data(), count, {}, plan, &failure, &points, 1) == Result::Ok);
    LIBERAFX_CHECK(predict(steps.data(), count, {}, counts) == Result::Ok);
    auto out = Instance{};
    LIBERAFX_CHECK(Instance::create(plan, out) == Result::Ok);
    LIBERAFX_CHECK(out.view().vertexCount <= counts.vertices && out.view().indexCount <= counts.indices);
    LIBERAFX_CHECK(out.statistics().planBytes + out.statistics().instanceBytes <= counts.retainedBytes);
    return out;
}

// In a plan the surface is a model like any other: it gets thickness, and two Fills read the same lines in two ways.
static void inAPlan()
{
    const auto lines = Shape{}.line(square(1)).line(square(.5f)).set();
    auto every = rule();
    every.everyInnerLine = 1;
    auto steps = std::vector<Step>{step(lines, every)};
    auto thick = Step{};
    thick.operation = Operation::Modifier;
    thick.inputCount = 1;
    thick.modifier.kind = LIBERA_MOD_SOLIDIFY;
    thick.modifier.flags = LIBERA_MOD_ENABLED;
    thick.modifier.count = 1;
    thick.modifier.values[0] = .2f;
    steps.push_back(thick);
    auto plan = Plan{};
    const auto ring = create(steps, lines, plan);
    const auto view = ring.view();
    LIBERAFX_CHECK(near(view.boundsMax[2] - view.boundsMin[2], .2));
    // Two faces of 8 points and 8 triangles each, and 8 sides.
    LIBERAFX_CHECK(view.vertexCount == 2 * 8 + 8 * 4 && view.indexCount == (2 * 8 + 8 * 2) * 3);

    auto both = std::vector<Step>{step(lines, rule()), step(lines, every), Step{}};
    both[2].operation = Operation::Merge;
    both[2].inputCount = 2;
    both[2].inputs[1] = 1;
    auto merged = Plan{};
    const auto two = create(both, lines, merged);
    LIBERAFX_CHECK(two.view().vertexCount == filled(lines, rule())->count(Domain::Point) + 8);
}

// Solidify: the side of a circle is round and the corners of a square stay sharp, with one setting.
static void smoothSides()
{
    const auto solid = [](const PointSet& lines, std::uint32_t smoothBelow)
    {
        auto steps = std::vector<Step>{step(lines, rule(.05f)), Step{}};
        steps[1].operation = Operation::Modifier;
        steps[1].inputCount = 1;
        steps[1].modifier.kind = LIBERA_MOD_SOLIDIFY;
        steps[1].modifier.axis = 1;
        steps[1].modifier.flags = LIBERA_MOD_ENABLED;
        steps[1].modifier.count = 1;
        steps[1].modifier.values[0] = .2f;
        steps[1].modifier.smoothBelow = smoothBelow;
        auto plan = Plan{};
        return create(steps, lines, plan);
    };
    // The largest angle between a side normal and the way out from the middle, as 1 - cosine; the faces keep their normal.
    const auto away = [](const Instance& instance)
    {
        const auto view = instance.view();
        auto most = 0.0;
        for (auto i = 0u; i < view.vertexCount; ++i)
        {
            const auto& v = view.vertices[i];
            if (std::abs(v.normal[2]) < .5f)
            {
                const auto size = std::hypot(v.position[0], v.position[1]);
                most = std::max(most, 1.0 - (v.normal[0] * v.position[0] + v.normal[1] * v.position[1]) / size);
            }
            else
            {
                LIBERAFX_CHECK(near(std::abs(v.normal[2]), 1));
            }
        }
        return most;
    };
    const auto ring = circle(1).set();
    const auto count = filled(ring, rule(.05f))->count(Domain::Point);
    const auto half = 1 - std::cos(3.14159265358979 / count), turn = 360.0 / count;
    std::cout << "round side: " << count << " corners of " << turn << " degrees" << std::endl;
    const auto over = static_cast<std::uint32_t>(turn) + 2, under = static_cast<std::uint32_t>(turn) - 2;
    LIBERAFX_CHECK(near(away(solid(ring, 0)), half, half * .2) && near(away(solid(ring, under)), half, half * .2));
    LIBERAFX_CHECK(away(solid(ring, over)) < 1.e-4); // the corners are not quite even
    LIBERAFX_CHECK(solid(ring, 0).view().vertexCount == solid(ring, over).view().vertexCount);
    const auto box = Shape{}.line(square(1)).set();
    const auto sharp = 1 - std::sqrt(.5);
    LIBERAFX_CHECK(near(away(solid(box, 30)), sharp) && near(away(solid(box, 89)), sharp) && away(solid(box, 90)) < 1.e-5);
}

// Many copies of an effect fill once: while a plan lives, the same lines give the same surface, also through a copy of the set.
static void sharedByCopies()
{
    const auto lines = Shape{}.line(square(1)).set();
    const auto copy = PointSet{lines};
    auto one = Plan{}, two = Plan{};
    {
        const auto first = create({step(lines, rule())}, lines, one);
        const auto again = filled(copy, rule());
        LIBERAFX_CHECK(again->geometry() == filled(lines, rule())->geometry());
        const auto second = create({step(copy, rule())}, copy, two);
        LIBERAFX_CHECK(first.view().definitionId == second.view().definitionId);
    }
    auto other = rule();
    other.flip = 1;
    LIBERAFX_CHECK(filled(lines, other)->geometry() != filled(lines, rule())->geometry());
    // Lines of the same shape that were made again are other lines for the plan; the result is the same.
    const auto made = Shape{}.line(square(1)).set();
    LIBERAFX_CHECK(filled(made, rule())->count(Domain::Point) == 4);
}

// Lines of several Point Sets are filled together: a circle of one and a square of the other kind of curve make a plate with a hole.
static void severalSets()
{
    const auto outer = circle(2).set();
    auto smooth = Shape{};
    smooth.type = CurveType::CatmullRom;
    const auto inner = smooth.line(square(.5f)).set();
    auto every = rule();
    every.fill = 1u << 1 | 1u << 3;
    every.everyInnerLine = 1;
    const PointSet* lines[]{&outer, &inner};
    auto mesh = Mesh{};
    auto notes = FillNotes{};
    LIBERAFX_CHECK(fillCurves(lines, 2, every, mesh, notes) == Result::Ok && notes.hiddenLines == 0);
    const auto hole = filled(inner, rule())->area();
    LIBERAFX_CHECK(hole > 1 && near(mesh->area(), filled(outer, rule())->area() - hole, 1.e-3));
    auto plain = every;
    plain.everyInnerLine = 0;
    auto whole = Mesh{};
    LIBERAFX_CHECK(fillCurves(lines, 2, plain, whole, notes) == Result::Ok && notes.hiddenLines == 1);

    auto plate = Step{};
    plate.operation = Operation::PointSet;
    plate.mesh = every;
    LIBERAFX_CHECK(describeMesh(*mesh, plate.mesh) == Result::Ok && plate.mesh.fill == every.fill);
    auto points = std::array<Points, 4>{};
    points[1].curve = &outer;
    auto plan = Plan{}, again = Plan{}, other = Plan{};
    auto failure = Failure{};
    LIBERAFX_CHECK(Plan::create(&plate, 1, {}, plan, &failure, points.data(), 4) == Result::InvalidArgument && failure.problem == Problem::Points);
    points[3].curve = &inner;
    LIBERAFX_CHECK(Plan::create(&plate, 1, {}, plan, &failure, points.data(), 3) == Result::InvalidArgument);
    LIBERAFX_CHECK(Plan::create(&plate, 1, {}, plan, &failure, points.data(), 4) == Result::Ok);
    auto one = Instance{}, two = Instance{}, three = Instance{};
    LIBERAFX_CHECK(Instance::create(plan, one) == Result::Ok && one.view().indexCount == mesh->count(Domain::Primitive) * 3);
    auto counts = Counts{};
    LIBERAFX_CHECK(predict(&plate, 1, {}, counts) == Result::Ok && one.statistics().planBytes + one.statistics().instanceBytes <= counts.retainedBytes);
    LIBERAFX_CHECK(Plan::create(&plate, 1, {}, again, &failure, points.data(), 4) == Result::Ok && Instance::create(again, two) == Result::Ok);
    LIBERAFX_CHECK(one.view().definitionId == two.view().definitionId);
    // The same numbers with another inner set are another plan.
    const auto moved = smooth.set();
    points[3].curve = &moved;
    LIBERAFX_CHECK(Plan::create(&plate, 1, {}, other, &failure, points.data(), 4) == Result::Ok && Instance::create(other, three) == Result::Ok);
    LIBERAFX_CHECK(one.view().definitionId != three.view().definitionId);
}

// #539: two letters that overlap. Each is filled alone, and every vertex knows its part, also on the sides of Solidify.
static void parts()
{
    using liberafx::point_set::CurveParts;
    const auto at = [](float x, bool backwards = false, float half = 1)
    {
        auto places = square(half, backwards);
        for (auto& place : places)
        {
            place[0] += x;
        }
        return places;
    };
    const auto plain = Shape{}.line(at(0)).line(at(0, true, .5f)).line(at(1.5f)).set();
    LIBERAFX_CHECK(plain.curveParts() == nullptr && near(filled(plain, rule())->area(), 4 + 4 - 1 - 1)); // one surface
    auto letters = CurveParts{};
    letters.first = {0, 2, 3};
    letters.columns = {{3, false, {{0, 0, 0, 0}, {1, 0, 0, 0}}}, {5, true, {{-1, -1, .5f, .5f}, {.5f, -1, .5f, .5f}}}};
    auto word = plain;
    LIBERAFX_CHECK(word.setCurveParts(letters) == Result::Ok && word.curveParts()->count() == 2 && !word.shares(plain));
    LIBERAFX_CHECK(word.hasUserColumn(3) && word.hasUserColumn(5) && !word.hasUserColumn(4));
    const auto user = [](const PointSet& set, std::uint32_t column, std::uint32_t point)
    {
        return read(set, static_cast<liberafx::point_set::Attribute>(liberafx::point_set::kLbUserColumnBase + column), point);
    };
    LIBERAFX_CHECK(user(word, 3, 7)[0] == 0 && user(word, 3, 8)[0] == 1 && near(user(word, 5, 4)[0], .25) && near(user(word, 5, 9)[0], 1)); // the knots

    auto notes = FillNotes{};
    const auto mesh = filled(word, rule(), &notes);
    LIBERAFX_CHECK(near(mesh->area(), 3 + 4) && notes.hiddenLines == 0 && mesh->count(Domain::Point) == 12);
    LIBERAFX_CHECK(filled(word, rule()).get() == mesh.get() && filled(plain, rule()).get() != mesh.get());
    for (auto i = 0u; i < mesh->count(Domain::Point); ++i)
    {
        const auto place = read(*mesh, liberafx::point_set::Attribute::Position, i), own = read(*mesh, liberafx::point_set::Attribute::UV1, i),
            whole = read(*mesh, liberafx::point_set::Attribute::UV0, i);
        const auto second = i >= 8;
        const auto x = (place[0] - (second ? 1.5 : 0) + 1) / 2;
        LIBERAFX_CHECK(user(*mesh, 3, i)[0] == (second ? 1 : 0) && near(user(*mesh, 5, i)[0], x) && near(user(*mesh, 5, i)[1], (place[1] + 1) / 2));
        LIBERAFX_CHECK(near(own[0], x) && near(own[1], (1 - place[1]) / 2) && near(whole[0], (place[0] + 1) / 3.5));
    }
    // Lines of another set beside them are one surface together and read 0.
    const auto line = Shape{}.line(at(10)).line(at(11)).set();
    const PointSet* both[]{&word, &line};
    auto two = rule();
    two.fill = 3;
    auto mixed = Mesh{};
    LIBERAFX_CHECK(fillCurves(both, 2, two, mixed, notes) == Result::Ok && near(mixed->area(), 7 + 6));
    for (auto i = 0u; i < mixed->count(Domain::Point); ++i)
    {
        const auto x = read(*mixed, liberafx::point_set::Attribute::Position, i)[0];
        LIBERAFX_CHECK(x < 5 || (user(*mixed, 3, i)[0] == 0 && user(*mixed, 5, i)[0] == 0));
    }

    auto steps = std::vector<Step>{step(word, rule()), Step{}};
    LIBERAFX_CHECK(steps[0].mesh.columns == 6);
    steps[1].operation = Operation::Modifier;
    steps[1].inputCount = 1;
    steps[1].modifier.kind = LIBERA_MOD_SOLIDIFY;
    steps[1].modifier.axis = 1;
    steps[1].modifier.flags = LIBERA_MOD_ENABLED;
    steps[1].modifier.count = 1;
    steps[1].modifier.values[0] = .2f;
    auto plan = Plan{};
    const auto solid = create(steps, word, plan);
    const auto* number = solid.userColumn(3);
    LIBERAFX_CHECK(number != nullptr && solid.view().vertexCount == 12 * 2 + 12 * 4);
    for (auto i = 0u; i < solid.view().vertexCount; ++i)
    {
        const auto x = solid.view().vertices[i].position[0];
        LIBERAFX_CHECK(x > 1.01f ? number[i * 4] == 1 : x < .49f ? number[i * 4] == 0 : true);
    }

    for (const auto& first : std::vector<std::vector<std::uint32_t>>{{}, {0}, {0, 2}, {1, 3}, {0, 2, 2, 3}, {0, 4}, {0, 3, 2}})
    {
        auto wrong = plain;
        auto bad = CurveParts{};
        bad.first = first;
        LIBERAFX_CHECK(wrong.setCurveParts(bad) == Result::InvalidArgument && wrong.curveParts() == nullptr && wrong.shares(plain));
    }
    auto wrong = plain;
    auto bad = letters;
    bad.columns[1].column = 3; // twice
    LIBERAFX_CHECK(wrong.setCurveParts(bad) == Result::InvalidArgument);
    bad = letters;
    bad.columns[0].values.pop_back();
    LIBERAFX_CHECK(wrong.setCurveParts(bad) == Result::InvalidArgument);
    bad = letters;
    bad.columns[0].values[1][0] = std::numeric_limits<float>::quiet_NaN();
    LIBERAFX_CHECK(wrong.setCurveParts(bad) == Result::NonFinite && wrong.shares(plain));
}

static void wrongPoints()
{
    const auto lines = Shape{}.line(square(1)).set();
    const auto good = step(lines, rule());
    auto plan = Plan{};
    auto failure = Failure{};
    auto points = Points{};
    LIBERAFX_CHECK(Plan::create(&good, 1, {}, plan, &failure, &points, 1) == Result::InvalidArgument && failure.problem == Problem::Points);
    const auto other = circle(1).set(); // not the lines that were described
    points.curve = &other;
    LIBERAFX_CHECK(Plan::create(&good, 1, {}, plan, &failure, &points, 1) == Result::InvalidArgument && failure.problem == Problem::Points);
    auto unknown = good;
    unknown.mesh = rule();
    points.curve = &lines;
    LIBERAFX_CHECK(Plan::create(&unknown, 1, {}, plan, &failure, &points, 1) == Result::InvalidArgument && failure.problem == Problem::Points);
}

}

int main()
{
    using namespace fill_step_tests;
    frontAndPicture();
    holesAndNotes();
    precisionAndInnerPoints();
    planes();
    refusals();
    inAPlan();
    smoothSides();
    sharedByCopies();
    severalSets();
    parts();
    wrongPoints();
    std::cout << "fill step: all tests passed" << std::endl;
}
