// #193 Constrain Points on a world of its own (docs/design/constraint-domain.md §4): a chain of External Points the
// Constraint owns, linked by a Point Order topology over the set. Two promises every reader relies on:
// - new points from the game never show through: until the Constraint has run again, readers see its last result;
// - a world reused for a new instance starts like a new one: positions, velocities, rest lengths and broken links.
// Constraint Shapes (§12): every kind, outside and inside, with a radius and friction, and the limit of 8.
// Shared Points (§11.2): a chain a publisher, state that follows the point, chains that go at once, a moving effect.
// Event Points of broken links (§11.1): one event a link, by id pair, read one frame after the break, at most 4096 a step.
#include "../../Source/Particles/LbCpuParticlesInternal.h"
#include "../../Source/PointSets/LbSharedPointSetsInternal.h"
#include "../../Source/Renderer/Ribbon/LbRibbonTopologyInternal.h"
#include "../Vm/ProgramFixture.h"
#include "../TestCheck.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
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
    bool shared = false; // set 0 reads the shared name "Lamp/Chain" with InvMass in user column 0 instead
    bool constrained = true;
    std::uint32_t rule = LIBERA_RIBBON_TOPOLOGY_POINT_ORDER;
    float spatialRadius = 0; // Spatial
};
Bytes worldBytes(double breakStretch, bool events = false, std::uint32_t brokenOf = 0, const Shapes& shapes = {})
{
    auto table = Bytes{'L', 'F', 'P', 'S'};
    u32(table, events ? 3 : 2);
    table.push_back(0);
    const auto text = [&](const std::string& value) {
        u32(table, static_cast<std::uint32_t>(value.size()));
        table.insert(table.end(), value.begin(), value.end());
    };
    table.push_back(shapes.shared ? 12 : 7);
    if (shapes.shared)
    {
        table.push_back(1);
        text("Lamp/Chain");
        table.insert(table.end(), {1, 0}); // #356: two bytes for the number of attributes and for a column
        text("InvMass");
        table.insert(table.end(), {0, 0, 0}); // column 0, as it was published
    }
    else text("Chain");
    const auto plainSuffix = [&] {
        u32(table, 0);      // tags
        table.push_back(0); // not weighted
        u32(table, 0);      // no rule
        table.push_back(0); // not sorted
    };
    plainSuffix();
    if (shapes.constrained)
    {
        table.push_back(1); // constrained: links, iterations, substeps, then the settings
        u32(table, 1); u32(table, 1); u32(table, 0xffffffffu); u32(table, 0); u32(table, 0xffffffffu); u32(table, 0); // no Bend, no Tethers (#174)
        u32(table, shapes.iterations); u32(table, shapes.substeps);
        for (const auto value : {0.0, 0.0, 0.01, breakStretch}) raw(table, value);
        for (const auto value : {0.0, -9.81, 0.0}) raw(table, value);
        raw(table, shapes.radius);
        raw(table, shapes.friction);
        raw(table, 1.0); // Tether Length
        u32(table, static_cast<std::uint32_t>(shapes.list.size()));
        for (const auto& shape : shapes.list)
        {
            u32(table, static_cast<std::uint32_t>(shape.shape) | (shape.inside ? 4u : 0u) | (shape.matrix ? 8u : 0u));
            for (const auto lane : {shape.center.x, shape.center.y, shape.center.z, shape.size.x, shape.size.y, shape.size.z}) raw(table, lane);
            if (shape.matrix)
                for (const auto& row : shape.rows) table.insert(table.end(), row.begin(), row.end());
        }
        u32(table, 0); u32(table, 1); u32(table, 0xffffffffu); // user column 0 is InvMass, 1 is RestScale
    }
    else table.push_back(0);
    table.push_back(2); // Topology Points over Point Set 0
    table.push_back(2);
    u32(table, 0);
    u32(table, shapes.rule);
    u32(table, 0); raw(table, 0.0); raw(table, 0.0f); u32(table, 64);
    raw(table, 1.0f); raw(table, 1.0f); raw(table, 0.0f);
    u32(table, 1);
    for (auto lane = 0; lane < 3; ++lane) raw(table, 0.0f); // centre
    raw(table, shapes.spatialRadius);
    u32(table, shapes.spatialRadius > 0 ? 4u : 0u); raw(table, 0.0f); u32(table, 0); u32(table, 0); u32(table, 0); u32(table, 0); raw(table, 0.0f);
    u32(table, 0); raw(table, 0.0f); u32(table, 0);
    if (shapes.rule == LIBERA_RIBBON_TOPOLOGY_SPATIAL) u32(table, 0); // no Join Group (#524)
    u32(table, 0); // no custom rule
    plainSuffix();
    table.push_back(0);
    if (events)
    {
        table.push_back(14);
        u32(table, brokenOf);
        table.insert(table.end(), {3, 0}); // PointA and PointB, two bytes each (#356)
        table.insert(table.end(), {2, 0});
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
    void prepare() { LIBERAFX_CHECK(world->prepare(root, 0) == Result::Ok); }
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

// Three chains of one shared name: what a lamp publishes is its own chain, hung from its first point.
struct Lamps final {
    static constexpr auto kLinks = 4u;
    shared_points::Registry registry;
    World chain;
    std::uint64_t revision = 1;
    int frame = 0;
    double origin[3] = {};

    explicit Lamps(bool constrained = true, std::uint32_t rule = LIBERA_RIBBON_TOPOLOGY_POINT_ORDER, float radius = 0)
        : chain{0, false, [&] {
              auto shapes = Shapes{};
              shapes.shared = true;
              shapes.constrained = constrained;
              shapes.rule = rule;
              shapes.spatialRadius = radius;
              return shapes;
          }()}
    {
    }

    // The points of lamp `lamp` along +X from (0, lift, lamp); `order` gives their places in what it publishes.
    void publish(std::uint64_t lamp, double lift = 0, const std::vector<std::uint64_t>& order = {0, 1, 2, 3}, std::uint64_t strip = 0)
    {
        auto positions = std::vector<double>{};
        auto ids = std::vector<std::uint64_t>{};
        auto mass = std::vector<float>{};
        for (const auto point : order)
        {
            positions.insert(positions.end(), {static_cast<double>(point) * kSpacing, lift, static_cast<double>(lamp)});
            ids.push_back(point + 1 + (point >= 2 ? strip << 32 : 0));
            mass.insert(mass.end(), {point == 0 ? 0.0f : 1.0f, 0, 0, 0});
        }
        LIBERAFX_CHECK(registry.setPoints(lamp, "Lamp/Chain", positions.data(), ids.data(), ids.size(), {"InvMass"}, mass.data()) == Result::Ok);
    }
    void remove(std::uint64_t lamp) { LIBERAFX_CHECK(registry.removePublisher(lamp) == Result::Ok); }
    void advance(int frames = 1)
    {
        for (; frames > 0; --frames)
        {
            registry.beginAdvance();
            auto next = std::make_shared<PointSetMeshes>();
            for (const auto& read : chain.world->sharedPointReads())
            {
                const auto current = chain.slot && !chain.slot->sets.empty() ? chain.slot->sets[0].second : nullptr;
                auto built = std::shared_ptr<const point_set::PointSet>{};
                LIBERAFX_CHECK(registry.build(this, read, origin, current, built) == Result::Ok && built);
                next->sets.emplace_back(pointSetSharedKey(read.key), std::move(built));
            }
            registry.endAdvance();
            next->revision = ++revision;
            chain.slot = std::move(next);
            chain.prepare();
            chain.advance(frame++);
        }
    }
    // The places of one lamp's points in the world, in the order of their ids; empty when it has no slot.
    std::vector<std::array<double, 3>> lamp(std::uint64_t number) const
    {
        const auto points = chain.points();
        const auto& set = *chain.slot->sets[0].second;
        const auto stride = set.count(point_set::Domain::Point) == 0 ? 1 : points.size() / set.count(point_set::Domain::Point);
        auto out = std::vector<std::array<double, 3>>{};
        for (auto at = std::size_t{}; at < points.size(); at += stride)
            if (std::abs(points[at + 2] + origin[2] - static_cast<double>(number)) < 0.01)
                out.push_back({points[at] + origin[0], points[at + 1] + origin[1], points[at + 2] + origin[2]});
        std::sort(out.begin(), out.end());
        return out;
    }
};

auto same(const std::vector<std::array<double, 3>>& a, const std::vector<std::array<double, 3>>& b, double tolerance) -> bool
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [&](const auto& x, const auto& y) {
        return std::abs(x[0] - y[0]) <= tolerance && std::abs(x[1] - y[1]) <= tolerance && std::abs(x[2] - y[2]) <= tolerance;
    });
}

