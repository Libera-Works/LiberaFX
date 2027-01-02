// #192: the geometry plan gives the bits of the procedural model it replaced for every chain, and branches, Merge, groups and
// partial runs do what docs/design/geometry-plan.md says.
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "../TestCheck.h"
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
    ++allocations;
    if (auto* data = std::malloc(bytes == 0 ? 1 : bytes))
    {
        return data;
    }
    throw std::bad_alloc();
}
void operator delete(void* data) noexcept { std::free(data); }
void operator delete(void* data, std::size_t) noexcept { std::free(data); }

namespace plan_tests {

using namespace liberafx::geometry_plan;
using liberafx::Result;
using Steps = std::vector<Step>;

static auto shape(std::uint32_t kind, std::uint32_t flags = LIBERA_PROCEDURAL_CAPPED | LIBERA_PROCEDURAL_TANGENTS) -> Step
{
    auto out = Step{};
    auto& d = out.shape;
    d.version = 1; d.shape = kind; d.segmentsU = 12; d.segmentsV = 5;
    d.size[0] = 1; d.size[1] = 1.5f; d.size[2] = .75f;
    d.innerRadius = .5f; d.sweepDegrees = 360; d.turns = 2; d.tubeRadius = .08f;
    d.flags = flags;
    return out;
}

static auto modifier(std::uint32_t kind, std::uint32_t input, std::uint32_t flags = 0) -> Step
{
    auto out = Step{};
    out.operation = Operation::Modifier;
    out.inputCount = 1;
    out.inputs[0] = input;
    auto& m = out.modifier;
    m.kind = kind; m.axis = 1; m.flags = LIBERA_MOD_ENABLED | flags;
    m.count = kind == LIBERA_MOD_ARRAY || kind == LIBERA_MOD_NOISE ? 3 : 1;
    m.seed = 7;
    m.values[0] = kind == LIBERA_MOD_TWIST || kind == LIBERA_MOD_BEND || kind == LIBERA_MOD_SWIRL ? 70 : .15f;
    if (kind == LIBERA_MOD_NOISE) { m.values[1] = 2; m.values[4] = .5f; }
    if (kind == LIBERA_MOD_WAVE) { m.values[1] = 2; }
    if (kind == LIBERA_MOD_TRANSFORM || kind == LIBERA_MOD_ARRAY)
    {
        m.values[1] = .4f; m.values[4] = 25;
        m.values[6] = m.values[7] = 1; m.values[8] = .9f;
    }
    return out;
}

static auto merge(std::initializer_list<std::uint32_t> inputs) -> Step
{
    auto out = Step{};
    out.operation = Operation::Merge;
    for (const auto input : inputs)
    {
        out.inputs[out.inputCount++] = input;
    }
    return out;
}

static auto group(std::uint32_t input, std::int32_t number, GroupDomain domain, GroupTest test) -> Step
{
    auto out = Step{};
    out.operation = Operation::Group;
    out.inputCount = 1;
    out.inputs[0] = input;
    out.group = number;
    out.rule.domain = domain;
    out.rule.test = test;
    return out;
}

static auto boxGroup(std::uint32_t input, std::int32_t number, GroupDomain domain, float fromY, float toY) -> Step
{
    auto out = group(input, number, domain, GroupTest::Box);
    const float low[3]{-100, fromY, -100}, high[3]{100, toY, 100};
    std::copy_n(low, 3, out.rule.minimum);
    std::copy_n(high, 3, out.rule.maximum);
    return out;
}

static auto keep(std::uint32_t input, std::int32_t number, std::uint32_t invert = 0) -> Step
{
    auto out = Step{};
    out.operation = Operation::Keep;
    out.inputCount = 1;
    out.inputs[0] = input;
    out.group = number;
    out.invertGroup = invert;
    return out;
}

static auto copies(std::uint32_t mesh, std::uint32_t points) -> Step
{
    auto out = Step{};
    out.operation = Operation::CopyToPoints;
    out.inputCount = 2;
    out.inputs[0] = mesh;
    out.inputs[1] = points;
    return out;
}

static auto copiesToGiven(std::uint32_t mesh, std::uint32_t number, std::uint32_t moving = 0) -> Step
{
    auto out = copies(mesh, 0);
    out.inputCount = 1;
    out.copies.source = PointSource::Given;
    out.copies.count = number;
    out.copies.moving = moving;
    return out;
}

static auto with(Step step, std::int32_t number, std::uint32_t invert = 0) -> Step
{
    step.group = number;
    step.invertGroup = invert;
    return step;
}

static auto count(const Steps& steps) -> std::uint32_t { return static_cast<std::uint32_t>(steps.size()); }

static auto create(const Steps& steps, const Points* points = nullptr, std::uint32_t sets = 0) -> Instance
{
    auto plan = Plan{};
    auto failure = Failure{};
    const auto status = Plan::create(steps.data(), count(steps), {}, plan, &failure, points, sets);
    if (status != Result::Ok)
    {
        std::cerr << "create failed: problem " << static_cast<int>(failure.problem) << " step " << failure.step << '\n';
    }
    LIBERAFX_CHECK(status == Result::Ok && failure.problem == Problem::None);
    auto out = Instance{};
    LIBERAFX_CHECK(Instance::create(plan, out) == Result::Ok);
    auto counts = Counts{};
    LIBERAFX_CHECK(predict(steps.data(), count(steps), {}, counts) == Result::Ok);
    const auto statistics = out.statistics();
    LIBERAFX_CHECK(out.view().vertexCount <= counts.vertices && out.view().indexCount <= counts.indices);
    LIBERAFX_CHECK(statistics.planBytes + statistics.instanceBytes <= counts.retainedBytes);
    return out;
}

static auto evaluate(Instance& instance, const Steps& steps, double time = 0) -> std::uint32_t
{
    auto changed = std::uint32_t{};
    LIBERAFX_CHECK(instance.evaluate(steps.data(), count(steps), time, changed) == Result::Ok);
    return changed;
}

static void same(const LiberaProceduralModelView& a, const LiberaProceduralModelView& b)
{
    LIBERAFX_CHECK(a.vertexCount == b.vertexCount && a.indexCount == b.indexCount);
    LIBERAFX_CHECK(std::memcmp(a.vertices, b.vertices, a.vertexCount * sizeof(*a.vertices)) == 0);
    LIBERAFX_CHECK(std::memcmp(a.indices, b.indices, a.indexCount * sizeof(*a.indices)) == 0);
    LIBERAFX_CHECK(std::memcmp(a.boundsMin, b.boundsMin, sizeof(a.boundsMin)) == 0);
    LIBERAFX_CHECK(std::memcmp(a.boundsMax, b.boundsMax, sizeof(a.boundsMax)) == 0);
    LIBERAFX_CHECK(std::memcmp(a.pivot, b.pivot, sizeof(a.pivot)) == 0);
}

// Every bit of a view, added to `hash`.
static void addView(std::uint64_t& hash, const LiberaProceduralModelView& view)
{
    const auto add = [&](const void* data, std::size_t bytes)
    {
        for (auto i = std::size_t{}; i < bytes; i += 4)
        {
            auto word = std::uint32_t{};
            std::memcpy(&word, static_cast<const std::uint8_t*>(data) + i, 4);
            hash = (hash ^ word) * 1099511628211ull;
        }
    };
    add(&view.vertexCount, 4);
    add(&view.indexCount, 4);
    add(view.vertices, view.vertexCount * sizeof(*view.vertices));
    add(view.indices, view.indexCount * sizeof(*view.indices));
    add(view.boundsMin, sizeof(view.boundsMin));
    add(view.boundsMax, sizeof(view.boundsMax));
    add(view.pivot, sizeof(view.pivot));
}

static constexpr auto kLbHashStart = std::uint64_t{14695981039346656037ull};

// The results of the procedural model this plan replaced (libera_procedural_model_create and _evaluate), taken before it
// was removed: one number for each shape, with and without caps and tangents, alone and with each modifier, and one for
// each 25 random chains with their moved frames. A failing test prints the new number. It means that packages draw their
// models differently from before. (#495 changed the smooth normals, and the numbers with them.)
static constexpr std::uint64_t kLbShapeResults[LIBERA_SHAPE_COUNT] = {
    15566402726955993554ull, 4408026226784778611ull, 9901996600455184279ull, 14336953384583427439ull,
    16570903903776961783ull, 8394998619194978910ull, 1987724428572188678ull, 6499942110319109914ull,
    15353729237428747024ull, 2915247125377777484ull, 7572290699504187895ull, 4152895383294882219ull,
    3742558245091649295ull, 13325025788937499405ull, 9852872585757747391ull, 3792045958941271679ull,
    5061939598344209461ull, 2260035689638602324ull, 13230511006077095355ull, 12952303333003816374ull,
    14107859880030279246ull, 16806228605911703028ull, 1748048934891659472ull, 5830276614245112740ull, 17647956291309755597ull, 8370374487803505197ull, 11455365072099475529ull};
static constexpr std::uint64_t kLbChainResults[] = {
    8355042887372915110ull, 12853173759425767823ull, 6782552049955703527ull, 7983558248728683013ull,
    487171701185271752ull, 10893372778857780654ull, 11740099239295114756ull, 3468478818472386586ull,
    15969695185152527819ull, 5646341116661516715ull, 7214414758292148217ull, 7652792443188902648ull,
    14241115148401243710ull, 4597072518124202653ull, 1844159502877293401ull, 13531236157268765181ull};

static void expect(std::uint64_t hash, std::uint64_t wanted, const char* what, unsigned index)
{
    if (hash != wanted)
    {
        std::cerr << what << ' ' << index << " gives " << hash << "ull\n";
    }
    LIBERAFX_CHECK(hash == wanted);
}

static void everyShapeAndModifier()
{
    for (auto kind = 0u; kind < LIBERA_SHAPE_COUNT; ++kind)
    {
        auto hash = kLbHashStart;
        for (const auto flags : {0u, 3u & (LIBERA_PROCEDURAL_CAPPED | LIBERA_PROCEDURAL_TANGENTS)})
        {
            const auto base = shape(kind, flags);
            addView(hash, create({base}).view());
            for (auto m = 0u; m < LIBERA_MOD_COUNT; ++m)
            {
                const auto steps = Steps{base, modifier(m, 0)};
                addView(hash, create(steps).view());
            }
        }
        expect(hash, kLbShapeResults[kind], "shape", kind);
    }
}

// Chains of modifiers with every flag, pivot and sign, at rest and with moving numbers.
static void randomChains()
{
    auto state = std::uint32_t{0x1234567u};
    const auto next = [&](std::uint32_t limit)
    {
        state = state * 1664525u + 1013904223u;
        return (state >> 8) % limit;
    };
    const auto unit = [&] { return static_cast<float>(next(1000)) / 1000.0f; };
    auto hash = kLbHashStart;
    for (auto round = 0; round < 400; ++round)
    {
        const auto live = round % 2 == 1;
        const auto flags = next(4); // drawn first, in statements: the order of a call's arguments is the compiler's choice
        const auto kind = next(LIBERA_SHAPE_KNOT + 1); // the shapes of the old results
        auto steps = Steps{shape(kind, flags)};
        steps[0].shape.segmentsU = 1 + next(8);
        steps[0].shape.segmentsV = 1 + next(4);
        steps[0].shape.pivotMode = next(LIBERA_PIVOT_VERTEX + 1);
        steps[0].shape.flags |= live && next(3) == 0 ? LIBERA_PROCEDURAL_ANIMATED_BASE : 0;
        for (auto i = next(7); i > 0; --i)
        {
            auto step = modifier(next(LIBERA_MOD_COUNT), count(steps) - 1);
            auto& m = step.modifier;
            m.axis = next(3);
            m.values[0] = m.kind == LIBERA_MOD_ROUND || m.kind == LIBERA_MOD_SOLIDIFY ? unit() * .3f : unit() - .5f;
            if (m.kind == LIBERA_MOD_TRANSFORM || m.kind == LIBERA_MOD_ARRAY)
            {
                for (auto axis = 6u; axis < 9; ++axis) { m.values[axis] = next(3) == 0 ? -.8f : .9f; }
                m.flags |= m.kind == LIBERA_MOD_ARRAY && next(2) == 0 ? LIBERA_MOD_RADIAL_ARRAY : 0;
                m.values[9] = unit(); m.values[10] = 360 * unit();
                m.count = m.kind == LIBERA_MOD_ARRAY ? 1 + next(3) : 1;
            }
            m.flags |= m.kind == LIBERA_MOD_MIRROR && next(2) == 0 ? LIBERA_MOD_MIRROR_KEEP_ORIGINAL : 0;
            if (next(3) == 0)
            {
                m.flags |= LIBERA_MOD_CUSTOM_PIVOT;
                m.values[12] = unit(); m.values[13] = unit(); m.values[14] = unit();
            }
            m.flags &= next(8) == 0 ? ~static_cast<std::uint32_t>(LIBERA_MOD_ENABLED) : ~0u;
            m.flags |= live && next(2) == 0 ? LIBERA_MOD_ANIMATED : 0;
            m.values[3] = live && (m.kind == LIBERA_MOD_WAVE || m.kind == LIBERA_MOD_NOISE) ? unit() : m.values[3];
            steps.push_back(step);
        }
        auto instance = create(steps);
        addView(hash, instance.view());
        for (auto frame = 1; live && frame < 4; ++frame)
        {
            for (auto& step : steps)
            {
                if ((step.modifier.flags & LIBERA_MOD_ANIMATED) != 0 && next(2) == 0)
                {
                    step.modifier.values[0] *= .75f;
                    step.modifier.values[7] = -step.modifier.values[7];
                }
            }
            if ((steps[0].shape.flags & LIBERA_PROCEDURAL_ANIMATED_BASE) != 0)
            {
                steps[0].shape.size[frame % 3] += .25f;
            }
            evaluate(instance, steps, frame * .37);
            addView(hash, instance.view());
        }
        if (round % 25 == 24)
        {
            expect(hash, kLbChainResults[round / 25], "chains", static_cast<unsigned>(round / 25));
            hash = kLbHashStart;
        }
    }
}

// `part` at vertex `firstVertex` and index `firstIndex` of `whole`.
static void contains(const LiberaProceduralModelView& whole, const LiberaProceduralModelView& part,
    std::uint32_t& firstVertex, std::uint32_t& firstIndex)
{
    LIBERAFX_CHECK(firstVertex + part.vertexCount <= whole.vertexCount && firstIndex + part.indexCount <= whole.indexCount);
    LIBERAFX_CHECK(std::memcmp(whole.vertices + firstVertex, part.vertices, part.vertexCount * sizeof(*part.vertices)) == 0);
    for (auto i = 0u; i < part.indexCount; ++i)
    {
        LIBERAFX_CHECK(whole.indices[firstIndex + i] == part.indices[i] + firstVertex);
    }
    firstVertex += part.vertexCount;
    firstIndex += part.indexCount;
}

static void branchesAndMerge()
{
    // One cylinder, bent on one branch and mirrored on the other, with the plain one between them.
    const auto steps = Steps{shape(LIBERA_SHAPE_CYLINDER), modifier(LIBERA_MOD_BEND, 0), modifier(LIBERA_MOD_MIRROR, 0),
        merge({1, 0, 2})};
    const auto merged = create(steps);
    auto vertex = 0u, index = 0u;
    contains(merged.view(), create({steps[0], steps[1]}).view(), vertex, index);
    contains(merged.view(), create({steps[0]}).view(), vertex, index);
    contains(merged.view(), create({steps[0], modifier(LIBERA_MOD_MIRROR, 0)}).view(), vertex, index);
    LIBERAFX_CHECK(vertex == merged.view().vertexCount && index == merged.view().indexCount);
    // The pivot is the first input's, and later modifiers see one mesh: both parts twist over the whole length.
    same(create({steps[0], merge({0})}).view(), create({steps[0]}).view());
    auto far = steps;
    far.push_back(modifier(LIBERA_MOD_SOLIDIFY, 3));
    far.push_back(modifier(LIBERA_MOD_SUBDIVIDE, 4));
    far.push_back(modifier(LIBERA_MOD_TWIST, 5));
    LIBERAFX_CHECK(create(far).view().vertexCount > merged.view().vertexCount * 2);
    // Steps the result does not read are checked, never run.
    auto spare = steps;
    spare.insert(spare.begin() + 3, modifier(LIBERA_MOD_TAPER, 0));
    same(create(spare).view(), merged.view());
}

static void groupsMoveTheirPart()
{
    for (const auto kind : {LIBERA_MOD_TWIST, LIBERA_MOD_BEND, LIBERA_MOD_TAPER, LIBERA_MOD_WAVE, LIBERA_MOD_SWIRL,
        LIBERA_MOD_NOISE, LIBERA_MOD_ROUND, LIBERA_MOD_INFLATE, LIBERA_MOD_TRANSFORM, LIBERA_MOD_MIRROR})
    {
        const auto base = shape(LIBERA_SHAPE_BOX);
        auto change = modifier(kind, 0);
        const auto plain = create({base}), moved = create({base, change});
        change.inputs[0] = 1;
        // A group of everything is the same as no group.
        for (const auto domain : {GroupDomain::Point, GroupDomain::Triangle})
        {
            const auto all = boxGroup(0, 3, domain, -100, 100);
            same(create({base, all, with(change, 3)}).view(), moved.view());
            auto still = create({base, all, with(change, 3, 1)});
            same(still.view(), plain.view());
        }
        // The upper part moves, the lower one stays, and no seam opens.
        const auto steps = Steps{base, boxGroup(0, 3, GroupDomain::Point, .1f, 100), with(change, 3)};
        const auto half = create(steps);
        const auto before = plain.view(), after = half.view();
        const auto upper = half.group(3);
        LIBERAFX_CHECK(upper.count == after.vertexCount && upper.domain == GroupDomain::Point);
        auto inside = 0, differ = 0;
        for (auto i = 0u; i < after.vertexCount; ++i)
        {
            const auto equal = std::memcmp(before.vertices[i].position, after.vertices[i].position, 12) == 0;
            LIBERAFX_CHECK(upper.values[i] == (before.vertices[i].position[1] >= .1f ? 1 : 0));
            LIBERAFX_CHECK(upper.values[i] != 0 || equal);
            inside += upper.values[i];
            differ += equal ? 0 : 1;
            for (auto j = 0u; j < i; ++j)
            {
                if (kind != LIBERA_MOD_WAVE && std::memcmp(before.vertices[i].position, before.vertices[j].position, 12) == 0)
                {
                    LIBERAFX_CHECK(std::memcmp(after.vertices[i].position, after.vertices[j].position, 12) == 0);
                }
            }
        }
        LIBERAFX_CHECK(inside > 0 && inside < static_cast<int>(after.vertexCount) && differ > 0);
    }
}

static auto total(const Group& group) -> std::uint32_t
{
    auto out = 0u;
    for (auto i = 0u; i < group.count; ++i)
    {
        LIBERAFX_CHECK(group.values[i] <= 1);
        out += group.values[i];
    }
    return out;
}

static void groupTests()
{
    const auto base = shape(LIBERA_SHAPE_BOX);
    const auto make = [&](Step first, Step second)
    {
        first.inputs[0] = 0;
        second.inputs[0] = 1;
        auto instance = create({base, first, second});
        return total(instance.group(second.group));
    };
    auto up = group(0, 0, GroupDomain::Triangle, GroupTest::Normal);
    const auto triangles = create({base}).view().indexCount / 3;
    const auto none = group(0, 1, GroupDomain::Triangle, GroupTest::Uv); // minimum = maximum = 0: only the corner
    LIBERAFX_CHECK(make(none, up) == triangles / 6); // one side of six
    up.rule.invert = 1;
    LIBERAFX_CHECK(make(none, up) == triangles / 6 * 5);
    up.rule.invert = 0;
    // Mirrored geometry looks down where it looked up.
    auto mirrored = create({base, modifier(LIBERA_MOD_MIRROR, 0), [&] { auto s = up; s.inputs[0] = 1; return s; }()});
    LIBERAFX_CHECK(total(mirrored.group(0)) == triangles / 6);
    for (auto t = 0u; t < triangles; ++t)
    {
        const auto view = mirrored.view();
        LIBERAFX_CHECK(mirrored.group(0).values[t] == 0 || view.vertices[view.indices[t * 3]].position[1] > .7f);
    }
    auto every = group(0, 0, GroupDomain::Triangle, GroupTest::Every);
    every.rule.every = 4; every.rule.run = 2; every.rule.first = 2;
    const auto expected = (triangles - 2) / 4 * 2 + std::min(2u, (triangles - 2) % 4);
    LIBERAFX_CHECK(make(none, every) == expected);
    auto combined = every;
    combined.rule.combine = GroupCombine::Union;
    LIBERAFX_CHECK(make(up, combined) > expected);
    combined.rule.combine = GroupCombine::Intersect;
    const auto both = make(up, combined);
    combined.rule.combine = GroupCombine::Subtract;
    LIBERAFX_CHECK(both > 0 && both < triangles / 6 && make(up, combined) == triangles / 6 - both);
    combined.group = 5; // a group that does not exist yet is empty
    LIBERAFX_CHECK(make(up, combined) == 0);
    auto leftUv = group(0, 0, GroupDomain::Triangle, GroupTest::Uv);
    leftUv.rule.maximum[0] = .5f; leftUv.rule.maximum[1] = 1;
    LIBERAFX_CHECK(make(none, leftUv) == triangles / 2);
    auto smooth = group(0, 0, GroupDomain::Point, GroupTest::Normal);
    // The corners of a box edge have three normals at one place: the group takes them all, and the edge stays closed.
    const auto raised = create({base, smooth, with(modifier(LIBERA_MOD_TRANSFORM, 1), 0)});
    const auto flat = create({base});
    LIBERAFX_CHECK(total(raised.group(0)) > raised.group(0).count / 6);
    for (auto i = 0u; i < raised.group(0).count; ++i)
    {
        LIBERAFX_CHECK((raised.group(0).values[i] != 0) == (flat.view().vertices[i].position[1] == flat.view().boundsMax[1]));
    }
}

static void groupsFollowTheMesh()
{
    const auto base = shape(LIBERA_SHAPE_CYLINDER);
    const auto points = boxGroup(0, 2, GroupDomain::Point, .1f, 100);
    const auto faces = boxGroup(1, 9, GroupDomain::Triangle, .1f, 100);
    const auto start = create({base, points, faces});
    const auto heldPoints = total(start.group(2)), heldFaces = total(start.group(9));
    LIBERAFX_CHECK(heldPoints > 0 && heldFaces > 0 && start.group(4).values == nullptr);
    const auto after = [&](Step step) { step.inputs[0] = 2; return create({base, points, faces, step}); };
    const auto array = after(modifier(LIBERA_MOD_ARRAY, 0));
    LIBERAFX_CHECK(total(array.group(2)) == heldPoints * 3 && total(array.group(9)) == heldFaces * 3);
    const auto split = after(modifier(LIBERA_MOD_SUBDIVIDE, 0));
    LIBERAFX_CHECK(total(split.group(9)) == heldFaces * 4 && total(split.group(2)) > heldPoints);
    auto open = base;
    open.shape.flags = 0;
    auto shell = modifier(LIBERA_MOD_SOLIDIFY, 2);
    const auto solid = create({open, points, faces, shell});
    const auto openStart = create({open, points, faces});
    LIBERAFX_CHECK(total(solid.group(2)) == total(openStart.group(2)) * 2 + 4 * 12); // the sides of the upper rim
    LIBERAFX_CHECK(total(solid.group(9)) == total(openStart.group(9)) * 2 + 2 * 12);
    // Merge: an input without the group is outside it.
    const auto joined = create({base, points, faces, merge({0, 2, 0})});
    LIBERAFX_CHECK(total(joined.group(2)) == heldPoints && joined.group(2).count == start.group(2).count * 3);
    LIBERAFX_CHECK(joined.group(2).values[0] == 0);
    LIBERAFX_CHECK(std::memcmp(joined.group(2).values + start.group(2).count, start.group(2).values, start.group(2).count) == 0);
}

static void keepSplitsAMesh()
{
    const auto base = shape(LIBERA_SHAPE_CYLINDER);
    const auto whole = create({base});
    for (const auto domain : {GroupDomain::Point, GroupDomain::Triangle})
    {
        const auto cut = boxGroup(0, 0, domain, .05f, 100);
        const auto upper = create({base, cut, keep(1, 0)}), rest = create({base, cut, keep(1, 0, 1)});
        LIBERAFX_CHECK(upper.view().indexCount > 0 && rest.view().indexCount > 0);
        LIBERAFX_CHECK(upper.view().indexCount + rest.view().indexCount == whole.view().indexCount);
        LIBERAFX_CHECK(upper.view().vertexCount < whole.view().vertexCount);
        LIBERAFX_CHECK(domain == GroupDomain::Triangle || total(upper.group(0)) == upper.view().vertexCount);
        // Modify one part, then put both together: what a modifier that adds points does with a group.
        const auto grown = create({base, cut, keep(1, 0), modifier(LIBERA_MOD_ARRAY, 2), keep(1, 0, 1), merge({3, 4})});
        LIBERAFX_CHECK(grown.view().indexCount == upper.view().indexCount * 3 + rest.view().indexCount);
    }
    const auto nothing = create({base, boxGroup(0, 0, GroupDomain::Point, 50, 60), keep(1, 0), modifier(LIBERA_MOD_TWIST, 2)});
    LIBERAFX_CHECK(nothing.view().vertexCount == 0 && nothing.view().boundsMin[0] == nothing.view().pivot[0]);
    const auto some = create({base, boxGroup(0, 0, GroupDomain::Point, 50, 60), keep(1, 0), merge({2, 0}), modifier(LIBERA_MOD_TWIST, 3)});
    LIBERAFX_CHECK(some.view().vertexCount == whole.view().vertexCount && some.view().boundsMax[1] < 2);
}

// Bit i: the last evaluate worked out something of step i.
static auto stepsRan(const Instance& instance) -> std::uint64_t
{
    auto out = std::uint64_t{};
    for (auto i = 0u; i < 64; ++i)
    {
        out |= instance.ran(i) ? std::uint64_t{1} << i : 0;
    }
    return out;
}

// #356: the number of steps has no limit of its own; what they keep has one.
static void manySteps()
{
    LIBERAFX_CHECK(sizeof(Step) == 1096); // GeometryBudget.StepBytes in the converter counts with it
    // 300 steps. The first one that lives is beyond any mask of 64 bits, and a tiled Sweep beyond a number of 8 bits.
    auto steps = Steps{shape(LIBERA_SHAPE_CYLINDER)};
    while (steps.size() < 200)
    {
        steps.push_back(modifier(LIBERA_MOD_TWIST, count(steps) - 1));
    }
    steps.push_back(modifier(LIBERA_MOD_BEND, 199, LIBERA_MOD_ANIMATED));
    while (steps.size() < 290)
    {
        steps.push_back(modifier(LIBERA_MOD_TAPER, count(steps) - 1));
    }
    auto tube = Step{};
    tube.operation = Operation::Sweep;
    tube.sweep.tile = 1;
    tube.sweep.animated = 2; // start and end
    std::fill_n(tube.sweep.radiusCurve, kLbSweepCurveSamples, 1.0f);
    steps.push_back(tube);
    steps.push_back(merge({289, 290}));
    auto instance = create(steps);
    steps[200].modifier.values[0] += 10;
    const auto before = allocations.load();
    LIBERAFX_CHECK(evaluate(instance, steps) != 0 && allocations.load() == before);
    for (auto i = 0u; i < steps.size(); ++i)
    {
        LIBERAFX_CHECK(instance.ran(i) == ((i >= 200 && i < 290) || i == 291));
    }
    LIBERAFX_CHECK(!instance.ran(count(steps)) && !instance.ran(0xffffffffu));
    same(instance.view(), create(steps).view());
    // Half the length has half the repeats, as in the same Sweep as step 0 and step 1.
    steps[290].sweep.values[3] = .5f;
    evaluate(instance, steps);
    LIBERAFX_CHECK(!instance.ran(200) && instance.ran(290));
    auto few = Steps{shape(LIBERA_SHAPE_CYLINDER), tube, merge({0, 1})};
    auto small = create(few);
    few[1].sweep.values[3] = .5f;
    evaluate(small, few);
    const auto shown = instance.view(), expected = small.view();
    LIBERAFX_CHECK(shown.vertexCount == expected.vertexCount);
    const auto first = create({shape(LIBERA_SHAPE_CYLINDER)}).view().vertexCount;
    for (auto i = first; i < shown.vertexCount && i < expected.vertexCount; ++i)
    {
        LIBERAFX_CHECK(shown.vertices[i].uv[1] == expected.vertices[i].uv[1]);
    }
    // The weight: every step keeps its numbers twice, so a model with very many of them has no room.
    auto many = Steps(1 + LIBERA_PROCEDURAL_MAX_WORK_BYTES / (2 * sizeof(Step)), modifier(LIBERA_MOD_TWIST, 0));
    many[0] = shape(LIBERA_SHAPE_PLANE);
    for (auto i = 1u; i < many.size(); ++i)
    {
        many[i].inputs[0] = i - 1;
    }
    auto counts = Counts{};
    auto failure = Failure{};
    LIBERAFX_CHECK(predict(many.data(), count(many), {}, counts, &failure) == Result::InsufficientWork && failure.problem == Problem::Limit);
}

static void onlyChangedStepsRun()
{
    // 0 trunk - 1 twist (fixed) - 2 bend (live) - 3 taper (live) ----- 6 merge - 7 inflate (fixed numbers)
    //                          \- 4 wave (time) - 5 noise (fixed) -/
    auto wave = modifier(LIBERA_MOD_WAVE, 1);
    wave.modifier.values[3] = 1;
    auto steps = Steps{shape(LIBERA_SHAPE_CYLINDER), modifier(LIBERA_MOD_TWIST, 0), modifier(LIBERA_MOD_BEND, 1, LIBERA_MOD_ANIMATED),
        modifier(LIBERA_MOD_TAPER, 2, LIBERA_MOD_ANIMATED), wave, modifier(LIBERA_MOD_NOISE, 4), merge({3, 5}), modifier(LIBERA_MOD_INFLATE, 6)};
    auto instance = create(steps);
    const auto ran = [&] { return stepsRan(instance); };
    LIBERAFX_CHECK(evaluate(instance, steps) == 0 && instance.statistics().skipped == 1 && ran() == 0);
    steps[3].modifier.values[0] = .5f;
    const auto moved = std::uint32_t{LIBERA_PROCEDURAL_CHANGED_VERTICES | LIBERA_PROCEDURAL_CHANGED_BOUNDS};
    LIBERAFX_CHECK(evaluate(instance, steps) == moved && ran() == 0b11001000u);
    steps[2].modifier.values[0] = 20;
    LIBERAFX_CHECK(evaluate(instance, steps) == moved && ran() == 0b11001100u);
    LIBERAFX_CHECK(evaluate(instance, steps, .25) == moved && ran() == 0b11110000u);
    auto fresh = create(steps);
    evaluate(fresh, steps, .25);
    same(instance.view(), fresh.view());
    // Two instances of one plan do not disturb each other, and the first evaluate takes no memory either.
    auto plan = Plan{};
    LIBERAFX_CHECK(Plan::create(steps.data(), count(steps), {}, plan) == Result::Ok);
    auto a = Instance{}, b = Instance{};
    LIBERAFX_CHECK(Instance::create(plan, a) == Result::Ok && Instance::create(plan, b) == Result::Ok);
    LIBERAFX_CHECK(a.view().vertices == b.view().vertices && a.view().definitionId == b.view().definitionId);
    const auto before = allocations.load();
    for (auto frame = 1; frame < 60; ++frame)
    {
        steps[2].modifier.values[0] = static_cast<float>(frame);
        evaluate(a, steps, frame / 60.0);
    }
    LIBERAFX_CHECK(allocations.load() == before);
    LIBERAFX_CHECK(a.view().indexRevision == 1 && a.view().vertexRevision == 60 && b.view().vertexRevision == 1);
    LIBERAFX_CHECK(b.view().vertices != a.view().vertices);
}

// Twist with a Speed: every place turns by the same angle on top of its own, so after a whole turn the mesh is as at the start.
static void twistTravels()
{
    auto steps = Steps{shape(LIBERA_SHAPE_BOX), modifier(LIBERA_MOD_TWIST, 0)};
    const auto still = create(steps);
    steps[1].modifier.values[1] = 90;
    auto moving = create(steps);
    same(moving.view(), still.view()); // at time 0
    const auto close = [&](const auto& found, std::uint32_t i)
    {
        // A quarter turn around Y, the axis of the twist, which goes through the middle of the box.
        const auto* a = still.view().vertices[i].position;
        const auto* b = found.vertices[i].position;
        const auto x = a[0] - still.view().pivot[0], z = a[2] - still.view().pivot[2];
        const auto u = b[0] - still.view().pivot[0], v = b[2] - still.view().pivot[2];
        LIBERAFX_CHECK(std::abs(b[1] - a[1]) < 1e-6f && std::abs(u - z) < 1e-5f && std::abs(v + x) < 1e-5f);
    };
    LIBERAFX_CHECK((evaluate(moving, steps, 1) & LIBERA_PROCEDURAL_CHANGED_VERTICES) != 0);
    for (auto i = 0u; i < still.view().vertexCount; ++i) { close(moving.view(), i); }
    evaluate(moving, steps, 4);
    same(moving.view(), still.view());
    evaluate(moving, steps, 360001); // long effects stay exact
    for (auto i = 0u; i < still.view().vertexCount; ++i) { close(moving.view(), i); }
    // Without an angle the mesh turns as a whole; without a speed it is fixed.
    steps[1].modifier.values[0] = 0;
    auto turning = create(steps);
    LIBERAFX_CHECK((evaluate(turning, steps, .5) & LIBERA_PROCEDURAL_CHANGED_VERTICES) != 0);
    steps[1].modifier.values[1] = 0;
    auto fixed = create(steps);
    LIBERAFX_CHECK(evaluate(fixed, steps, .5) == 0);
}

static void shapeAndValuesCountApart()
{
    auto steps = Steps{shape(LIBERA_SHAPE_CYLINDER), modifier(LIBERA_MOD_TRANSFORM, 0, LIBERA_MOD_ANIMATED),
        boxGroup(1, 1, GroupDomain::Point, 0, 100), modifier(LIBERA_MOD_INFLATE, 2)};
    auto instance = create(steps);
    const auto before = allocations.load();
    steps[1].modifier.values[1] += 1;
    auto changed = evaluate(instance, steps);
    LIBERAFX_CHECK((changed & kLbGeometryChangedGroups) != 0 && (changed & LIBERA_PROCEDURAL_CHANGED_INDICES) == 0);
    const auto held = total(instance.group(1));
    steps[1].modifier.values[6] = -1; // turns every triangle
    changed = evaluate(instance, steps);
    LIBERAFX_CHECK((changed & LIBERA_PROCEDURAL_CHANGED_INDICES) != 0 && instance.view().indexRevision == 2);
    LIBERAFX_CHECK((changed & kLbGeometryChangedGroups) == 0 && total(instance.group(1)) == held);
    LIBERAFX_CHECK(allocations.load() == before);
    const auto chain = Steps{steps[0], steps[1], modifier(LIBERA_MOD_INFLATE, 1)};
    same(instance.view(), create(chain).view());
    // A live group: only what it takes in moves.
    auto live = Steps{steps[0], boxGroup(0, 0, GroupDomain::Point, .2f, 100), with(modifier(LIBERA_MOD_TWIST, 1), 0)};
    live[1].rule.animated = 1;
    auto grown = create(live);
    live[1].rule.minimum[1] = -.2f;
    LIBERAFX_CHECK((evaluate(grown, live) & kLbGeometryChangedGroups) != 0 && stepsRan(grown) == 0b110u);
    same(grown.view(), create(live).view());
    live[1].rule.minimum[1] = -.21f; // takes in nothing new
    LIBERAFX_CHECK(evaluate(grown, live) == 0 && stepsRan(grown) == 0b010u);
}

static void pivots()
{
    auto steps = Steps{shape(LIBERA_SHAPE_CONE), modifier(LIBERA_MOD_WAVE, 0)};
    steps[0].shape.flags |= LIBERA_PROCEDURAL_ANIMATED_BASE;
    auto instance = create(steps);
    const auto revision = instance.view().vertexRevision;
    steps[0].shape.pivotMode = LIBERA_PIVOT_CUSTOM;
    steps[0].shape.pivot[0] = 3;
    LIBERAFX_CHECK(evaluate(instance, steps) == LIBERA_PROCEDURAL_CHANGED_PIVOT);
    LIBERAFX_CHECK(instance.view().pivot[0] == 3 && instance.view().vertexRevision == revision);
    steps[0].shape.flags &= ~static_cast<std::uint32_t>(LIBERA_PROCEDURAL_ANIMATED_BASE);
    auto turning = Steps{shape(LIBERA_SHAPE_CONE), modifier(LIBERA_MOD_TWIST, 0)};
    auto fixed = create(turning);
    turning[0].shape.pivotMode = LIBERA_PIVOT_TIP;
    auto changed = std::uint32_t{};
    auto failure = Failure{};
    LIBERAFX_CHECK(fixed.evaluate(turning.data(), 2, 0, changed, &failure) == Result::InvalidArgument);
    LIBERAFX_CHECK(failure.problem == Problem::NotAnimated && failure.step == 0);
}

// Without steps an instance uses the plan's own numbers, and a plan that stays fixed costs its instances no steps.
static void thePlansOwnNumbers()
{
    auto steps = Steps{shape(LIBERA_SHAPE_CYLINDER), modifier(LIBERA_MOD_TWIST, 0), modifier(LIBERA_MOD_TAPER, 1)};
    auto fixed = create(steps);
    LIBERAFX_CHECK(fixed.statistics().instanceBytes < sizeof(Step) * 2 + 1024);
    const auto* shown = fixed.view().vertices;
    auto changed = std::uint32_t{9};
    for (const auto time : {0.0, 1.0, 2.5})
    {
        LIBERAFX_CHECK(fixed.evaluate(nullptr, 0, time, changed) == Result::Ok && changed == 0);
        LIBERAFX_CHECK(evaluate(fixed, steps, time) == 0 && fixed.view().vertices == shown);
    }
    LIBERAFX_CHECK(fixed.evaluate(nullptr, 3, 0, changed) == Result::InvalidArgument);
    steps[1].modifier.values[0] += 1;
    auto failure = Failure{};
    LIBERAFX_CHECK(fixed.evaluate(steps.data(), count(steps), 0, changed, &failure) == Result::InvalidArgument);
    LIBERAFX_CHECK(failure.problem == Problem::NotAnimated && failure.step == 1);
    steps.push_back(modifier(LIBERA_MOD_WAVE, 2));
    steps[3].modifier.values[3] = 1;
    auto moving = create(steps), same1 = create(steps);
    LIBERAFX_CHECK(moving.evaluate(nullptr, 0, .5, changed) == Result::Ok && changed != 0);
    evaluate(same1, steps, .5);
    same(moving.view(), same1.view());
    // A live group that a fixed one replaces: its numbers may change, and nothing does.
    auto replaced = Steps{shape(LIBERA_SHAPE_BOX), boxGroup(0, 0, GroupDomain::Point, 0, 100), boxGroup(1, 0, GroupDomain::Point, 0, 100)};
    replaced[1].rule.animated = 1;
    auto still = create(replaced);
    replaced[1].rule.minimum[1] = -.4f;
    LIBERAFX_CHECK(evaluate(still, replaced) == 0);
}

static void failuresKeepTheView()
{
    auto steps = Steps{shape(LIBERA_SHAPE_BOX), modifier(LIBERA_MOD_TRANSFORM, 0, LIBERA_MOD_ANIMATED),
        modifier(LIBERA_MOD_TRANSFORM, 1, LIBERA_MOD_ANIMATED)};
    auto instance = create(steps);
    const auto shown = std::vector<LiberaProceduralModelVertex>(instance.view().vertices,
        instance.view().vertices + instance.view().vertexCount);
    auto broken = steps;
    broken[1].modifier.values[0] = 5;
    broken[2].modifier.values[0] = 1000000;
    auto changed = std::uint32_t{};
    auto failure = Failure{};
    LIBERAFX_CHECK(instance.evaluate(broken.data(), count(broken), 0, changed, &failure) == Result::NonFinite);
    LIBERAFX_CHECK(failure.problem == Problem::NotFinite && failure.step == 2 && instance.view().vertexRevision == 1);
    LIBERAFX_CHECK(std::memcmp(instance.view().vertices, shown.data(), shown.size() * sizeof(shown[0])) == 0);
    evaluate(instance, steps);
    LIBERAFX_CHECK(std::memcmp(instance.view().vertices, shown.data(), shown.size() * sizeof(shown[0])) == 0);
    steps[2].modifier.values[0] = 2;
    evaluate(instance, steps);
    same(instance.view(), create(steps).view());
}

static void refuses(const Steps& steps, Problem problem, std::uint32_t step, const Limits& limits = {})
{
    auto counts = Counts{};
    auto failure = Failure{};
    auto plan = Plan{};
    LIBERAFX_CHECK(predict(steps.data(), count(steps), limits, counts, &failure) != Result::Ok);
    LIBERAFX_CHECK(failure.problem == problem && failure.step == step);
    LIBERAFX_CHECK(Plan::create(steps.data(), count(steps), limits, plan, &failure) != Result::Ok);
    LIBERAFX_CHECK(failure.problem == problem && failure.step == step && !plan);
}

static void refusals()
{
    const auto base = shape(LIBERA_SHAPE_PLANE);
    const auto all = boxGroup(0, 0, GroupDomain::Point, -100, 100);
    refuses({}, Problem::Order, 0);
    refuses({base, modifier(LIBERA_MOD_TWIST, 1)}, Problem::Order, 1);
    refuses({base, merge({})}, Problem::Parameters, 1);
    refuses({base, with(all, -1)}, Problem::Parameters, 1);
    auto stray = modifier(LIBERA_MOD_TWIST, 0);
    stray.rule.first = 1; // a member a modifier does not use
    refuses({base, stray}, Problem::Parameters, 1);
    auto vertexPivot = base;
    vertexPivot.shape.pivotMode = LIBERA_PIVOT_VERTEX;
    vertexPivot.shape.pivotVertex = 100000;
    refuses({vertexPivot}, Problem::Parameters, 0);
    refuses({base, with(modifier(LIBERA_MOD_TWIST, 0), 4)}, Problem::Group, 1);
    refuses({base, all, boxGroup(0, 0, GroupDomain::Triangle, 0, 1), merge({1, 2})}, Problem::Group, 3);
    for (const auto kind : {LIBERA_MOD_ARRAY, LIBERA_MOD_SUBDIVIDE, LIBERA_MOD_SOLIDIFY})
    {
        refuses({base, all, with(modifier(kind, 1), 0)}, Problem::GroupOnPointCount, 2);
    }
    refuses({base, all, with(modifier(LIBERA_MOD_MIRROR, 1, LIBERA_MOD_MIRROR_KEEP_ORIGINAL), 0)}, Problem::GroupOnPointCount, 2);
    refuses({base, modifier(LIBERA_MOD_BEND, 0, LIBERA_MOD_ANIMATED), boxGroup(1, 0, GroupDomain::Point, 0, 1), keep(2, 0)},
        Problem::ChangingPointCount, 3);
    // The same group from UVs does not move with the bend.
    auto byUv = group(1, 0, GroupDomain::Point, GroupTest::Uv);
    byUv.rule.maximum[0] = byUv.rule.maximum[1] = .6f;
    auto kept = Steps{base, modifier(LIBERA_MOD_BEND, 0, LIBERA_MOD_ANIMATED), byUv, keep(2, 0)};
    auto instance = create(kept);
    kept[1].modifier.values[0] = 10;
    evaluate(instance, kept);
    same(instance.view(), create(kept).view());
    auto large = base;
    large.shape.segmentsU = 256; large.shape.segmentsV = 100;
    LIBERAFX_CHECK(create({large}).view().vertexCount > LIBERA_PROCEDURAL_MAX_ANIMATED_VERTICES);
    refuses({large, modifier(LIBERA_MOD_BEND, 0, LIBERA_MOD_ANIMATED)}, Problem::Limit, 1);
    refuses({large, merge({0, 0, 0})}, Problem::Limit, 1);
    refuses({base}, Problem::Limit, 0, {10, 0});
}

// Many copies of one effect: one plan, while one of them lives.
static void samePlanIsShared()
{
    auto steps = Steps{shape(LIBERA_SHAPE_TORUS), modifier(LIBERA_MOD_TWIST, 0)};
    auto first = create(steps);
    const auto id = first.view().definitionId;
    {
        const auto second = create(steps);
        LIBERAFX_CHECK(second.view().definitionId == id && second.view().vertices == first.view().vertices);
    }
    auto tighter = Plan{};
    auto failure = Failure{};
    LIBERAFX_CHECK(Plan::create(steps.data(), count(steps), {10, 0}, tighter, &failure) == liberafx::Result::InsufficientWork &&
        failure.problem == Problem::Limit);
    auto other = steps;
    other[1].modifier.values[0] += 1;
    LIBERAFX_CHECK(create(other).view().definitionId != id);
    first = {};
    LIBERAFX_CHECK(create(steps).view().definitionId != id);
}

static void feedsPointSets()
{
    const auto instance = create({shape(LIBERA_SHAPE_TORUS), modifier(LIBERA_MOD_SUBDIVIDE, 0), merge({1, 0})});
    auto set = liberafx::point_set::PointSet{};
    LIBERAFX_CHECK(set.configure(instance.view()) == Result::Ok);
    LIBERAFX_CHECK(set.count(liberafx::point_set::Domain::Point) == instance.view().vertexCount);
}

// One number for every platform: the bits of a plan with every operation.
static void sameBitsEverywhere()
{
    const auto upper = boxGroup(0, 0, GroupDomain::Point, 0, 100);
    auto steps = Steps{shape(LIBERA_SHAPE_CYLINDER), upper, with(modifier(LIBERA_MOD_SWIRL, 1), 0), keep(1, 0, 1),
        modifier(LIBERA_MOD_NOISE, 3), modifier(LIBERA_MOD_SOLIDIFY, 4), merge({2, 5}), modifier(LIBERA_MOD_BEND, 6),
        modifier(LIBERA_MOD_ARRAY, 7)};
    const auto instance = create(steps);
    const auto view = instance.view();
    auto hash = std::uint64_t{14695981039346656037ull};
    const auto add = [&](const void* data, std::size_t size)
    {
        for (auto i = std::size_t{}; i < size; ++i)
        {
            hash = (hash ^ static_cast<const std::uint8_t*>(data)[i]) * 1099511628211ull;
        }
    };
    add(view.vertices, view.vertexCount * sizeof(*view.vertices));
    add(view.indices, view.indexCount * sizeof(*view.indices));
    std::cout << "vertices " << view.vertexCount << " hash " << hash << std::endl;
    LIBERAFX_CHECK(hash == 13691259427388204529ull);
}

}

