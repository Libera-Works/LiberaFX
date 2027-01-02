// docs/design/values-from-attributes.md: a modifier whose values differ from vertex to vertex. Each row of the attributes has its
// own values, and its vertices are those of a plan where the whole mesh has these values. A Sweep has them from curve to curve.
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "../TestCheck.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <new>
#include <vector>

static std::atomic<std::size_t> allocations{0};
void* operator new(std::size_t bytes)
{
    ++allocations;
    if (auto* data = std::malloc(bytes == 0 ? 1 : bytes))
    {
        return data;
    }
    throw std::bad_alloc();
}
void operator delete(void* data) noexcept { std::free(data); }
void operator delete(void* data, std::size_t) noexcept { std::free(data); }

namespace rows_tests {

using namespace liberafx::geometry_plan;
using liberafx::Result;
using liberafx::point_set::PointSet;
using Steps = std::vector<Step>;
using Values = std::vector<float>; // 16 a row

inline constexpr std::uint32_t kLbParts = 3, kLbCorners = 4;

// Three squares beside one another. User column 1 has the number of the square, column 3 a number for each vertex.
static auto squares() -> PointSet
{
    auto vertices = std::vector<LiberaProceduralModelVertex>{};
    auto indices = std::vector<std::uint32_t>{};
    auto columns = std::vector<std::vector<float>>(4);
    for (auto part = 0u; part < kLbParts; ++part)
    {
        for (auto corner = 0u; corner < kLbCorners; ++corner)
        {
            auto vertex = LiberaProceduralModelVertex{};
            vertex.position[0] = static_cast<float>(part) * 2 + (corner == 1 || corner == 2 ? 1.0f : 0.0f);
            vertex.position[1] = corner >= 2 ? 1.0f : 0.0f;
            vertex.normal[2] = 1;
            vertex.uv[0] = vertex.position[0] / 5;
            vertex.uv[1] = vertex.position[1];
            vertex.uv2[0] = static_cast<float>(part);
            std::fill_n(vertex.color, 4, 1.0f);
            vertices.push_back(vertex);
            const float number[]{static_cast<float>(part), 0, 0, 0};
            const float own[]{static_cast<float>(vertices.size()), 0, 0, 0};
            columns[1].insert(columns[1].end(), number, number + 4);
            columns[3].insert(columns[3].end(), own, own + 4);
        }
        for (const auto corner : {0u, 1u, 2u, 0u, 2u, 3u})
        {
            indices.push_back(part * kLbCorners + corner);
        }
    }
    auto view = LiberaProceduralModelView{};
    view.vertices = vertices.data(); view.vertexCount = static_cast<std::uint32_t>(vertices.size());
    view.indices = indices.data(); view.indexCount = static_cast<std::uint32_t>(indices.size());
    auto out = PointSet{};
    LIBERAFX_CHECK(out.configure(view) == Result::Ok);
    LIBERAFX_CHECK(out.setUserColumns(columns) == Result::Ok);
    return out;
}

static auto meshOf(const PointSet& set) -> Step
{
    auto out = Step{};
    out.operation = Operation::PointSet;
    LIBERAFX_CHECK(describeMesh(set, out.mesh) == Result::Ok);
    return out;
}

// A modifier that changes while playing.
static auto modifier(std::uint32_t kind, std::uint32_t input) -> Step
{
    auto out = Step{};
    out.operation = Operation::Modifier;
    out.inputCount = 1;
    out.inputs[0] = input;
    out.modifier.kind = kind;
    out.modifier.flags = LIBERA_MOD_ENABLED | LIBERA_MOD_ANIMATED;
    out.modifier.count = 1;
    return out;
}

static auto transform(std::uint32_t input) -> Step
{
    auto out = modifier(LIBERA_MOD_TRANSFORM, input);
    out.modifier.flags |= LIBERA_MOD_CUSTOM_PIVOT;
    std::fill_n(out.modifier.values + 6, 3, 1.0f);
    return out;
}

static auto create(const Steps& steps, const PointSet& set) -> Instance
{
    auto points = Points{};
    points.mesh = &set;
    auto plan = Plan{};
    auto counts = Counts{};
    const auto count = static_cast<std::uint32_t>(steps.size());
    LIBERAFX_CHECK(Plan::create(steps.data(), count, {}, plan, nullptr, &points, 1) == Result::Ok);
    LIBERAFX_CHECK(predict(steps.data(), count, {}, counts) == Result::Ok);
    auto out = Instance{};
    LIBERAFX_CHECK(Instance::create(plan, out) == Result::Ok);
    LIBERAFX_CHECK(out.statistics().planBytes + out.statistics().instanceBytes <= counts.retainedBytes);
    return out;
}

static auto evaluate(Instance& model, const Steps& steps) -> std::uint32_t
{
    auto changed = std::uint32_t{};
    LIBERAFX_CHECK(model.evaluate(steps.data(), static_cast<std::uint32_t>(steps.size()), 0, changed) == Result::Ok);
    return changed;
}

// Every vertex of square k is bit for bit that of a plan without rows whose modifier has the values of row k, its triangles turn
// the same way, and so its normals are the same.
static void sameAsAlone(const Steps& steps, std::uint32_t step, const Values& values, const PointSet& set)
{
    auto model = create(steps, set);
    LIBERAFX_CHECK(model.rows(step).count == kLbParts && model.setRowValues(step, values.data(), kLbParts) == Result::Ok);
    evaluate(model, steps);
    const auto view = model.view();
    for (auto part = 0u; part < kLbParts; ++part)
    {
        auto alone = steps;
        alone[step].varies = 0;
        alone[step].rowColumns = {};
        for (auto value = 0u; value < 16; ++value)
        {
            alone[step].modifier.values[value] = (steps[step].varies >> value & 1u) != 0 ? values[part * 16 + value] : alone[step].modifier.values[value];
        }
        auto other = create(alone, set);
        evaluate(other, alone);
        const auto expected = other.view();
        LIBERAFX_CHECK(expected.vertexCount == view.vertexCount && expected.indexCount == view.indexCount);
        auto compared = 0u;
        for (auto triangle = 0u; triangle < view.indexCount; triangle += 3)
        {
            // User column 1 of a corner tells the square, also in what Solidify made of it.
            if (model.userColumn(1)[view.indices[triangle] * 4] != static_cast<float>(part))
            {
                continue;
            }
            for (auto corner = triangle; corner < triangle + 3; ++corner)
            {
                LIBERAFX_CHECK(view.indices[corner] == expected.indices[corner]);
                const auto& a = view.vertices[view.indices[corner]];
                const auto& b = expected.vertices[expected.indices[corner]];
                LIBERAFX_CHECK(std::memcmp(a.position, b.position, sizeof(a.position)) == 0);
                LIBERAFX_CHECK(std::memcmp(a.normal, b.normal, sizeof(a.normal)) == 0);
                ++compared;
            }
        }
        LIBERAFX_CHECK(compared >= 6);
    }
}

static auto valuesOf(const Step& step) -> Values
{
    auto out = Values{};
    for (auto part = 0u; part < kLbParts; ++part)
    {
        out.insert(out.end(), step.modifier.values, step.modifier.values + 16);
    }
    return out;
}

static void eachPart()
{
    const auto set = squares();
    // Turned and mirrored about its own middle, after and before a thickness.
    for (const auto last : {false, true})
    {
        auto steps = Steps{meshOf(set), transform(0)};
        auto solid = modifier(LIBERA_MOD_SOLIDIFY, last ? 0 : 1);
        solid.modifier.flags = LIBERA_MOD_ENABLED;
        solid.modifier.values[0] = .2f;
        steps.insert(last ? steps.begin() + 1 : steps.end(), solid);
        const auto at = last ? 2u : 1u;
        steps[at].inputs[0] = at - 1;
        steps[at].varies = 1u << 4 | 1u << 6 | 1u << 12;
        steps[at].rowColumns = {1, {1}};
        auto values = valuesOf(steps[at]);
        for (auto part = 0u; part < kLbParts; ++part)
        {
            values[part * 16 + 4] = 30.0f * static_cast<float>(part);
            values[part * 16 + 6] = part == 1 ? -1.0f : 1.0f; // this one is inside out, and its triangles turn
            values[part * 16 + 12] = static_cast<float>(part) * 2 + .5f;
        }
        sameAsAlone(steps, at, values, set);
    }
    for (const auto kind : {LIBERA_MOD_TWIST, LIBERA_MOD_BEND, LIBERA_MOD_TAPER, LIBERA_MOD_WAVE, LIBERA_MOD_SWIRL, LIBERA_MOD_NOISE, LIBERA_MOD_ROUND, LIBERA_MOD_INFLATE})
    {
        auto steps = Steps{meshOf(set), modifier(static_cast<std::uint32_t>(kind), 0)};
        auto& m = steps[1].modifier;
        m.axis = 1;
        m.values[0] = .5f;
        m.values[1] = kind == LIBERA_MOD_TWIST ? 0.0f : 1.0f;
        steps[1].varies = 1;
        steps[1].rowColumns = {1, {1}};
        auto values = valuesOf(steps[1]);
        for (auto part = 0u; part < kLbParts; ++part)
        {
            values[part * 16] = .25f * static_cast<float>(part + 1);
        }
        sameAsAlone(steps, 1, values, set);
    }
}

// #356: an effect has as many attributes as it wants, and a value can read each of them. The last column there is, one just past the
// sixteenth, and the three that every mesh has; the other columns of the effect are not in this mesh.
static void farColumns()
{
    const auto near = squares();
    auto columns = std::vector<std::vector<float>>(liberafx::point_set::kLbMaxUserColumns);
    for (auto vertex = 0u; vertex < kLbParts * kLbCorners; ++vertex)
    {
        const auto part = static_cast<float>(vertex / kLbCorners);
        columns[16].insert(columns[16].end(), {10 + part, 0, 0, 0});
        columns.back().insert(columns.back().end(), {20 + part, 0, 0, part});
    }
    auto set = near;
    LIBERAFX_CHECK(set.setUserColumns(columns) == Result::Ok);
    auto steps = Steps{meshOf(set), transform(0)};
    steps[1].varies = 1u << 1;
    steps[1].rowColumns = {4, {16, liberafx::point_set::kLbMaxUserColumns - 1, kLbRowUv1, kLbRowColor}};
    auto model = create(steps, set);
    const auto rows = model.rows(1);
    LIBERAFX_CHECK(rows.count == kLbParts && rows.columns == 4);
    for (auto part = 0u; part < kLbParts; ++part)
    {
        const auto number = static_cast<float>(part);
        const float expected[16]{10 + number, 0, 0, 0, 20 + number, 0, 0, number, number, 0, 0, 0, 1, 1, 1, 1};
        LIBERAFX_CHECK(std::memcmp(rows.values + part * 16, expected, sizeof(expected)) == 0);
    }
}

static void rowsAndWork()
{
    const auto set = squares();
    auto steps = Steps{meshOf(set), transform(0)};
    steps[1].varies = 1u << 1;
    steps[1].rowColumns = {2, {1, kLbRowUv1}};
    auto model = create(steps, set);
    // One row for each square, not for each vertex: the number of the square and UV1.
    const auto rows = model.rows(1);
    LIBERAFX_CHECK(rows.count == kLbParts && rows.columns == 2);
    for (auto part = 0u; part < kLbParts; ++part)
    {
        const auto number = static_cast<float>(part);
        LIBERAFX_CHECK(rows.values[part * 8] == number && rows.values[part * 8 + 4] == number && rows.values[part * 8 + 5] == 0);
    }
    LIBERAFX_CHECK(model.rows(0).count == 0 && model.rows(2).count == 0);

    // Until the values are set the step has one value for all; the same values again are no work, and no evaluate takes memory.
    evaluate(model, steps);
    LIBERAFX_CHECK(model.view().vertices[0].position[1] == 0 && model.view().vertices[11].position[1] == 1);
    auto values = valuesOf(steps[1]);
    values[2 * 16 + 1] = 5;
    LIBERAFX_CHECK(model.setRowValues(1, values.data(), kLbParts) == Result::Ok && evaluate(model, steps) != 0);
    LIBERAFX_CHECK(model.view().vertices[0].position[1] == 0 && model.view().vertices[11].position[1] == 6);
    LIBERAFX_CHECK(model.setRowValues(1, values.data(), kLbParts) == Result::Ok && evaluate(model, steps) == 0);
    const auto before = allocations.load();
    for (auto frame = 1; frame <= 10; ++frame)
    {
        values[16 + 1] = static_cast<float>(frame);
        LIBERAFX_CHECK(model.setRowValues(1, values.data(), kLbParts) == Result::Ok && evaluate(model, steps) != 0);
    }
    LIBERAFX_CHECK(allocations.load() == before);
    // A value that does not differ still comes from the step.
    steps[1].modifier.values[0] = 3;
    LIBERAFX_CHECK(evaluate(model, steps) != 0 && model.view().vertices[0].position[0] == 3 && model.view().vertices[11].position[1] == 6);

    // An attribute with a number for each vertex has a row for each, and one that the mesh does not have is 0.
    steps[1].rowColumns = {1, {3}};
    LIBERAFX_CHECK(create(steps, set).rows(1).count == kLbParts * kLbCorners);
    steps[1].rowColumns = {1, {9}};
    const auto none = create(steps, set);
    LIBERAFX_CHECK(none.rows(1).count == 1 && none.rows(1).values[0] == 0);
    steps[1].modifier.flags &= ~static_cast<std::uint32_t>(LIBERA_MOD_ENABLED);
    LIBERAFX_CHECK(create(steps, set).rows(1).count == 0);
}

// Three squares on the four corners of a plane: each copy has a number and the place it stands on.
static void copies()
{
    const auto set = squares();
    auto steps = Steps{meshOf(set), Step{}, Step{}, transform(2)};
    steps[1].operation = Operation::Shape;
    auto& points = steps[1].shape;
    points.version = LIBERA_PROCEDURAL_VERSION;
    points.shape = LIBERA_SHAPE_PLANE;
    points.segmentsU = points.segmentsV = 1;
    points.size[0] = points.size[1] = points.size[2] = 8;
    points.sweepDegrees = 360;
    points.turns = 1;
    points.tubeRadius = .1f;
    steps[2].operation = Operation::CopyToPoints;
    steps[2].inputCount = 2;
    steps[2].inputs[0] = 0;
    steps[2].inputs[1] = 1;
    steps[2].copies.align = 0;
    steps[2].copies.copyColumn = 5;
    steps[2].copies.centerColumn = 7;
    steps[3].varies = 1u << 1;
    steps[3].rowColumns = {3, {1, 5, 7}};
    auto model = create(steps, set);
    const auto rows = model.rows(3);
    const auto made = kLbParts * kLbCorners;
    const auto count = model.view().vertexCount / made;
    LIBERAFX_CHECK(count == 4 && rows.count == count * kLbParts && rows.columns == 3); // the squares of a copy keep their numbers
    const auto places = create({steps[1]}, set);
    for (auto copy = 0u; copy < count; ++copy)
    {
        const auto* center = model.userColumn(7) + std::size_t{copy} * made * 4;
        const auto corners = places.view();
        LIBERAFX_CHECK(std::any_of(corners.vertices, corners.vertices + corners.vertexCount,
            [&](const LiberaProceduralModelVertex& corner) { return std::memcmp(corner.position, center, 3 * sizeof(float)) == 0; }));
        for (auto vertex = copy * made; vertex < (copy + 1) * made; ++vertex)
        {
            LIBERAFX_CHECK(model.userColumn(5)[vertex * 4] == static_cast<float>(copy) && std::equal(center, center + 4, model.userColumn(7) + vertex * 4));
            LIBERAFX_CHECK(model.userColumn(1)[vertex * 4] == static_cast<float>(vertex % made / kLbCorners));
        }
    }
    // The second copy goes up alone.
    evaluate(model, steps);
    const auto still = std::vector<LiberaProceduralModelVertex>(model.view().vertices, model.view().vertices + model.view().vertexCount);
    auto values = Values(std::size_t{rows.count} * 16);
    for (auto row = 0u; row < rows.count; ++row)
    {
        std::copy_n(steps[3].modifier.values, 16, values.begin() + row * 16);
        values[row * 16 + 1] = rows.values[row * 12 + 4] == 1 ? 3.0f : 0.0f;
    }
    LIBERAFX_CHECK(model.setRowValues(3, values.data(), rows.count) == Result::Ok && evaluate(model, steps) != 0);
    for (auto vertex = 0u; vertex < model.view().vertexCount; ++vertex)
    {
        LIBERAFX_CHECK(model.view().vertices[vertex].position[1] == still[vertex].position[1] + (vertex / made == 1 ? 3.0f : 0.0f));
    }

    // Copies of a shape, which has no attributes, through a thickness and a Merge with a mesh that has others.
    auto plain = Steps{steps[1], steps[1], steps[2], modifier(LIBERA_MOD_SOLIDIFY, 2), meshOf(set), Step{}};
    plain[3].modifier.flags = LIBERA_MOD_ENABLED;
    plain[3].modifier.values[0] = .2f;
    plain[5].operation = Operation::Merge;
    plain[5].inputCount = 2;
    plain[5].inputs[0] = 3;
    plain[5].inputs[1] = 4;
    const auto merged = create(plain, set);
    LIBERAFX_CHECK(merged.userColumns().size() == 8 && merged.userColumn(5)[0] == 0 && merged.userColumn(5)[(merged.view().vertexCount - 1) * 4] == 0);
    LIBERAFX_CHECK(merged.userColumn(1)[0] == 0 && merged.userColumn(1)[(merged.view().vertexCount - 1) * 4] == kLbParts - 1);

    // Nobody reads them: nothing is stored.
    plain.resize(3);
    plain[2].copies.copyColumn = plain[2].copies.centerColumn = -1;
    const auto unread = create(plain, set);
    LIBERAFX_CHECK(unread.userColumns().empty());
    plain[2].copies.copyColumn = 5;
    LIBERAFX_CHECK(create(plain, set).statistics().planBytes >= unread.statistics().planBytes + unread.view().vertexCount * 16);
}

static void refusals()
{
    const auto set = squares();
    auto good = Steps{meshOf(set), transform(0)};
    good[1].varies = 1u << 4;
    good[1].rowColumns = {1, {1}};
    const auto refuses = [&](auto change)
    {
        auto steps = good;
        change(steps[1]);
        auto counts = Counts{};
        auto failure = Failure{};
        LIBERAFX_CHECK(predict(steps.data(), 2, {}, counts, &failure) != Result::Ok && failure.step == 1);
    };
    refuses([](Step& step) { step.rowColumns = {}; });
    refuses([](Step& step) { step.varies = 0; });
    refuses([](Step& step) { step.varies = 1u << 15; });
    refuses([](Step& step) { step.rowColumns = {1, {kLbRowColor + 1}}; });
    refuses([](Step& step) { step.rowColumns = {1, {liberafx::point_set::kLbMaxUserColumns}}; }); // between the user columns and UV0
    refuses([](Step& step) { step.rowColumns = {2, {3, 1}}; });
    refuses([](Step& step) { step.rowColumns = {2, {1, 1}}; });
    refuses([](Step& step) { step.rowColumns = {1, {1, 3}}; }); // more places than it says
    refuses([](Step& step) { step.rowColumns.count = kLbMaxRowColumns + 1; });
    refuses([](Step& step) { step.modifier.flags &= ~static_cast<std::uint32_t>(LIBERA_MOD_ANIMATED); });
    for (const auto kind : {LIBERA_MOD_MIRROR, LIBERA_MOD_ARRAY, LIBERA_MOD_SUBDIVIDE, LIBERA_MOD_SOLIDIFY})
    {
        refuses([=](Step& step) { step.modifier.kind = static_cast<std::uint32_t>(kind); });
    }

    auto model = create(good, set);
    auto values = valuesOf(good[1]);
    LIBERAFX_CHECK(model.setRowValues(1, values.data(), kLbParts - 1) == Result::InvalidArgument);
    LIBERAFX_CHECK(model.setRowValues(0, values.data(), kLbParts) == Result::InvalidArgument);
    LIBERAFX_CHECK(model.setRowValues(1, nullptr, kLbParts) == Result::InvalidArgument);
    values[0] = std::numeric_limits<float>::quiet_NaN(); // not one of `varies`: nobody looks at it
    LIBERAFX_CHECK(model.setRowValues(1, values.data(), kLbParts) == Result::Ok);
    values[4] = values[0];
    LIBERAFX_CHECK(model.setRowValues(1, values.data(), kLbParts) == Result::NonFinite);
    evaluate(model, good);
}


// Four curves of two knots to a bent one, one of them without knots, each a part. User column 2 has the number of the part, column 4 its place.
struct Lines {
    std::vector<liberafx::point_set::CurveKnot> knots;
    std::vector<std::uint32_t> counts{2, 3, 0, 4};
    std::vector<std::uint8_t> closed{0, 0, 0, 1};
};

static auto lines() -> Lines
{
    auto out = Lines{};
    const float places[9][3]{{0, 0, 0}, {0, 2, 0}, {1, 0, 0}, {2, 1, 0}, {3, 0, 1}, {5, 0, 0}, {6, 0, 0}, {6, 1, 0}, {5, 1, 0}};
    for (const auto& place : places)
    {
        auto knot = liberafx::point_set::CurveKnot{};
        std::copy_n(place, 3, knot.position);
        std::fill_n(knot.scale, 3, 1.0f);
        knot.up[2] = -1;
        out.knots.push_back(knot);
    }
    return out;
}

static auto sweepOf(const PointSet& set) -> Step
{
    auto out = Step{};
    out.operation = Operation::Sweep;
    out.sweep.path = SweepPath::Given;
    out.sweep.segments = 6;
    out.sweep.sides = 5;
    out.sweep.capped = 1;
    out.sweep.tileLength = .5f;
    out.sweep.animated = 3;
    for (auto i = 0u; i < kLbSweepCurveSamples; ++i)
    {
        const auto part = static_cast<float>(i) / (kLbSweepCurveSamples - 1);
        out.sweep.radiusCurve[i] = 1 - part / 2;
        out.sweep.twistCurve[i] = part;
    }
    LIBERAFX_CHECK(describeCurves(set, out.sweep) == Result::Ok);
    return out;
}

static auto create(const Step& step, const PointSet& set) -> Instance
{
    auto points = Points{};
    points.curve = &set;
    auto plan = Plan{};
    auto counts = Counts{};
    auto out = Instance{};
    LIBERAFX_CHECK(Plan::create(&step, 1, {}, plan, nullptr, &points, 1) == Result::Ok && predict(&step, 1, {}, counts) == Result::Ok);
    LIBERAFX_CHECK(Instance::create(plan, out) == Result::Ok);
    LIBERAFX_CHECK(out.statistics().planBytes + out.statistics().instanceBytes <= counts.retainedBytes);
    return out;
}

// A Sweep whose radius, twist, start and end differ from curve to curve: the skin of each is that of the curve alone with its numbers.
static void curves()
{
    using liberafx::point_set::CurveParts;
    using liberafx::point_set::CurveType;
    const auto given = lines();
    for (const auto type : {CurveType::CatmullRom, CurveType::Bezier}) // smooth, and with corners
    {
        auto all = PointSet{};
        LIBERAFX_CHECK(all.configureCurves(given.knots.data(), given.counts.data(), given.closed.data(), 4, type) == Result::Ok);
        auto parts = CurveParts{};
        parts.first = {0, 1, 2, 3, 4};
        parts.columns.push_back({2, false, {{0, 0, 0, 0}, {1, 0, 0, 0}, {2, 0, 0, 0}, {3, 0, 0, 0}}});
        parts.columns.push_back({4, true, {{0, 0, 0, .5f}, {1, 0, .5f, 1}, {0, 0, 0, 0}, {5, 0, 1, 1}}});
        LIBERAFX_CHECK(all.setCurveParts(parts) == Result::Ok);
        for (const auto tile : {0u, 1u})
        {
            auto step = sweepOf(all);
            LIBERAFX_CHECK(step.sweep.strips == 3 && step.sweep.columns == 5 && (step.sweep.corners != 0) == (type == CurveType::Bezier));
            step.sweep.tile = tile;
            step.varies = 15;
            step.rowColumns = {1, {2}};
            auto model = create(step, all);
            const auto rows = model.rows(0);
            LIBERAFX_CHECK(rows.count == 3 && rows.columns == 1 && rows.values[0] == 0 && rows.values[4] == 1 && rows.values[8] == 3);
            const float numbers[3][4]{{.1f, 0, 0, 1}, {.2f, 90, .25f, .5f}, {.05f, -30, .5f, .9f}};
            auto values = Values(3 * 16);
            for (auto row = 0u; row < 3; ++row)
            {
                std::copy_n(numbers[row], 4, values.begin() + row * 16);
            }
            LIBERAFX_CHECK(model.setRowValues(0, values.data(), 3) == Result::Ok && evaluate(model, {step}) != 0);
            const auto whole = model.view();
            auto vertex = 0u, curve = 0u, knot = 0u;
            for (auto strip = 0u; strip < 4; knot += given.counts[strip++])
            {
                if (given.counts[strip] == 0)
                {
                    continue;
                }
                auto one = PointSet{};
                LIBERAFX_CHECK(one.configureCurve(given.knots.data() + knot, given.counts[strip], type, given.closed[strip] != 0) == Result::Ok);
                auto alone = sweepOf(one);
                alone.sweep.tile = tile;
                std::copy_n(numbers[curve++], 4, alone.sweep.values);
                const auto other = create(alone, one);
                const auto expected = other.view();
                for (auto i = 0u; i < expected.vertexCount; ++i)
                {
                    const auto &x = whole.vertices[vertex + i], &y = expected.vertices[i];
                    LIBERAFX_CHECK(std::memcmp(x.position, y.position, sizeof(x.position)) == 0 && std::memcmp(x.normal, y.normal, sizeof(x.normal)) == 0);
                    LIBERAFX_CHECK(x.uv[0] == y.uv[0] && std::abs(x.uv[1] - y.uv[1]) < 4.e-6f);
                    // The skin has the attributes of its curve.
                    LIBERAFX_CHECK(model.userColumn(2)[(vertex + i) * 4] == static_cast<float>(strip));
                    LIBERAFX_CHECK(model.userColumn(4)[(vertex + i) * 4] >= 0 && model.userColumn(4)[(vertex + i) * 4] <= 1);
                }
                vertex += expected.vertexCount;
            }
            LIBERAFX_CHECK(vertex == whole.vertexCount && model.userColumn(3) == nullptr);
            // The place of the second line goes from 0 at its first ring to 1 at its last one.
            const auto second = create(sweepOf(all), all);
            LIBERAFX_CHECK(std::any_of(second.userColumn(4), second.userColumn(4) + std::size_t{second.view().vertexCount} * 4, [](float value) { return value == 1; }));
            const auto before = allocations.load();
            for (auto frame = 1; frame <= 10; ++frame)
            {
                values[16 + 3] = .5f + static_cast<float>(frame) * .01f;
                LIBERAFX_CHECK(model.setRowValues(0, values.data(), 3) == Result::Ok && evaluate(model, {step}) != 0);
            }
            LIBERAFX_CHECK(allocations.load() - before <= 10); // the list of steps of this test
            values[16] = std::numeric_limits<float>::infinity();
            LIBERAFX_CHECK(model.setRowValues(0, values.data(), 3) == Result::NonFinite);
        }
        // By two attributes, one of them far behind the sixteenth.
        parts.columns[1] = {300, false, {{7, 0, 0, 0}, {8, 0, 0, 0}, {0, 0, 0, 0}, {9, 0, 0, 0}}};
        LIBERAFX_CHECK(all.setCurveParts(parts) == Result::Ok);
        auto both = sweepOf(all);
        both.varies = 1;
        both.rowColumns = {2, {2, 300}};
        const auto two = create(both, all);
        const auto pairs = two.rows(0);
        LIBERAFX_CHECK(pairs.count == 3 && pairs.columns == 2 && pairs.values[4] == 7 && pairs.values[8 + 4] == 8 && pairs.values[16] == 3 && pairs.values[16 + 4] == 9);

        // Only numbers that may change, only on curves that stay, and only by user columns.
        const auto refused = [&](auto change)
        {
            auto step = sweepOf(all);
            step.varies = 15;
            step.rowColumns = {1, {2}};
            change(step);
            auto counts = Counts{};
            return predict(&step, 1, {}, counts) == Result::InvalidArgument;
        };
        LIBERAFX_CHECK(!refused([](Step&) {}));
        LIBERAFX_CHECK(refused([](Step& step) { step.sweep.animated = 1; }) && refused([](Step& step) { step.sweep.animated = 2; }));
        LIBERAFX_CHECK(refused([](Step& step) { step.varies = 16; }) && refused([](Step& step) { step.rowColumns = {}; }));
        LIBERAFX_CHECK(refused([](Step& step) { step.rowColumns = {1, {kLbRowUv0}}; }));
        LIBERAFX_CHECK(refused([](Step& step) { step.sweep.path = SweepPath::Line; step.sweep.strips = 1; step.sweep.closed = step.sweep.corners = step.sweep.columns = 0; }));
    }
}
}

int main()
{
    rows_tests::eachPart();
    rows_tests::farColumns();
    rows_tests::rowsAndWork();
    rows_tests::copies();
    rows_tests::curves();
    rows_tests::refusals();
    std::cout << "geometry plan rows tests passed" << std::endl;
    return 0;
}