void runSharedChains()
{
    constexpr auto kLineIndices = (Lamps::kLinks - 1) * 2; // a chain's segments as pairs of points
    auto alone = Lamps{};
    alone.publish(2);
    alone.advance(40);
    const auto expected = alone.lamp(2);
    LIBERAFX_CHECK(expected.size() == Lamps::kLinks && alone.chain.lines() == kLineIndices);
    const auto lowest = [](const auto& points) {
        auto low = 1e9;
        for (const auto& point : points) low = std::min(low, point[1]);
        return low;
    };
    LIBERAFX_CHECK(lowest(expected) < -0.4); // it hangs from its hook

    // Three lamps: no line joins two of them, each moves like one that is alone, whatever the order they publish in.
    auto forward = Lamps{}, backward = Lamps{};
    for (const auto lamp : {1u, 2u, 3u}) forward.publish(lamp);
    for (const auto lamp : {3u, 2u, 1u}) backward.publish(lamp);
    forward.advance(20);
    backward.advance(20);
    LIBERAFX_CHECK(forward.chain.lines() == 3 * kLineIndices && forward.chain.points() == backward.chain.points());

    // One goes: its line goes in that frame, its points stay where they hung, the others do not notice. Its places are
    // taken after the grace by a new lamp, which starts afresh.
    const auto hung = forward.lamp(1);
    forward.remove(1);
    forward.advance();
    LIBERAFX_CHECK(forward.chain.lines() == 2 * kLineIndices && same(forward.lamp(1), hung, 0));
    forward.advance(19);
    LIBERAFX_CHECK(same(forward.lamp(2), expected, 1e-6) && same(forward.lamp(1), hung, 0));
    forward.advance(static_cast<int>(shared_points::kLbSharedPointSlotGrace));
    forward.publish(5);
    forward.advance();
    auto start = std::vector<std::array<double, 3>>{};
    for (auto point = 0u; point < Lamps::kLinks; ++point) start.push_back({point * static_cast<double>(kSpacing), 0, 5});
    LIBERAFX_CHECK(same(forward.lamp(5), start, 1e-6) && forward.lamp(1).empty() && forward.chain.lines() == 3 * kLineIndices);
    forward.advance(39);
    auto moved = forward.lamp(5);
    for (auto& point : moved) point[2] -= 3;
    LIBERAFX_CHECK(same(moved, expected, 1e-5));

    // A lamp that comes back within the grace hangs afresh too.
    auto back = Lamps{};
    back.publish(1);
    back.publish(2);
    back.advance(20);
    back.remove(2);
    back.advance(5);
    back.publish(2);
    back.advance(40);
    LIBERAFX_CHECK(same(back.lamp(2), expected, 1e-6));

    // The pins follow their lamp, and the points keep their state when the lamp gives them in another order.
    auto order = Lamps{};
    order.publish(2);
    order.advance(20);
    const auto before = order.lamp(2);
    order.publish(2, 0, {0, 2, 1, 3});
    order.advance();
    LIBERAFX_CHECK(same(order.lamp(2), before, 0.1) && order.chain.lines() == kLineIndices);
    auto raised = Lamps{};
    raised.publish(2);
    raised.advance(20);
    raised.publish(2, 1);
    raised.advance(200);
    const auto lifted = raised.lamp(2);
    LIBERAFX_CHECK(std::count(lifted.begin(), lifted.end(), std::array<double, 3>{0, 1, 2}) == 1); // the hook
    LIBERAFX_CHECK(lowest(lifted) > 1 - Lamps::kLinks * kSpacing && lowest(lifted) < 0.6);         // and the chain below it

    // Ids with another high half are a chain of their own.
    auto two = Lamps{};
    two.publish(2, 0, {0, 1, 2, 3}, 1);
    two.advance(2);
    LIBERAFX_CHECK(two.chain.lines() == kLineIndices - 2);

    // The effect moves: the chains stay in the world.
    auto carried = Lamps{};
    carried.publish(2);
    for (auto step = 0; step < 40; ++step)
    {
        carried.origin[0] = step * 0.25;
        carried.advance();
    }
    LIBERAFX_CHECK(same(carried.lamp(2), expected, 1e-4));

    // Nothing published, or everything gone: no line and no failure.
    auto none = Lamps{};
    none.advance(3);
    none.publish(1);
    none.advance(3);
    none.remove(1);
    none.advance(130);
    LIBERAFX_CHECK(none.chain.lines() == 0 && none.chain.points().empty());
}