namespace plan_tests {

static auto at(const LiberaProceduralModelView& view, std::uint32_t vertex, std::uint32_t axis) -> float
{
    return view.vertices[vertex].position[axis];
}

static auto near(float a, float b, float tolerance = 2.e-5f) -> bool { return std::abs(a - b) <= tolerance; }

// Every shape: as many copies as the mesh has places, which predict knows exactly, and each stands on its place.
static void copiesOnEveryShape()
{
    const auto petal = shape(LIBERA_SHAPE_LEAF);
    const auto one = create({petal});
    for (auto kind = 0u; kind < LIBERA_SHAPE_COUNT; ++kind)
    {
        for (const auto flags : {0u, 1u, 3u})
        {
            for (const auto segments : {1u, 2u, 5u})
            {
                auto points = shape(kind, flags);
                points.shape.segmentsU = segments;
                points.shape.segmentsV = kind % 2 == 0 ? segments : 3;
                auto small = petal;
                small.shape.segmentsU = 1;
                small.shape.segmentsV = 1;
                auto step = copies(0, 1);
                step.copies.align = 0;
                const auto steps = Steps{small, points, step};
                const auto instance = create(steps);
                const auto view = instance.view();
                auto counts = Counts{};
                LIBERAFX_CHECK(predict(steps.data(), 3, {}, counts) == Result::Ok);
                LIBERAFX_CHECK(counts.vertices == view.vertexCount && counts.indices == view.indexCount);
                LIBERAFX_CHECK(view.vertexCount % create({small}).view().vertexCount == 0);
            }
        }
    }
    // Not turned or scaled: the mesh, moved so that its pivot is on the point.
    auto step = copies(0, 1);
    step.copies.align = 0;
    auto box = shape(LIBERA_SHAPE_BOX);
    box.shape.segmentsU = 4;
    const auto corners = create({box});
    const auto instance = create({petal, box, step});
    const auto view = instance.view(), mesh = one.view();
    const auto number = view.vertexCount / mesh.vertexCount;
    LIBERAFX_CHECK(number == 6 * 4 * 4 + 2 && view.indexCount == number * mesh.indexCount);
    for (auto point = 0u; point < number; ++point)
    {
        const auto first = point * mesh.vertexCount;
        auto found = false;
        for (auto i = 0u; i < corners.view().vertexCount; ++i)
        {
            auto close = true;
            for (auto axis = 0u; axis < 3; ++axis)
            {
                close = close && near(at(view, first, axis) - at(mesh, 0, axis) + mesh.pivot[axis], at(corners.view(), i, axis));
            }
            found = found || close;
        }
        LIBERAFX_CHECK(found);
        for (auto i = 0u; i < mesh.vertexCount; ++i)
        {
            for (auto axis = 0u; axis < 3; ++axis)
            {
                LIBERAFX_CHECK(near(at(view, first + i, axis) - at(view, first, axis), at(mesh, i, axis) - at(mesh, 0, axis)));
                LIBERAFX_CHECK(near(view.vertices[first + i].normal[axis], mesh.vertices[i].normal[axis], 1.e-3f));
            }
            LIBERAFX_CHECK(std::memcmp(view.vertices[first + i].uv, mesh.vertices[i].uv, sizeof(mesh.vertices[i].uv)) == 0);
        }
        for (auto i = 0u; i < mesh.indexCount; ++i)
        {
            LIBERAFX_CHECK(view.indices[point * mesh.indexCount + i] == mesh.indices[i] + first);
        }
    }
    LIBERAFX_CHECK(std::memcmp(view.pivot, corners.view().pivot, sizeof(view.pivot)) == 0);
}

// A thin stick along +Y: its two ends show where a copy stands and how it is turned.
static auto stick() -> Step
{
    auto out = shape(LIBERA_SHAPE_CYLINDER, LIBERA_PROCEDURAL_TANGENTS);
    out.shape.segmentsU = 3;
    out.shape.segmentsV = 1;
    out.shape.size[0] = out.shape.size[2] = .01f;
    out.shape.size[1] = 1;
    return out;
}

static void copiesFollowNormals()
{
    const float positions[]{0, 0, 0, 5, 0, 0, 0, 5, 0, 0, 0, 5, 3, 3, 3, 1, 1, 1};
    const float normals[]{0, 2, 0, 1, 0, 0, 0, -3, 0, 0, 0, -1, 1, 1, 1, 0, 0, 0}; // any length; none is +Y
    const auto points = Points{positions, normals, 6};
    const auto steps = Steps{stick(), copiesToGiven(0, 6)};
    const auto instance = create(steps, &points, 1);
    const auto single = create({stick()});
    const auto view = instance.view(), mesh = single.view();
    const auto size = mesh.vertexCount;
    LIBERAFX_CHECK(view.vertexCount == size * 6);
    for (auto point = 0u; point < 6; ++point)
    {
        auto length = std::sqrt(normals[point * 3] * normals[point * 3] + normals[point * 3 + 1] * normals[point * 3 + 1] +
            normals[point * 3 + 2] * normals[point * 3 + 2]);
        for (auto i = 0u; i < size; ++i)
        {
            for (auto axis = 0u; axis < 3; ++axis)
            {
                const auto up = length > 0 ? normals[point * 3 + axis] / length : axis == 1 ? 1.0f : 0.0f;
                const auto along = at(mesh, i, 1) - mesh.pivot[1];
                LIBERAFX_CHECK(near(at(view, point * size + i, axis), positions[point * 3 + axis] + up * along, .0101f));
            }
        }
    }
    // No mirroring: each copy keeps its winding, so a volume stays positive.
    for (auto i = 0u; i < mesh.indexCount * 6; ++i)
    {
        LIBERAFX_CHECK(view.indices[i] == mesh.indices[i % mesh.indexCount] + i / mesh.indexCount * size);
    }
    // Without normals, and with align off, all stand along +Y.
    auto upright = steps;
    upright[1].copies.align = 0;
    const auto bare = Points{positions, nullptr, 6};
    same(create(upright, &points, 1).view(), create(steps, &bare, 1).view());
}

// The places of a mesh handed over as a Point Set give the bits that the mesh itself gives.
static void givenPointsAreAMeshs()
{
    const auto source = shape(LIBERA_SHAPE_PLANE);
    const auto plane = create({source});
    auto positions = std::vector<float>{}, normals = std::vector<float>{};
    for (auto i = 0u; i < plane.view().vertexCount; ++i)
    {
        const auto& vertex = plane.view().vertices[i];
        positions.insert(positions.end(), vertex.position, vertex.position + 3);
        normals.insert(normals.end(), vertex.normal, vertex.normal + 3);
    }
    const auto number = plane.view().vertexCount;
    const auto fromMesh = [&](bool align)
    {
        auto a = copies(0, 1), b = copiesToGiven(0, number);
        for (auto* step : {&a, &b})
        {
            step->copies.align = align ? 1 : 0;
            step->copies.seed = 5;
            step->copies.scale[0] = .25f;
            step->copies.rotationTo[1] = 360;
        }
        b.copies.slot = 1;
        const auto points = std::vector<Points>{{}, {positions.data(), normals.data(), number}};
        const auto x = create({shape(LIBERA_SHAPE_LEAF), source, a});
        const auto y = create({shape(LIBERA_SHAPE_LEAF), b}, points.data(), 2);
        LIBERAFX_CHECK(x.view().vertexCount == y.view().vertexCount);
        LIBERAFX_CHECK(std::memcmp(x.view().vertices, y.view().vertices, x.view().vertexCount * sizeof(*x.view().vertices)) == 0);
        LIBERAFX_CHECK(std::memcmp(x.view().indices, y.view().indices, x.view().indexCount * 4) == 0);
    };
    fromMesh(true);
    fromMesh(false);
}

static void copiesVary()
{
    auto positions = std::vector<float>{};
    for (auto i = 0u; i < 5000; ++i)
    {
        positions.insert(positions.end(), {static_cast<float>(i), 0, 0});
    }
    auto points = Points{positions.data(), nullptr, 5000};
    auto steps = Steps{stick(), copiesToGiven(0, 5000)};
    auto& rule = steps[1].copies;
    rule.scale[0] = .5f;
    rule.scale[1] = 2;
    rule.rotationTo[2] = 90;
    const auto first = create(steps, &points, 1);
    const auto mesh = create({stick()});
    const auto size = mesh.view().vertexCount;
    // The length of each stick is its scale; every tenth of the range is used about as often.
    auto found = std::vector<std::uint32_t>(10);
    const auto lengthOf = [&](const Instance& instance, std::uint32_t point)
    {
        auto square = 0.0f;
        const auto from = point * size, to = from + size - 1;
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto d = at(instance.view(), to, axis) - at(instance.view(), from, axis);
            square += d * d;
        }
        return std::sqrt(square);
    };
    for (auto point = 0u; point < 5000; ++point)
    {
        const auto length = lengthOf(first, point);
        LIBERAFX_CHECK(length > .499f && length < 2.01f);
        ++found[std::min(9u, static_cast<std::uint32_t>((length - .5f) / .15f))];
    }
    for (const auto number : found)
    {
        LIBERAFX_CHECK(number > 400 && number < 600);
    }
    // Fewer points: the ones that stay keep their numbers. Another seed: other numbers.
    auto fewer = steps;
    fewer[1].copies.count = points.count = 4200;
    const auto less = create(fewer, &points, 1);
    LIBERAFX_CHECK(std::memcmp(less.view().vertices, first.view().vertices, 4200 * size * sizeof(*first.view().vertices)) == 0);
    fewer[1].copies.seed = 1;
    LIBERAFX_CHECK(!near(lengthOf(create(fewer, &points, 1), 0), lengthOf(first, 0)));
}

