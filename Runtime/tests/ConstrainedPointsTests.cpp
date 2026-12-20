// #193 Constrain Points on a world of its own (docs/design/constraint-domain.md §4): a chain of External Points the
// Constraint owns, linked by a Point Order topology over the set. Two promises every reader relies on:
// - new points from the game never show through: until the Constraint has run again, readers see its last result;
// - a world reused for a new instance starts like a new one: positions, velocities, rest lengths and broken links.
// Constraint Shapes (§12): every kind, outside and inside, with a radius and friction, and the limit of 8.
// Event Points of broken links (§11.1): one event a link, by id pair, read one frame after the break, at most 4096 a step.
#include "../Core/CpuParticles/LbCpuParticlesInternal.h"
#include "ProgramFixture.h"
#include "TestCheck.h"
#include "liberafx/LbCpuParticles.h"
#include "liberafx/LbFormatVersions.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <vector>

using namespace liberafx;
using namespace liberafx::cpu_particle_detail;

namespace constrained_points_tests_detail {
using Bytes = std::vector<std::uint8_t>;
constexpr auto kPoints = 6u;
constexpr auto kSpacing = 0.25f;

void u32(Bytes& out, std::uint32_t value)
{
    for (auto shift = 0; shift < 32; shift += 8) out.push_back(static_cast<std::uint8_t>(value >> shift));
}
template <class T> void raw(Bytes& out, T value)
{
    const auto at = out.size();
    out.resize(at + sizeof(T));
    std::memcpy(out.data() + at, &value, sizeof(T));
}

// Set 0: External Points "Chain" with Constrain Points; set 1: its links, a Point Order topology over set 0; with
// `events` set 2: Event Points of the links that broke, of set `brokenOf`, PointA and PointB in user columns 3 and 2.
struct Shapes final {
    std::vector<ConstraintShape> list;
    double radius = 0, friction = 0;
    std::uint32_t substeps = 2, iterations = 16;
};
Bytes worldBytes(double breakStretch, bool events = false, std::uint32_t brokenOf = 0, const Shapes& shapes = {})
{
    auto table = Bytes{'L', 'F', 'P', 'S'};
    u32(table, events ? 3 : 2);
    table.push_back(0);
    table.push_back(7);
    u32(table, 5);
    for (const auto letter : {'C', 'h', 'a', 'i', 'n'}) table.push_back(static_cast<std::uint8_t>(letter));
    const auto plainSuffix = [&] {
        u32(table, 0);      // tags
        table.push_back(0); // not weighted
        u32(table, 0);      // no rule
        table.push_back(0); // not sorted
    };
    plainSuffix();
    table.push_back(1); // constrained: links, iterations, substeps, then the settings
    u32(table, 1); u32(table, 1); u32(table, 0xffffffffu); u32(table, 0);
    u32(table, shapes.iterations); u32(table, shapes.substeps);
    for (const auto value : {0.0, 0.0, 0.01, breakStretch}) raw(table, value);
    for (const auto value : {0.0, -9.81, 0.0}) raw(table, value);
    raw(table, shapes.radius);
    raw(table, shapes.friction);
    u32(table, static_cast<std::uint32_t>(shapes.list.size()));
    for (const auto& shape : shapes.list)
    {
        u32(table, static_cast<std::uint32_t>(shape.shape) | (shape.inside ? 4u : 0u));
        for (const auto lane : {shape.center.x, shape.center.y, shape.center.z, shape.size.x, shape.size.y, shape.size.z}) raw(table, lane);
    }
    u32(table, 0); u32(table, 1); u32(table, 0xffffffffu); // user column 0 is InvMass, 1 is RestScale
    table.push_back(2); // Topology Points over Point Set 0
    table.push_back(2);
    u32(table, 0);
    u32(table, LIBERA_RIBBON_TOPOLOGY_POINT_ORDER);
    u32(table, 0); raw(table, 0.0); raw(table, 0.0f); u32(table, 64);
    raw(table, 1.0f); raw(table, 1.0f); raw(table, 0.0f);
    u32(table, 1);
    for (auto lane = 0; lane < 4; ++lane) raw(table, 0.0f); // centre, radius
    u32(table, 0); raw(table, 0.0f); u32(table, 0); u32(table, 0); u32(table, 0); u32(table, 0); raw(table, 0.0f);
    u32(table, 0); raw(table, 0.0f); u32(table, 0);
    u32(table, 0); // no custom rule
    plainSuffix();
    table.push_back(0);
    if (events)
    {
        table.push_back(14);
        u32(table, brokenOf);
        table.push_back(3);
        table.push_back(2);
        plainSuffix();
        table.push_back(0);
    }

    auto bytes = Bytes{};
    u32(bytes, formatVersions::kLbCpuParticlePackage);
    u32(bytes, 0); // no particle system
    u32(bytes, 0); // no Fields
    u32(bytes, static_cast<std::uint32_t>(table.size()));
    bytes.insert(bytes.end(), table.begin(), table.end());
    u32(bytes, 0); // no Local Fields
    return bytes;
}

// The points the game gives: a chain along +X, moved by `lift`, the first one pinned (InvMass 0).
std::shared_ptr<const PointSetMeshes> meshes(std::uint64_t revision, float lift, float restScale = 1)
{
    auto vertices = std::vector<LiberaProceduralModelVertex>(kPoints);
    for (auto point = 0u; point < kPoints; ++point)
    {
        vertices[point].position[0] = static_cast<float>(point) * kSpacing;
        vertices[point].position[1] = lift;
        vertices[point].normal[1] = 1;
    }
    auto view = LiberaProceduralModelView{};
    view.vertices = vertices.data();
    view.vertexCount = kPoints;
    auto set = std::make_shared<point_set::PointSet>();
    LIBERAFX_CHECK(set->configure(view) == Result::Ok);
    auto columns = std::vector<std::vector<float>>(2, std::vector<float>(kPoints * 4, 1.0f));
    columns[0][0] = 0;
    columns[1][(kPoints - 1) * 4] = restScale; // the free end's
    LIBERAFX_CHECK(set->setUserColumns(std::move(columns)) == Result::Ok);
    auto out = std::make_shared<PointSetMeshes>();
    out->sets.emplace_back(pointSetPointsKey("Chain"), std::move(set));
    out->revision = revision;
    return out;
}

struct World final {
    std::unique_ptr<CpuParticleWorld> world;
    std::shared_ptr<const PointSetMeshes> slot = meshes(1, 0);
    Program program;
    Instance root;
    alignas(16) std::array<double, 128> work{};