// Sources of one point each under one name. Without a Constraint a line joins them, and a removed one stays in it for the
// grace. With one, Point Order has nothing to join; Spatial still joins neighbours of different sources.
void runSinglePointSources()
{
    const auto three = [](Lamps& lamps) {
        for (const auto lamp : {1u, 2u, 3u}) lamps.publish(lamp, 0, {0});
        lamps.advance(2);
    };
    auto joined = Lamps{false};
    three(joined);
    LIBERAFX_CHECK(joined.chain.lines() == 4); // two segments through three points
    joined.remove(2);
    joined.advance(2);
    LIBERAFX_CHECK(joined.chain.lines() == 4);

    auto whole = Lamps{false};
    whole.publish(1);
    whole.publish(2);
    whole.advance(2);
    LIBERAFX_CHECK(whole.chain.lines() == (2 * Lamps::kLinks - 1) * 2);

    auto split = Lamps{};
    three(split);
    LIBERAFX_CHECK(split.chain.lines() == 0);

    auto nearby = Lamps{true, LIBERA_RIBBON_TOPOLOGY_SPATIAL, 1.5f}; // the sources are 1 apart
    three(nearby);
    LIBERAFX_CHECK(nearby.chain.lines() == 4);
    nearby.remove(2);
    nearby.advance(2);
    LIBERAFX_CHECK(nearby.chain.lines() == 0);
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
            core.setLinks(&link, 1, liberafx::cpu_particle_detail::ConstraintLinkKind::Stretch);
            core.step(step == 0 ? 0 : 1.0 / 60);
        }
        return core.read[0][0];
    };
    LIBERAFX_CHECK(std::abs(slide(0, 1, 8) - 0.1) < 1e-9 && std::abs(slide(0, 4, 8) - 0.1) < 1e-9);
    LIBERAFX_CHECK(std::abs(slide(0.5, 1, 8) - 0.05) < 1e-9 && slide(0.5, 1, 1) == slide(0.5, 1, 32));
    LIBERAFX_CHECK(std::abs(slide(1, 1, 8)) < 1e-9 && std::abs(slide(1, 4, 8)) < 1e-9);
}