static void copiesRunOnlyWhenNeeded()
{
    // 0 petal (live base), 1 ring - 2 bend (live), 3 copies - 4 twist (fixed numbers)
    auto steps = Steps{shape(LIBERA_SHAPE_LEAF), shape(LIBERA_SHAPE_RING), modifier(LIBERA_MOD_BEND, 1, LIBERA_MOD_ANIMATED),
        copies(0, 2), modifier(LIBERA_MOD_TWIST, 3)};
    for (auto i = 0; i < 2; ++i)
    {
        steps[i].shape.segmentsU = 8;
        steps[i].shape.segmentsV = 2;
    }
    steps[0].shape.flags |= LIBERA_PROCEDURAL_ANIMATED_BASE;
    steps[3].copies.animated = 1;
    auto instance = create(steps);
    const auto ran = [&] { return stepsRan(instance); };
    const auto before = allocations.load();
    LIBERAFX_CHECK(evaluate(instance, steps) == 0 && ran() == 0);
    steps[3].copies.rotationTo[1] = 40;
    LIBERAFX_CHECK(evaluate(instance, steps) != 0 && ran() == 0b11000u);
    steps[2].modifier.values[0] = 20;
    LIBERAFX_CHECK(evaluate(instance, steps) != 0 && ran() == 0b11100u);
    steps[0].shape.size[0] = 2;
    steps[3].copies.seed = 9;
    steps[3].copies.scale[0] = 0;
    LIBERAFX_CHECK(evaluate(instance, steps) != 0 && ran() == 0b11001u);
    LIBERAFX_CHECK(allocations.load() == before && instance.view().indexRevision == 1);
    same(instance.view(), create(steps).view());
    auto changed = std::uint32_t{};
    auto failure = Failure{};
    auto other = steps;
    other[3].copies.align = 0;
    LIBERAFX_CHECK(instance.evaluate(other.data(), count(other), 0, changed, &failure) == Result::InvalidArgument);
    LIBERAFX_CHECK(failure.problem == Problem::NotAnimated && failure.step == 3);
    // Only the points turn round: the copies follow the normals, and the points' groups do not come along.
    auto turning = Steps{shape(LIBERA_SHAPE_LEAF), shape(LIBERA_SHAPE_PLANE), modifier(LIBERA_MOD_TRANSFORM, 1, LIBERA_MOD_ANIMATED),
        boxGroup(2, 4, GroupDomain::Point, 0, 100), boxGroup(0, 2, GroupDomain::Triangle, 0, 100), copies(4, 3)};
    auto turned = create(turning);
    LIBERAFX_CHECK(turned.group(4).values == nullptr && turned.group(2).count == turned.view().indexCount / 3);
    turning[2].modifier.values[6] = -1;
    LIBERAFX_CHECK(evaluate(turned, turning) == (LIBERA_PROCEDURAL_CHANGED_VERTICES | LIBERA_PROCEDURAL_CHANGED_BOUNDS));
    same(turned.view(), create(turning).view());
}