    explicit World(double breakStretch, bool events = false, const Shapes& shapes = {})
    {
        const auto bytes = worldBytes(breakStretch, events, 0, shapes);
        LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::Ok);
        world->usePointSetMeshes(&slot);
        const auto empty = runtime_test_fixture::promoteSimpleProgram({'L', 'F', 'X', 'B', 2, 0, 1, 0, 0, 0, 0, 0, 96, 0, 0, 0});
        LIBERAFX_CHECK(Program::load(empty.data(), empty.size(), program) == Result::Ok);
        LIBERAFX_CHECK(root.initialize(program, work.data(), work.size()) == Result::Ok);
    }
    void prepare() { LIBERAFX_CHECK(world->prepare(root) == Result::Ok); }
    void advance(int frame) { LIBERAFX_CHECK(world->advance(root, frame / 60.0, true, {}, 1 / 60.0) == Result::Ok); }
    std::vector<float> points() const
    {
        auto values = std::vector<float>{};
        auto indices = std::vector<std::uint32_t>{};
        auto primitive = std::uint8_t{};
        LIBERAFX_CHECK(world->freezePointSet(0, values, indices, primitive) == Result::Ok);
        return values;
    }
    std::size_t lines() const
    {
        auto values = std::vector<float>{};
        auto indices = std::vector<std::uint32_t>{};
        auto primitive = std::uint8_t{};
        LIBERAFX_CHECK(world->freezePointSet(1, values, indices, primitive) == Result::Ok);
        return indices.size();
    }
    std::vector<float> events() const
    {
        auto values = std::vector<float>{};
        auto indices = std::vector<std::uint32_t>{};
        auto primitive = std::uint8_t{};
        LIBERAFX_CHECK(world->freezePointSet(2, values, indices, primitive) == Result::Ok);
        return values;
    }
    // Every frame's points as the readers of that frame see them, then as the advance leaves them.
    std::vector<std::vector<float>> run(int frames)
    {
        auto out = std::vector<std::vector<float>>{};
        for (auto frame = 0; frame < frames; ++frame)
        {
            prepare();
            out.push_back(points());
            advance(frame);
            out.push_back(points());
        }
        return out;
    }
};

// The game sends its points again every frame (a moving actor): the frame's readers still see the constrained ones.
void runNewPoints()
{
    auto chain = World{0};
    auto last = chain.run(30).back();
    LIBERAFX_CHECK(last.size() >= kPoints * 3 && last[last.size() / kPoints * (kPoints - 1) + 1] < -0.5f); // the free end fell
    for (auto frame = 30; frame < 40; ++frame)
    {
        chain.slot = meshes(static_cast<std::uint64_t>(frame), 0.01f * static_cast<float>(frame));
        chain.prepare();
        LIBERAFX_CHECK(chain.points() == last);
        chain.advance(frame);
        last = chain.points();
    }
}