// #461 a shape with a Matrix: two linked points of `at`, at rest, meet it in one step from its last place to the new one.
struct Moved final { std::array<double, 3> position[2], velocity[2]; };
auto moveShape(ConstraintShape shape, const world_field::Matrix& to, const std::array<double, 3> (&at)[2], double friction, std::uint32_t substeps) -> Moved
{
    auto core = ConstraintCore{};
    core.settings = ConstraintSettings{};
    core.settings.iterations = 8;
    core.settings.substeps = substeps;
    core.settings.damping = 0;
    core.settings.collideFriction = friction;
    core.reserve(2, 1);
    shape.matrix = true;
    shape.to = to;
    core.shapes = {shape};
    LIBERAFX_CHECK(core.resize(2));
    const auto link = std::array<std::uint64_t, 2>{1, 2};
    core.setLinks(&link, 1, liberafx::cpu_particle_detail::ConstraintLinkKind::Stretch);
    for (auto point = 0u; point < 2; ++point)
    {
        core.ids[point] = {point + 1, point};
        core.weight[point] = 1;
        for (auto axis = 0u; axis < 3; ++axis) core.start[axis][point] = core.end[axis][point] = at[point][axis];
    }
    core.step(0.1);
    auto out = Moved{};
    for (auto point = 0u; point < 2; ++point)
        for (auto axis = 0u; axis < 3; ++axis)
        {
            out.position[point][axis] = core.read[axis][point];
            out.velocity[point][axis] = core.velocity[axis][point];
        }
    return out;
}