static void movingPoints()
{
    auto positions = std::vector<float>(300), normals = std::vector<float>(300);
    const auto move = [&](float offset)
    {
        for (auto i = 0u; i < 100; ++i)
        {
            positions[i * 3] = static_cast<float>(i);
            positions[i * 3 + 1] = offset;
            normals[i * 3] = offset;
            normals[i * 3 + 1] = 1;
        }
    };
    move(1);
    const auto points = Points{positions.data(), normals.data(), 100};
    const auto steps = Steps{stick(), copiesToGiven(0, 100, 1), modifier(LIBERA_MOD_TWIST, 1)};
    auto fixed = steps;
    fixed[1].copies.moving = 0;
    auto a = create(steps), b = create(steps);
    LIBERAFX_CHECK(a.view().definitionId == b.view().definitionId);
    auto changed = std::uint32_t{};
    auto failure = Failure{};
    const auto run = [&](Instance& instance, const Points* from, std::uint32_t sets = 1)
    {
        return instance.evaluate(nullptr, 0, 0, changed, &failure, from, sets);
    };
    const auto before = allocations.load();
    LIBERAFX_CHECK(run(a, nullptr) == Result::InvalidArgument && failure.problem == Problem::Points && failure.step == 1);
    LIBERAFX_CHECK(run(a, &points) == Result::Ok && changed != 0 && stepsRan(a) == 0b110u);
    LIBERAFX_CHECK(run(a, &points) == Result::Ok && changed == 0 && stepsRan(a) == 0);
    LIBERAFX_CHECK(run(a, nullptr) == Result::Ok && changed == 0);
    LIBERAFX_CHECK(allocations.load() == before && b.view().vertexRevision == 1);
    same(a.view(), create(fixed, &points, 1).view());
    move(2);
    const auto again = allocations.load();
    LIBERAFX_CHECK(run(a, &points) == Result::Ok && changed != 0 && allocations.load() == again);
    same(a.view(), create(fixed, &points, 1).view());
    // Wrong points change nothing.
    const auto revision = a.view().vertexRevision;
    auto wrong = points;
    const auto refused = [&](const Points* from, std::uint32_t sets)
    {
        LIBERAFX_CHECK(run(a, from, sets) == Result::InvalidArgument && failure.problem == Problem::Points);
        auto plan = Plan{};
        LIBERAFX_CHECK(Plan::create(fixed.data(), count(fixed), {}, plan, &failure, from, sets) == Result::InvalidArgument);
        LIBERAFX_CHECK(failure.problem == Problem::Points && failure.step == 1 && !plan);
    };
    refused(&points, 0);
    wrong.count = 99;
    refused(&wrong, 1);
    wrong = {nullptr, normals.data(), 100};
    refused(&wrong, 1);
    normals[299] = std::nanf("");
    refused(&points, 1);
    normals[299] = 0;
    positions[150] = 2000000;
    refused(&points, 1);
    positions[150] = 50;
    LIBERAFX_CHECK(run(a, &points) == Result::Ok && changed == 0 && a.view().vertexRevision == revision);
}

