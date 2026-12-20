// #193 Constrain Points on a world of its own (docs/design/constraint-domain.md §4): a chain of External Points the
// Constraint owns, linked by a Point Order topology over the set. Two promises every reader relies on:
// - new points from the game never show through: until the Constraint has run again, readers see its last result;
// - a world reused for a new instance starts like a new one: positions, velocities, rest lengths and broken links.
#include "../Core/CpuParticles/LbCpuParticlesInternal.h"
#include "ProgramFixture.h"
#include "TestCheck.h"
#include "liberafx/LbCpuParticles.h"
#include "liberafx/LbFormatVersions.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <vector>

using namespace liberafx;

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

// Set 0: External Points "Chain" with Constrain Points; set 1: its links, a Point Order topology over set 0.
Bytes worldBytes(double breakStretch)
{
    auto table = Bytes{'L', 'F', 'P', 'S'};
    u32(table, 2);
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
    u32(table, 16); u32(table, 2);
    for (const auto value : {0.0, 0.0, 0.01, breakStretch}) raw(table, value);
    for (const auto value : {0.0, -9.81, 0.0}) raw(table, value);
    for (auto lane = 0; lane < 4; ++lane) raw(table, 0.0);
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

    explicit World(double breakStretch)
    {
        const auto bytes = worldBytes(breakStretch);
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
}

int main()
{
    using namespace constrained_points_tests_detail;
    runNewPoints();
    runRestScale();
    runReuse(0);
    runReuse(1.0001); // the links snap while the chain falls
    std::cout << "Constrained Point Sets: new points and reused worlds passed.\n";
    return 0;
}