// RestScale of a point: a negative value counts as 0 (the link shortens to the mean of both ends), as on GPU
// (liberafx_constraint_parity_tests).
void runRestScale()
{
    const auto run = [](float restScale) {
        auto chain = World{0};
        chain.slot = meshes(2, 0, restScale);
        return chain.run(30);
    };
    const auto zero = run(0);
    LIBERAFX_CHECK(run(-1) == zero && run(-0.25f) == zero);
    LIBERAFX_CHECK(run(1) != zero);
}

void runReuse(double breakStretch)
{
    auto fresh = World{breakStretch}, reused = World{breakStretch};
    const auto expected = fresh.run(40);
    (void)reused.run(40);
    LIBERAFX_CHECK(reused.world->resetForPoolReuse() == Result::Ok);
    LIBERAFX_CHECK(fresh.lines() > 0 && reused.lines() == 0); // the last life's lines are gone with it
    LIBERAFX_CHECK(reused.run(40) == expected);
}

using collide_node_detail::CollideShape;

// The chain falls on each shape, outside and inside: every point but the pin keeps the Collide radius from it.
void runShapes()
{
    const auto left = ConstraintShape{CollideShape::Sphere, false, {0.45, -0.45, 0.02}, {0.2, 0, 0}};
    const auto right = ConstraintShape{CollideShape::Sphere, false, {1.0, -0.5, -0.02}, {0.2, 0, 0}};
    const Shapes cases[] = {
        {{{CollideShape::Plane, false, {0, -0.3, 0}, {0, 1, 0}}}},
        {{left}, 0.05},
        {{{CollideShape::Box, false, {0.7, -0.5, 0}, {0.3, 0.2, 0.4}}}, 0.02, 0.5},
        {{{CollideShape::Sphere, true, {0.6, 0, 0.1}, {0.75, 0, 0}}}, 0.05},
        {{{CollideShape::Box, true, {0.6, 0, 0.1}, {0.8, 0.25, 0.4}}}, 0.05},
        {{left, right}, 0.03}};
    for (const auto& item : cases)
    {
        const auto frames = World{0, false, item}.run(90);
        auto nearest = 1e9;
        for (auto frame = std::size_t{1}; frame < frames.size(); frame += 2) // after each advance
        {
            const auto& points = frames[frame];
            const auto stride = points.size() / kPoints;
            LIBERAFX_CHECK(points[0] == 0 && points[1] == 0 && points[2] == 0);
            for (const auto& shape : item.list)
                for (auto point = 1u; point < kPoints; ++point)
                {
                    const auto* at = &points[point * stride];
                    const auto contact = collide_node_detail::collideContact<double>(shape.shape, shape.inside, {at[0], at[1], at[2]}, shape.center, shape.size);
                    if (frame > 20) LIBERAFX_CHECK(contact.distance > item.radius - 1e-4);
                    nearest = std::min(nearest, contact.distance);
                }
        }
        LIBERAFX_CHECK(nearest < item.radius + 1e-3); // it touched one of them
    }
    // A pin stays where its source puts it, also in the middle of a shape.
    const auto around = Shapes{{{CollideShape::Sphere, false, {0, 0, 0}, {0.4, 0, 0}}}};
    const auto held = World{0, false, around}.run(30).back();
    LIBERAFX_CHECK(held[0] == 0 && held[1] == 0 && held[2] == 0);
}