static void givenPointsBelongToThePlan()
{
    float positions[]{0, 0, 0, 1, 0, 0}, normals[]{0, 1, 0, 1, 0, 0};
    const auto points = Points{positions, normals, 2};
    const auto steps = Steps{stick(), copiesToGiven(0, 2)};
    const auto first = create(steps, &points, 1), second = create(steps, &points, 1);
    LIBERAFX_CHECK(first.view().definitionId == second.view().definitionId);
    normals[0] = 1; // the plan has its own copy
    const auto third = create(steps, &points, 1);
    LIBERAFX_CHECK(third.view().definitionId != first.view().definitionId);
    positions[3] = 2;
    LIBERAFX_CHECK(create(steps, &points, 1).view().definitionId != third.view().definitionId);
    // #356: a model reads as many Point Sets as one wants. The last of 40, and one after it.
    const auto many = std::vector<Points>(40, points);
    auto last = steps;
    last[1].copies.slot = 39;
    LIBERAFX_CHECK(create(last, many.data(), 40).view().definitionId != 0);
    last[1].copies.slot = 40;
    auto plan = Plan{};
    LIBERAFX_CHECK(Plan::create(last.data(), 2, {}, plan, nullptr, many.data(), 40) == Result::InvalidArgument);
}

// A count of 0 is not known yet: predict gives the least, for one point, and no plan is made.
static void unknownCount()
{
    const float positions[6]{}, normals[]{0, 1, 0, 0, 1, 0};
    const auto points = Points{positions, normals, 2};
    const auto steps = Steps{stick(), copiesToGiven(0, 0)};
    auto open = Counts{}, one = Counts{};
    LIBERAFX_CHECK(predict(steps.data(), 2, {}, open) == Result::Ok);
    const auto known = Steps{stick(), copiesToGiven(0, 1)};
    LIBERAFX_CHECK(predict(known.data(), 2, {}, one) == Result::Ok);
    LIBERAFX_CHECK(open.vertices == one.vertices && open.indices == one.indices);
    LIBERAFX_CHECK(open.retainedBytes == one.retainedBytes && open.changing == one.changing);
    auto plan = Plan{};
    auto failure = Failure{};
    LIBERAFX_CHECK(Plan::create(steps.data(), 2, {}, plan, &failure, &points, 1) == Result::InvalidArgument && !plan);
    LIBERAFX_CHECK(failure.problem == Problem::Points && failure.step == 1);
}

