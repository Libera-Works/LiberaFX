// #192: the PointSet step of a geometry plan: an imported mesh keeps everything it came with while no step moves a point, and
// its hard edges, seams and columns after that.
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "../TestCheck.h"
#include <algorithm>
#include <array>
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
    ++allocations;
    if (auto* data = std::malloc(bytes == 0 ? 1 : bytes))
    {
        return data;
    }
    throw std::bad_alloc();
}
void operator delete(void* data) noexcept { std::free(data); }
void operator delete(void* data, std::size_t) noexcept { std::free(data); }

namespace point_set_step_tests {

using namespace liberafx::geometry_plan;
using liberafx::Result;
using liberafx::point_set::PointSet;
using Steps = std::vector<Step>;

struct Source {
    std::vector<LiberaProceduralModelVertex> vertices;
    std::vector<std::uint32_t> indices;
    PointSet set;
    void configure()
    {
        auto view = LiberaProceduralModelView{};
        view.vertices = vertices.data(); view.vertexCount = static_cast<std::uint32_t>(vertices.size());
        view.indices = indices.data(); view.indexCount = static_cast<std::uint32_t>(indices.size());
        LIBERAFX_CHECK(set.configure(view) == Result::Ok);
    }
};

static auto near(float a, float b) -> bool { return std::abs(a - b) < 1.e-4f; }

static auto sameVector(const float* a, const float* b, std::uint32_t count = 3) -> bool
{
    for (auto i = 0u; i < count; ++i)
    {
        if (!near(a[i], b[i]))
        {
            return false;
        }
    }
    return true;
}

// A cube of one metre as importers give it: four vertices a face, hard edges; each face is a triangle pair of section 0 (the
// first three faces) or 1. Every column has a value of its own.
static auto cube() -> Source
{
    auto out = Source{};
    for (auto face = 0u; face < 6; ++face)
    {
        const auto axis = face / 2;
        const auto sign = face % 2 == 0 ? 1.0f : -1.0f;
        for (auto corner = 0u; corner < 4; ++corner)
        {
            auto vertex = LiberaProceduralModelVertex{};
            const auto a = corner == 1 || corner == 2 ? .5f : -.5f, b = corner >= 2 ? .5f : -.5f;
            vertex.position[axis] = sign * .5f;
            vertex.position[(axis + 1) % 3] = a;
            vertex.position[(axis + 2) % 3] = b * sign;
            vertex.normal[axis] = sign;
            vertex.uv[0] = a + .5f; vertex.uv[1] = b + .5f;
            vertex.uv2[0] = (face + a + .5f) / 6; vertex.uv2[1] = .25f;
            const auto number = static_cast<float>(face * 4 + corner);
            const float color[]{number / 24, 1 - number / 24, .5f, .75f};
            std::copy_n(color, 4, vertex.color);
            out.vertices.push_back(vertex);
        }
        for (const auto corner : {0u, 1u, 2u, 0u, 2u, 3u})
        {
            out.indices.push_back(face * 4 + corner);
        }
    }
    out.configure();
    const std::uint32_t first[]{0, 6};
    LIBERAFX_CHECK(out.set.setSections(first, 2) == Result::Ok);
    auto columns = std::vector<std::vector<float>>(3);
    for (auto i = 0; i < 24 * 4; ++i)
    {
        columns[2].push_back(static_cast<float>(i));
    }
    LIBERAFX_CHECK(out.set.setUserColumns(columns) == Result::Ok);
    return out;
}

static auto pointSet(const PointSet& set) -> Step
{
    auto out = Step{};
    out.operation = Operation::PointSet;
    LIBERAFX_CHECK(describeMesh(set, out.mesh) == Result::Ok);
    return out;
}

static auto on(Operation operation, std::uint32_t input) -> Step
{
    auto out = Step{};
    out.operation = operation;
    out.inputCount = 1;
    out.inputs[0] = input;
    return out;
}

static auto modifier(std::uint32_t kind, std::uint32_t input, std::uint32_t count = 1) -> Step
{
    auto out = on(Operation::Modifier, input);
    out.modifier.kind = kind;
    out.modifier.flags = LIBERA_MOD_ENABLED;
    out.modifier.count = count;
    return out;
}

static auto merge(std::uint32_t a, std::uint32_t b) -> Step
{
    auto out = on(Operation::Merge, a);
    out.inputCount = 2;
    out.inputs[1] = b;
    return out;
}

static auto box(std::uint32_t flags = 0) -> Step
{
    auto out = Step{};
    out.shape = {1, LIBERA_SHAPE_BOX, 1, 1, {1, 1, 1}, .5f, 360, 1, .1f, 0, flags, {0, 0, 0}, 0, 0, 0, 0};
    return out;
}

static auto create(const Steps& steps, const PointSet& set) -> Instance
{
    auto points = Points{};
    points.mesh = &set;
    auto plan = Plan{};
    auto failure = Failure{};
    auto counts = Counts{};
    const auto count = static_cast<std::uint32_t>(steps.size());
    const auto status = Plan::create(steps.data(), count, {}, plan, &failure, &points, 1);
    if (status != Result::Ok)
    {
        std::cout << "problem " << static_cast<int>(failure.problem) << " step " << failure.step << std::endl;
    }
    LIBERAFX_CHECK(status == Result::Ok);
    LIBERAFX_CHECK(predict(steps.data(), count, {}, counts) == Result::Ok);
    auto out = Instance{};
    LIBERAFX_CHECK(Instance::create(plan, out) == Result::Ok);
    LIBERAFX_CHECK(out.view().vertexCount <= counts.vertices && out.view().indexCount <= counts.indices);
    LIBERAFX_CHECK(out.statistics().planBytes + out.statistics().instanceBytes <= counts.retainedBytes);
    return out;
}

static auto sameVertex(const LiberaProceduralModelVertex& a, const LiberaProceduralModelVertex& b) -> bool
{
    return sameVector(a.position, b.position) && sameVector(a.normal, b.normal) && sameVector(a.uv, b.uv, 2) &&
        sameVector(a.uv2, b.uv2, 2) && sameVector(a.color, b.color, 4);
}

static void asItCame()
{
    const auto source = cube();
    const auto instance = create({pointSet(source.set)}, source.set);
    const auto view = instance.view();
    LIBERAFX_CHECK(view.vertexCount == 24 && view.indexCount == 36);
    LIBERAFX_CHECK(std::memcmp(view.indices, source.indices.data(), 36 * 4) == 0);
    for (auto i = 0u; i < 24; ++i)
    {
        LIBERAFX_CHECK(sameVertex(view.vertices[i], source.vertices[i]));
        const auto* t = view.vertices[i].tangent;
        const auto* n = view.vertices[i].normal;
        LIBERAFX_CHECK(near(t[0] * t[0] + t[1] * t[1] + t[2] * t[2], 1) && near(t[0] * n[0] + t[1] * n[1] + t[2] * n[2], 0));
    }
    LIBERAFX_CHECK(instance.sections() != nullptr && instance.sections()[5] == 0 && instance.sections()[6] == 1);
    LIBERAFX_CHECK(instance.userColumn(0) == nullptr && instance.userColumn(3) == nullptr);
    LIBERAFX_CHECK(instance.userColumn(2) != nullptr && instance.userColumn(2)[95] == 95);
    LIBERAFX_CHECK(near(view.boundsMin[0], -.5f) && near(view.boundsMax[2], .5f) && view.pivot[1] == 0);
    const auto rule = pointSet(source.set).mesh;
    LIBERAFX_CHECK(rule.points == 24 && rule.triangles == 12 && rule.columns == 3 && rule.places == 8 && rule.boundary == 0);
}

// Normals that no triangle would make stay as they are, through Group and Keep too.
static void keptNormals()
{
    auto source = cube();
    for (auto& vertex : source.vertices)
    {
        const auto length = std::sqrt(.75f);
        for (auto axis = 0; axis < 3; ++axis)
        {
            vertex.normal[axis] = vertex.position[axis] / length;
        }
    }
    source.configure();
    const std::uint32_t first[]{0, 6};
    LIBERAFX_CHECK(source.set.setSections(first, 2) == Result::Ok);
    auto group = on(Operation::Group, 0);
    group.group = 0;
    group.rule.domain = GroupDomain::Triangle;
    group.rule.test = GroupTest::Every;
    group.rule.first = 4; // triangles 4 to 7: one face of each section
    group.rule.every = 100;
    group.rule.run = 4;
    auto keep = on(Operation::Keep, 1);
    keep.group = 0;
    const auto instance = create({pointSet(source.set), group, keep}, source.set);
    const auto view = instance.view();
    LIBERAFX_CHECK(view.vertexCount == 8 && view.indexCount == 12);
    for (auto i = 0u; i < 8; ++i)
    {
        LIBERAFX_CHECK(sameVertex(view.vertices[i], source.vertices[8 + i]));
    }
    LIBERAFX_CHECK(instance.sections()[1] == 0 && instance.sections()[2] == 1);
    // One place, one normal: the whole cube is smooth, also after a step that moves it.
    auto turn = modifier(LIBERA_MOD_TRANSFORM, 0);
    turn.modifier.values[0] = 2;
    turn.modifier.values[6] = turn.modifier.values[7] = turn.modifier.values[8] = 1;
    const auto moved = create({pointSet(source.set), turn}, source.set);
    for (auto i = 0u; i < 24; ++i)
    {
        for (auto j = 0u; j < i; ++j)
        {
            if (sameVector(source.vertices[i].position, source.vertices[j].position))
            {
                LIBERAFX_CHECK(sameVector(moved.view().vertices[i].normal, moved.view().vertices[j].normal));
            }
        }
    }
}

// After a step that moves points the normals come from the triangles, and the cube's edges stay hard.
static void movedNormals()
{
    const auto source = cube();
    auto turn = modifier(LIBERA_MOD_TRANSFORM, 0);
    turn.modifier.values[5] = 90; // about Z: +X becomes +Y
    turn.modifier.values[6] = turn.modifier.values[7] = turn.modifier.values[8] = 1;
    const auto instance = create({pointSet(source.set), turn}, source.set);
    const auto view = instance.view();
    LIBERAFX_CHECK(view.vertexCount == 24);
    for (auto i = 0u; i < 24; ++i)
    {
        const auto* before = source.vertices[i].normal;
        const float wanted[]{-before[1], before[0], before[2]};
        LIBERAFX_CHECK(sameVector(view.vertices[i].normal, wanted));
        LIBERAFX_CHECK(sameVector(view.vertices[i].color, source.vertices[i].color, 4) && sameVector(view.vertices[i].uv2, source.vertices[i].uv2, 2));
    }
    LIBERAFX_CHECK(instance.sections()[11] == 1 && instance.userColumn(2)[7] == 7);
}

static void columnsFollow()
{
    {
        // #356: a column past the sixteenth comes through, and the plan holds no more than it says.
        auto wide = cube();
        auto columns = std::vector<std::vector<float>>(41);
        columns[40].assign(24 * 4, 7.0f);
        LIBERAFX_CHECK(wide.set.setUserColumns(columns) == Result::Ok);
        const auto instance = create({pointSet(wide.set), modifier(LIBERA_MOD_SUBDIVIDE, 0)}, wide.set);
        LIBERAFX_CHECK(near(instance.userColumn(40)[24 * 4], 7));
    }
    const auto source = cube();
    const auto first = pointSet(source.set);
    {
        auto array = modifier(LIBERA_MOD_ARRAY, 0, 3);
        array.modifier.values[0] = 2;
        array.modifier.values[6] = array.modifier.values[7] = array.modifier.values[8] = 1;
        const auto instance = create({first, array}, source.set);
        const auto view = instance.view();
        LIBERAFX_CHECK(view.vertexCount == 72);
        for (auto i = 0u; i < 72; ++i)
        {
            LIBERAFX_CHECK(sameVector(view.vertices[i].color, source.vertices[i % 24].color, 4));
            LIBERAFX_CHECK(sameVector(view.vertices[i].uv2, source.vertices[i % 24].uv2, 2) && instance.userColumn(2)[i * 4] == static_cast<float>(i % 24 * 4));
        }
        LIBERAFX_CHECK(instance.sections()[12 + 5] == 0 && instance.sections()[24 + 6] == 1);
    }
    {
        const auto instance = create({first, modifier(LIBERA_MOD_SUBDIVIDE, 0)}, source.set);
        const auto view = instance.view();
        LIBERAFX_CHECK(view.vertexCount == 24 + 30 && view.indexCount == 48 * 3);
        const auto& a = source.vertices[0];
        const auto& b = source.vertices[1];
        const auto& middle = view.vertices[24]; // of the first edge
        LIBERAFX_CHECK(near(middle.color[0], (a.color[0] + b.color[0]) / 2) && near(middle.uv2[0], (a.uv2[0] + b.uv2[0]) / 2));
        LIBERAFX_CHECK(sameVector(middle.normal, a.normal) && instance.userColumn(2)[24 * 4] == 2);
        LIBERAFX_CHECK(instance.sections()[23] == 0 && instance.sections()[24] == 1);
    }
    {
        // One face: Solidify closes its four open edges, whose walls take the colour of their corner.
        auto group = on(Operation::Group, 0);
        group.group = 0;
        group.rule.domain = GroupDomain::Triangle;
        group.rule.test = GroupTest::Every;
        group.rule.first = 6;
        group.rule.every = 100;
        group.rule.run = 2;
        auto keep = on(Operation::Keep, 1);
        keep.group = 0;
        auto solidify = modifier(LIBERA_MOD_SOLIDIFY, 2);
        solidify.modifier.values[0] = .1f;
        const auto instance = create({first, group, keep, solidify}, source.set);
        const auto view = instance.view();
        LIBERAFX_CHECK(view.vertexCount == 8 + 16 && view.indexCount == (4 + 8) * 3);
        for (auto i = 8u; i < 24; ++i)
        {
            auto found = false;
            for (auto corner = 12u; corner < 16; ++corner)
            {
                found = found || sameVector(view.vertices[i].color, source.vertices[corner].color, 4);
            }
            LIBERAFX_CHECK(found);
        }
        for (auto i = 0u; i < 12; ++i)
        {
            LIBERAFX_CHECK(instance.sections()[i] == 1);
        }
    }
    {
        // A shape beside it: white, UV1 like UV0, section 0, zeros in the user column.
        const auto instance = create({first, box(), merge(0, 1), merge(1, 0)}, source.set); // the last one is the result
        const auto view = instance.view();
        const auto shape = view.vertexCount - 24;
        LIBERAFX_CHECK(shape == 24);
        for (auto i = 0u; i < shape; ++i)
        {
            const float white[]{1, 1, 1, 1};
            const auto& vertex = view.vertices[i];
            LIBERAFX_CHECK(sameVector(vertex.color, white, 4) && sameVector(vertex.uv, vertex.uv2, 2) && instance.userColumn(2)[i * 4 + 1] == 0);
            const auto* n = vertex.normal;
            LIBERAFX_CHECK(near(n[0] * n[0] + n[1] * n[1] + n[2] * n[2], 1));
            LIBERAFX_CHECK(sameVertex(view.vertices[shape + i], source.vertices[i]));
        }
        LIBERAFX_CHECK(instance.sections()[11] == 0 && instance.sections()[12 + 5] == 0 && instance.sections()[12 + 6] == 1);
    }
}

// A wired Transform moves it without taking memory; a model beside a changing shape keeps its own normals.
static void whilePlaying()
{
    const auto source = cube();
    auto points = Points{};
    points.mesh = &source.set;
    auto turn = modifier(LIBERA_MOD_TRANSFORM, 0);
    turn.modifier.flags |= LIBERA_MOD_ANIMATED;
    turn.modifier.values[6] = turn.modifier.values[7] = turn.modifier.values[8] = 1;
    auto steps = Steps{pointSet(source.set), turn, merge(0, 1)};
    auto plan = Plan{};
    auto instance = Instance{};
    LIBERAFX_CHECK(Plan::create(steps.data(), 3, {}, plan, nullptr, &points, 1) == Result::Ok && Instance::create(plan, instance) == Result::Ok);
    auto changed = std::uint32_t{};
    LIBERAFX_CHECK(instance.evaluate(steps.data(), 3, 0, changed) == Result::Ok);
    steps[1].modifier.values[0] = 3;
    steps[1].modifier.values[5] = 90;
    const auto before = allocations.load();
    LIBERAFX_CHECK(instance.evaluate(steps.data(), 3, 1, changed) == Result::Ok);
    LIBERAFX_CHECK(allocations.load() == before && (changed & LIBERA_PROCEDURAL_CHANGED_VERTICES) != 0);
    const auto view = instance.view();
    for (auto i = 0u; i < 24; ++i)
    {
        const auto* n = source.vertices[i].normal;
        const float turned[]{-n[1], n[0], n[2]};
        LIBERAFX_CHECK(sameVertex(view.vertices[i], source.vertices[i]));
        LIBERAFX_CHECK(sameVector(view.vertices[24 + i].normal, turned) && sameVector(view.vertices[24 + i].color, source.vertices[i].color, 4));
    }
}

static auto definition(const Steps& steps, const PointSet& set) -> std::uint64_t { return create(steps, set).view().definitionId; }

static void sharing()
{
    const auto source = cube(), other = cube();
    const auto steps = Steps{pointSet(source.set)};
    const auto held = create(steps, source.set);
    const auto copy = source.set;
    LIBERAFX_CHECK(definition(steps, copy) == held.view().definitionId);
    LIBERAFX_CHECK(definition(steps, other.set) != held.view().definitionId);
    auto painted = source.set;
    LIBERAFX_CHECK(painted.setColors(std::vector<float>(24 * 4, .5f).data(), 24) == Result::Ok);
    const auto red = create(steps, painted);
    LIBERAFX_CHECK(red.view().definitionId != held.view().definitionId && near(red.view().vertices[3].color[0], .5f));
}

static void refusals()
{
    auto source = cube();
    auto rule = MeshRule{};
    rule.slot = 4;
    const auto refused = [&](const PointSet& set)
    {
        LIBERAFX_CHECK(describeMesh(set, rule) == Result::InvalidArgument && rule.slot == 4 && rule.points == 0);
        const auto step = pointSet(source.set);
        auto points = Points{};
        points.mesh = &set;
        auto plan = Plan{};
        auto failure = Failure{};
        LIBERAFX_CHECK(Plan::create(&step, 1, {}, plan, &failure, &points, 1) == Result::InvalidArgument && failure.problem == Problem::Points);
    };
    refused({});
    auto skinned = source.set;
    LIBERAFX_CHECK(skinned.setSkin(std::vector<std::uint16_t>(96).data(), std::vector<float>(96, 1.0f).data(), 1) == Result::Ok);
    refused(skinned);
    auto morphed = source.set;
    LIBERAFX_CHECK(morphed.setMorphs(std::vector<float>(24 * 6).data(), 1) == Result::Ok);
    refused(morphed);
    auto cloud = Source{};
    cloud.vertices = source.vertices;
    cloud.configure();
    refused(cloud.set);
    // More vertices than a model may have: known before anything is built.
    auto large = Source{};
    large.vertices.resize(LIBERA_PROCEDURAL_MAX_VERTICES + 1);
    large.indices = {0, 1, 2};
    large.configure();
    const auto step = pointSet(large.set);
    auto counts = Counts{};
    auto failure = Failure{};
    LIBERAFX_CHECK(predict(&step, 1, {}, counts, &failure) == Result::InsufficientWork && failure.problem == Problem::Limit);
}

}

int main()
{
    using namespace point_set_step_tests;
    asItCame();
    keptNormals();
    movedNormals();
    columnsFollow();
    whilePlaying();
    sharing();
    refusals();
    std::cout << "geometry plan point set tests passed" << std::endl;
    return 0;
}