// Friction: without it the chain slides along the floor as if nothing were there; a share of the sliding is lost a step, the
// same at any Substeps and Iterations; 1 holds a point that lies on the floor.
void runFriction()
{
    const auto floor = ConstraintShape{CollideShape::Plane, false, {}, {0, 1, 0}};
    const auto slide = [&](double friction, std::uint32_t substeps, std::uint32_t iterations) {
        auto core = ConstraintCore{};
        core.settings = ConstraintSettings{};
        core.settings.iterations = iterations;
        core.settings.substeps = substeps;
        core.settings.damping = 0;
        core.settings.collideFriction = friction;
        core.reserve(2, 1);
        core.shapes = {floor};
        LIBERAFX_CHECK(core.resize(2));
        // Two linked points on the floor that move together along it, pressed into it.
        for (auto step = 0; step < 2; ++step)
        {
            core.clearLinks();
            const auto link = std::array<std::uint64_t, 2>{1, 2};
            for (auto point = 0u; point < 2; ++point)
            {
                core.ids[point] = {point + 1, point};
                core.weight[point] = 1;
                for (auto axis = 0u; axis < 3; ++axis) core.start[axis][point] = core.end[axis][point] = axis == 0 ? point : 0;
                if (step == 1)
                {
                    core.end[0][point] += 0.1;
                    core.end[1][point] = -0.01;
                }
            }
            core.setLinks(&link, 1, false);
            core.step(step == 0 ? 0 : 1.0 / 60);
        }
        return core.read[0][0];
    };
    LIBERAFX_CHECK(std::abs(slide(0, 1, 8) - 0.1) < 1e-9 && std::abs(slide(0, 4, 8) - 0.1) < 1e-9);
    LIBERAFX_CHECK(std::abs(slide(0.5, 1, 8) - 0.05) < 1e-9 && slide(0.5, 1, 1) == slide(0.5, 1, 32));
    LIBERAFX_CHECK(std::abs(slide(1, 1, 8)) < 1e-9 && std::abs(slide(1, 4, 8)) < 1e-9);
}

// At most 8 shapes, and only the known kinds.
void runShapeBytes()
{
    auto world = std::unique_ptr<CpuParticleWorld>{};
    const auto create = [&](const std::vector<ConstraintShape>& list) {
        const auto bytes = worldBytes(0, false, 0, {list});
        return CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world);
    };
    const auto plane = ConstraintShape{CollideShape::Plane, false, {}, {0, 1, 0}};
    LIBERAFX_CHECK(create(std::vector<ConstraintShape>(kLbMaxConstraintShapes, plane)) == Result::Ok);
    LIBERAFX_CHECK(create(std::vector<ConstraintShape>(kLbMaxConstraintShapes + 1, plane)) == Result::InvalidBinary);
    LIBERAFX_CHECK(create({{CollideShape::Plane, true, {}, {0, 1, 0}}}) == Result::InvalidBinary);
    LIBERAFX_CHECK(create({{static_cast<CollideShape>(3), false, {}, {0, 1, 0}}}) == Result::InvalidBinary);
    LIBERAFX_CHECK(create({{CollideShape::Sphere, false, {std::nan(""), 0, 0}, {1, 0, 0}}}) == Result::InvalidBinary);
}

// A falling chain whose links snap: every broken link is one event, readers see it from the next frame's start, once.
void runBrokenLinks()
{
    auto chain = World{1.0001, true};
    auto plain = World{1.0001};
    const auto expected = plain.run(40);
    auto seen = std::vector<std::vector<float>>{}, moved = std::vector<std::vector<float>>{};
    for (auto frame = 0; frame < 40; ++frame)
    {
        chain.prepare();
        seen.push_back(chain.events()); // what this frame's readers see
        moved.push_back(chain.points());
        chain.advance(frame);
        moved.push_back(chain.points());
    }
    LIBERAFX_CHECK(moved == expected); // listening changes nothing
    const auto stride = expected.back().size() / kPoints;
    auto total = std::size_t{};
    LIBERAFX_CHECK(seen[0].empty() && seen[1].empty()); // the first step only captures the rest lengths
    for (const auto& frame : seen)
    {
        total += frame.size() / stride;
        for (auto at = std::size_t{}; at < frame.size(); at += stride)
        {
            const auto* normal = &frame[at + 3];
            LIBERAFX_CHECK(std::abs(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2] - 1) < 1e-5f);
            LIBERAFX_CHECK(frame[at] > 0 && frame[at] < kPoints * kSpacing * 1.1f); // between the chain's ends
        }
    }
    LIBERAFX_CHECK(total >= 1 && total <= kPoints - 1); // one a link at most
    LIBERAFX_CHECK(chain.world->drops().events == 0);
    // A pool's second life: no event of the last one, then the same ones again.
    LIBERAFX_CHECK(chain.world->resetForPoolReuse() == Result::Ok && chain.events().empty());
    for (auto frame = 0; frame < 40; ++frame)
    {
        chain.prepare();
        LIBERAFX_CHECK(chain.events() == seen[static_cast<std::size_t>(frame)]);
        chain.advance(frame);
    }
    // Only a set with a Constraint has broken links.
    auto world = std::unique_ptr<CpuParticleWorld>{};
    for (const auto of : {1u, 2u, 7u})
    {
        const auto bytes = worldBytes(1.5, true, of);
        LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::InvalidBinary);
    }
}