static void copyRefusals()
{
    const auto base = shape(LIBERA_SHAPE_PLANE);
    const auto bad = [&](auto edit, bool given)
    {
        auto step = given ? copiesToGiven(0, 4) : copies(0, 0);
        edit(step.copies);
        refuses({base, step}, Problem::Parameters, 1);
    };
    for (const auto given : {false, true})
    {
        bad([](CopyRule& r) { r.align = 2; }, given);
        bad([](CopyRule& r) { r.moving = 2; }, given);
        bad([](CopyRule& r) { r.animated = 2; }, given);
        bad([](CopyRule& r) { r.scale[0] = -.1f; }, given);
        bad([](CopyRule& r) { r.scale[1] = std::nanf(""); }, given);
        bad([](CopyRule& r) { r.rotationTo[2] = 1.e9f; }, given);
        bad([](CopyRule& r) { r.source = static_cast<PointSource>(2); }, given);
    }
    bad([](CopyRule& r) { r.count = 4; }, false);
    bad([](CopyRule& r) { r.moving = 1; }, false);
    bad([](CopyRule& r) { r.count = 0; r.moving = 1; }, true);
    bad([](CopyRule& r) { r.count = LIBERA_PROCEDURAL_MAX_VERTICES + 1; }, true);
    auto one = copies(0, 0);
    one.inputCount = 1;
    refuses({base, one}, Problem::Parameters, 1);
    refuses({base, with(copies(0, 0), 1)}, Problem::Parameters, 1);
    refuses({base, copies(0, 1)}, Problem::Order, 1);
    // The plane has 78 places, so 78 x 78 vertices; a third step multiplies them again.
    refuses({base, copies(0, 0), copies(0, 1)}, Problem::Limit, 2);
    refuses({base, modifier(LIBERA_MOD_BEND, 0, LIBERA_MOD_ANIMATED), modifier(LIBERA_MOD_ARRAY, 1), copies(0, 2)}, Problem::Limit, 3);
    LIBERAFX_CHECK(create({base, modifier(LIBERA_MOD_ARRAY, 0), copies(0, 1)}).view().vertexCount == 78 * 78 * 3);
    // No points, or nothing to copy: an empty mesh.
    const auto none = boxGroup(0, 0, GroupDomain::Point, 50, 60);
    LIBERAFX_CHECK(create({base, none, keep(1, 0), copies(0, 2)}).view().vertexCount == 0);
    LIBERAFX_CHECK(create({base, none, keep(1, 0), copies(2, 0)}).view().vertexCount == 0);
}