void runMovingShapes()
{
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
    const auto at = [](double x, double y, double z) { return world_field::Matrix{1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z, 0, 0, 0, 1}; };
    const auto floor = ConstraintShape{CollideShape::Plane, false, {}, {0, 1, 0}};
    const std::array<double, 3> resting[2] = {{0, 0, 0}, {1, 0, 0}};
    for (const auto substeps : {1u, 4u})
    {
        // A lift: what lies on it goes up with it and has its speed (0.2 m in 0.1 s), with no friction needed.
        const auto lifted = moveShape(floor, at(0, 0.2, 0), resting, 0, substeps);
        // A belt: with friction 1 it takes what lies on it along; without friction it slides away below.
        const auto belt = moveShape(floor, at(0.3, 0, 0), resting, 1, substeps);
        const auto ice = moveShape(floor, at(0.3, 0, 0), resting, 0, substeps);
        for (auto point = 0u; point < 2; ++point)
        {
            LIBERAFX_CHECK(near(lifted.position[point][1], 0.2) && near(lifted.velocity[point][1], 2));
            LIBERAFX_CHECK(near(belt.position[point][0], point + 0.3) && near(belt.velocity[point][0], 3) && near(belt.position[point][1], 0));
            LIBERAFX_CHECK(near(ice.position[point][0], point) && near(ice.velocity[point][0], 0));
        }
    }
    // A box that is turned by 45 degrees about Z and made twice as long: its corner reaches 2 x sqrt(1/2) + sqrt(1/2) up.
    const auto s = std::sqrt(0.5);
    const auto box = ConstraintShape{CollideShape::Box, false, {}, {1, 1, 1}};
    auto turned = box;
    turned.from = {2 * s, -s, 0, 5, 2 * s, s, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const std::array<double, 3> above[2] = {{5 + s, 3 * s + 0.01, 0}, {5 + s, 3 * s + 1.01, 0}}; // just over the corner: free
    LIBERAFX_CHECK(near(moveShape(turned, turned.from, above, 0, 1).position[0][1], above[0][1]));
    const std::array<double, 3> within[2] = {{5 - s * 0.9, s * 0.9, 0}, {5 - s * 2, s * 2, 0}}; // under the middle of the short way's face
    const auto out = moveShape(turned, turned.from, within, 0, 1);
    LIBERAFX_CHECK((out.position[0][0] - 5) * -s + out.position[0][1] * s > 1 - 1e-3); // pushed out through that face
    // A ball takes its largest scale.
    const auto ball = ConstraintShape{CollideShape::Sphere, false, {}, {0.5, 0, 0}};
    auto grown = ball;
    grown.from = {1, 0, 0, 0, 0, 3, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const std::array<double, 3> beside[2] = {{1, 0, 0}, {3, 0, 0}};
    LIBERAFX_CHECK(moveShape(grown, grown.from, beside, 0, 1).position[0][0] > 1.4);
    // A floor that turns by 90 degrees about Y with friction 1 turns what lies on it: the way through the middle of the turn.
    const auto wheel = moveShape(floor, {0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 0, 1}, resting, 1, 8);
    LIBERAFX_CHECK(std::abs(wheel.position[1][0] - wheel.position[0][0]) < 1e-6 && std::abs(wheel.position[1][2] - wheel.position[0][2] + 1) < 1e-6);
    // A matrix with no size is still a shape.
    const auto flat = moveShape(box, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, resting, 1, 2);
    LIBERAFX_CHECK(std::isfinite(flat.position[0][0]) && std::isfinite(flat.velocity[1][1]));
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
    auto moving = plane;
    moving.matrix = true;
    LIBERAFX_CHECK(create({moving, plane}) == Result::Ok);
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
            core.setLinks(&link, 1, liberafx::cpu_particle_detail::ConstraintLinkKind::Stretch);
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

// #581: points that would fall farther than a float can say stay where they are, and the effect plays on.
void runTooFar()
{
    auto chain = World{0};
    const auto before = chain.run(10).back();
    chain.prepare();
    LIBERAFX_CHECK(chain.world->advance(chain.root, 1e25, true, {}, 1 / 60.0) == Result::Ok);
    const auto after = chain.points();
    LIBERAFX_CHECK(after.size() == before.size() && std::all_of(after.begin(), after.end(), [](float value) { return std::isfinite(value); }));
}

// #581: a particle that a Constraint moves keeps numbers that a float holds, and a topology that cannot read a particle
// leaves the links of the step before.
void runParticlesTooFar()
{
    auto library = PointSetLibrary{};
    library.loaded = true;
    library.sources.push_back(std::make_unique<PointSetSource>());
    auto& source = *library.sources[0];
    auto desc = LiberaRibbonTopologyDesc{};
    desc.rule = LIBERA_RIBBON_TOPOLOGY_POINT_ORDER;
    desc.maxParticles = source.topologyMax = 8;
    desc.tailWidth = desc.tailAlpha = 1;
    desc.subdivisions = 1;
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &source.topology) == LIBERA_OK);
    auto storage = ParticleStorage{};
    storage.initialize(2, ConstraintSolver::channels);
    auto solver = ConstraintSolver{};
    solver.cards.resize(1);
    solver.cards[0].stretchSource = 0;
    solver.cards[0].stretchCount = 1;
    solver.cards[0].topologies = {0};
    solver.cards[0].core.settings.iterations = solver.cards[0].core.settings.substeps = 1;
    solver.reserve(2);
    for (auto slot = 0u; slot < 2; ++slot)
    {
        storage.active[slot] = 1;
        storage.id[slot] = slot + 1;
        storage.life[slot] = 1;
        storage.position[0][slot] = static_cast<float>(slot);
        storage.custom[3][slot] = 1; // InvMass
        for (auto lane = 0u; lane < 4; ++lane) storage.color[lane][slot] = 1;
    }
    const auto step = [&](double time) {
        return solver.run(storage, 2, time, 1 / 60.0, 3, &library);
    };
    LIBERAFX_CHECK(solver.begin(storage, 2) == Result::Ok && step(0) == Result::Ok);
    LIBERAFX_CHECK(source.topology->links.size() == 1);
    // One goes 3e38 m in one step: its place is a number, its speed would be none.
    LIBERAFX_CHECK(solver.begin(storage, 2) == Result::Ok);
    storage.position[0][1] = 3e38f;
    LIBERAFX_CHECK(step(1 / 60.0) == Result::Ok);
    for (auto slot = 0u; slot < 2; ++slot)
        for (auto axis = 0u; axis < 3; ++axis)
            LIBERAFX_CHECK(std::isfinite(storage.position[axis][slot]) && std::isfinite(storage.velocity[axis][slot]));
    storage.position[0][1] = std::numeric_limits<float>::infinity();
    LIBERAFX_CHECK(solver.begin(storage, 2) == Result::Ok && step(2 / 60.0) == Result::Ok);
    LIBERAFX_CHECK(source.topology->links.size() == 1);
}
}

int main()
{
    using namespace constrained_points_tests_detail;
    runNewPoints();
    runSharedChains();
    runSinglePointSources();
    runShapes();
    runFriction();
    runMovingShapes();
    runShapeBytes();
    runRestScale();
    runReuse(0);
    runReuse(1.0001); // the links snap while the chain falls
    runBrokenLinks();
    runEnds();
    runTooFar();
    runParticlesTooFar();
    runBreakList(9);
    runBreakList(kLbMaxEventPoints + 100);
    std::cout << "Constrained Point Sets: new points and reused worlds passed.\n";
    return 0;
}