// Each point carries its link's two ends as user attributes, and the set counts its events.
void runEnds()
{
    auto library = PointSetLibrary{};
    auto source = PointSetSource{};
    source.events = kLbEventBroken;
    source.endColumns[0] = 3;
    source.endColumns[1] = 2;
    auto events = std::vector<EventPoint>(3);
    for (auto index = 0u; index < 3; ++index)
    {
        events[index].kind = index == 1 ? kLbEventDeath : kLbEventBroken;
        events[index].ends[0] = static_cast<float>(index);
        events[index].ends[1] = static_cast<float>(index + 10);
    }
    for (auto frame = 1; frame <= 2; ++frame)
    {
        LIBERAFX_CHECK(library.captureEvents(source, events) == Result::Ok);
        const auto* columns = source.set->userColumns();
        LIBERAFX_CHECK(columns && columns->size() == 4 && (*columns)[0].empty() && (*columns)[1].empty());
        LIBERAFX_CHECK((*columns)[3] == std::vector<float>({0, 0, 0, 0, 2, 0, 0, 0}));
        LIBERAFX_CHECK((*columns)[2] == std::vector<float>({10, 0, 0, 0, 12, 0, 0, 0}));
        LIBERAFX_CHECK(source.eventTotal == frame * 2);
    }
    LIBERAFX_CHECK(library.captureEvents(source, {}) == Result::Ok && source.eventTotal == 4);
}

// The solver's list itself: pairs of points pulled apart to several times their rest length in one step.
void runBreakList(std::uint32_t pairs)
{
    auto core = ConstraintCore{};
    core.recordBreaks = true;
    core.settings.iterations = 4;
    core.settings.breakStretch = 2;
    core.reserve(pairs * std::size_t{2}, pairs);
    const auto step = [&](double gap, double dt) {
        LIBERAFX_CHECK(core.resize(pairs * std::size_t{2}));
        core.clearLinks();
        for (auto pair = 0u; pair < pairs; ++pair)
        {
            // Link ids and point order run against each other; every other pair breaks in a later pass than its neighbour.
            const auto a = std::uint64_t{pairs - pair} * 2, b = a + 1;
            const auto stretch = pair % 2 != 0 ? gap : gap * 3;
            for (auto end = 0u; end < 2; ++end)
            {
                const auto point = pair * 2 + end;
                core.ids[point] = {a + end, point};
                core.weight[point] = end;
                const double at[3] = {end * stretch, static_cast<double>(pair), 0};
                for (auto axis = 0u; axis < 3; ++axis) core.start[axis][point] = core.end[axis][point] = at[axis];
            }
            const auto link = std::array<std::uint64_t, 2>{b, a};
            core.setLinks(&link, 1, false);
        }
        core.step(dt);
    };
    step(1, 0);
    LIBERAFX_CHECK(core.breaks.empty());
    // Rest lengths 1 and 3; both kinds are now five times as long.
    step(5, 1.0 / 60);
    const auto kept = std::min<std::size_t>(pairs, kLbMaxEventPoints);
    LIBERAFX_CHECK(core.broke == pairs && core.breaks.size() == kept && core.droppedBreaks == pairs - kept);
    for (auto index = std::size_t{}; index < kept; ++index)
    {
        const auto& item = core.breaks[index];
        const auto pair = pairs - 1 - index;
        const auto rest = pair % 2 != 0 ? 1.0 : 3.0;
        LIBERAFX_CHECK(item.a == (index + 1) * 2 && item.b == item.a + 1); // the lowest pairs, in order
        LIBERAFX_CHECK(item.pointA == pair * 2 && item.pointB == pair * 2 + 1);
        LIBERAFX_CHECK(item.rest == rest && std::abs(item.stretch - 4) < 1e-9 && item.direction[0] == 1);
        LIBERAFX_CHECK(std::abs(item.middle[0] - rest * 2.5) < 1e-9 && item.middle[1] == static_cast<double>(pair));
    }
    step(5, 1.0 / 60);
    LIBERAFX_CHECK(core.breaks.empty() && core.droppedBreaks == 0); // once
}
}

int main()
{
    using namespace constrained_points_tests_detail;
    runNewPoints();
    runShapes();
    runFriction();
    runShapeBytes();
    runRestScale();
    runReuse(0);
    runReuse(1.0001); // the links snap while the chain falls
    runBrokenLinks();
    runEnds();
    runBreakList(9);
    runBreakList(kLbMaxEventPoints + 100);
    std::cout << "Constrained Point Sets: new points and reused worlds passed.\n";
    return 0;
}