static void copiesSameBitsEverywhere()
{
    auto step = copies(0, 2);
    step.copies.seed = 11;
    step.copies.scale[0] = .4f;
    for (auto axis = 0; axis < 3; ++axis)
    {
        step.copies.rotationFrom[axis] = -20;
        step.copies.rotationTo[axis] = 70.0f + static_cast<float>(axis) * 100;
    }
    auto sphere = shape(LIBERA_SHAPE_SPHERE);
    const auto instance = create({shape(LIBERA_SHAPE_LEAF), sphere, modifier(LIBERA_MOD_NOISE, 1), step,
        modifier(LIBERA_MOD_SWIRL, 3)});
    auto hash = kLbHashStart;
    addView(hash, instance.view());
    expect(hash, 7137117991173671079ull, "copies", 0);
}

}

int main()
{
    using namespace plan_tests;
    everyShapeAndModifier();
    randomChains();
    branchesAndMerge();
    groupsMoveTheirPart();
    groupTests();
    groupsFollowTheMesh();
    keepSplitsAMesh();
    onlyChangedStepsRun();
    manySteps();
    twistTravels();
    shapeAndValuesCountApart();
    pivots();
    thePlansOwnNumbers();
    failuresKeepTheView();
    refusals();
    samePlanIsShared();
    feedsPointSets();
    sameBitsEverywhere();
    copiesOnEveryShape();
    copiesFollowNormals();
    givenPointsAreAMeshs();
    copiesVary();
    copiesRunOnlyWhenNeeded();
    movingPoints();
    givenPointsBelongToThePlan();
    unknownCount();
    copyRefusals();
    copiesSameBitsEverywhere();
    std::cout << "geometry plan tests passed\n";
    return 0;
}
