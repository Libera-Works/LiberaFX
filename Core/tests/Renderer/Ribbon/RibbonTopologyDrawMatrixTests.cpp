// #92: particle topologies run in effect world: positions are placed before the rule runs, so two producers
// merged into one Ribbon renderer meet in effect world and a Trail keeps the effect-world positions it recorded.
// #286: one Draw Matrix per point, the drawer's: a particle's own card uses the producer's Draw Matrix
// (sourceDrawRows), a Direct Draw's card its own (drawRows) on the producer's simulation positions.
#include "liberafx/engine/Renderer/LbRibbonAdapter.h"
#include <array>
#include "../../TestCheck.h"
#include <cmath>
#include <cstdio>
#include <map>
#include <vector>

namespace {
using namespace liberafx::ribbon_adapter;

auto rowsOf(std::uint8_t first) -> std::array<Id, 4>
{
    auto rows = std::array<Id, 4>{};
    for (auto row = 0u; row < 4u; ++row) rows[row][15] = static_cast<std::uint8_t>(first + row);
    return rows;
}

// Row-major Draw Matrices by row id (translation at column 3).
struct Matrices {
    std::map<std::uint8_t, std::array<double, 4>> rows;
    void set(std::uint8_t first, const std::array<double, 16>& m)
    {
        for (auto row = 0u; row < 4u; ++row) rows[static_cast<std::uint8_t>(first + row)] = {m[row * 4], m[row * 4 + 1], m[row * 4 + 2], m[row * 4 + 3]};
    }
    auto read() -> Read
    {
        return Read{[this](const Id& id, double* output, std::uint8_t& width) -> LiberaResult {
            const auto found = rows.find(id[15]);
            if (found == rows.end()) return LIBERA_NODE_NOT_FOUND;
            for (auto lane = 0u; lane < 4u; ++lane) output[lane] = found->second[lane];
            width = 4;
            return LIBERA_OK;
        }};
    }
};

auto translate(double x, double y, double z) -> std::array<double, 16>
{
    return {1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z, 0, 0, 0, 1};
}

auto particlesOf(const std::vector<std::array<float, 3>>& positions) -> ReadParticles
{
    return ReadParticles{[positions](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t capacity,
        std::uint32_t& written) -> LiberaResult {
        written = 0;
        for (auto index = first; index < positions.size() && written < capacity; ++index, ++written)
        {
            auto& particle = output[written];
            particle = {};
            particle.id = index + 1;
            for (auto lane = 0u; lane < 3u; ++lane) particle.position[lane] = positions[index][lane];
            particle.size[0] = particle.size[1] = 1;
            particle.color[0] = particle.color[1] = particle.color[2] = particle.color[3] = 1;
        }
        return LIBERA_OK;
    }};
}

// Centre of each strip point (the pair of vertices across the ribbon).
auto centres(const Geometry& geometry) -> std::vector<std::array<float, 3>>
{
    auto output = std::vector<std::array<float, 3>>{};
    const auto& vertices = geometry.vertices();
    for (auto index = 0u; index + 1u < geometry.counts().vertices; index += 2u)
        output.push_back({(vertices[index].x + vertices[index + 1].x) * 0.5f, (vertices[index].y + vertices[index + 1].y) * 0.5f,
            (vertices[index].z + vertices[index + 1].z) * 0.5f});
    return output;
}

auto near(const std::array<float, 3>& value, float x, float y, float z) -> bool
{
    return std::abs(value[0] - x) < 1e-4f && std::abs(value[1] - y) < 1e-4f && std::abs(value[2] - z) < 1e-4f;
}

auto contains(const std::vector<std::array<float, 3>>& values, float x, float y, float z) -> bool
{
    for (const auto& value : values)
        if (near(value, x, y, z)) return true;
    return false;
}

auto ribbon(std::uint32_t rule, std::uint8_t source) -> Definition
{
    auto definition = Definition{};
    definition.source[15] = source;
    definition.particles = true;
    definition.topology = {rule, rule == LIBERA_RIBBON_TOPOLOGY_TRAIL ? 8u : 0u, rule == LIBERA_RIBBON_TOPOLOGY_TRAIL ? 10.0 : 0.0,
        0, 16, 1, 1, 0, 1};
    definition.options = {0, 0, 0, 0, 1, 0, 0, 0, 1};
    definition.inputs = {{"width", {}, {0.2, 0, 0, 0}, 1, 0, false}, {"tint", {}, {1, 1, 1, 1}, 4, 0, false}};
    return definition;
}
} // namespace

int main()
{
    auto matrices = Matrices{};
    const auto read = matrices.read();
    const auto simulation = std::vector<std::array<float, 3>>{{0, 0, 0}, {1, 0, 0}};
    {
        // A Merge of two producers with different Draw Matrices: one Ribbon renderer per branch, both in effect world.
        // A: a particle's card, its producer translated by (10, 0, 0). B: a Direct Draw's card, a quarter turn about Z
        // then (0, 5, 0) by its own Draw Matrix (the producer's Draw Matrix, scale 2, does not reach it).
        matrices.set(10, translate(10, 0, 0));
        matrices.set(20, {0, -1, 0, 0, 1, 0, 0, 5, 0, 0, 1, 0, 0, 0, 0, 1});
        matrices.set(30, {2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1});
        auto a = ribbon(LIBERA_RIBBON_TOPOLOGY_CHAIN, 1);
        a.sourceDrawRows = rowsOf(10);
        a.hasSourceDrawRows = true;
        auto b = ribbon(LIBERA_RIBBON_TOPOLOGY_CHAIN, 2);
        b.drawRows = rowsOf(20);
        b.hasDrawRows = true;
        LIBERAFX_CHECK(validate(a) && validate(b));
        auto history = HistoryScope{};
        auto ga = Geometry(a), gb = Geometry(b);
        LIBERAFX_CHECK(ga.update(a, history, read, 0, cameraAt(0, 0, 1), particlesOf(simulation)) == LIBERA_OK);
        LIBERAFX_CHECK(gb.update(b, history, read, 0, cameraAt(0, 0, 1), particlesOf(simulation)) == LIBERA_OK);
        const auto pa = centres(ga), pb = centres(gb);
        LIBERAFX_CHECK(pa.size() == 2 && pb.size() == 2);
        LIBERAFX_CHECK(contains(pa, 10, 0, 0) && contains(pa, 11, 0, 0));
        LIBERAFX_CHECK(contains(pb, 0, 5, 0) && contains(pb, 0, 6, 0));
        // Unreadable rows fail rather than draw in simulation space.
        auto missing = a;
        missing.sourceDrawRows = rowsOf(90);
        auto gm = Geometry(missing);
        LIBERAFX_CHECK(gm.update(missing, history, read, 0, cameraAt(0, 0, 1), particlesOf(simulation)) == LIBERA_NODE_NOT_FOUND);
        // Unconnected: identity (simulation space is effect world).
        auto plain = ribbon(LIBERA_RIBBON_TOPOLOGY_CHAIN, 3);
        auto gp = Geometry(plain);
        LIBERAFX_CHECK(gp.update(plain, history, Read{}, 0, cameraAt(0, 0, 1), particlesOf(simulation)) == LIBERA_OK);
        LIBERAFX_CHECK(contains(centres(gp), 0, 0, 0) && contains(centres(gp), 1, 0, 0));
        // A singular Draw Matrix (scale 0, or one axis flattened): the points meet, and the ribbon goes on.
        for (const auto flat : {0.0, 1.0})
        {
            matrices.set(50, {0, 0, 0, 4, 0, flat, 0, 5, 0, 0, flat, 6, 0, 0, 0, 1});
            auto gone = ribbon(LIBERA_RIBBON_TOPOLOGY_CHAIN, 6);
            gone.drawRows = rowsOf(50);
            gone.hasDrawRows = true;
            auto gg = Geometry(gone);
            LIBERAFX_CHECK(gg.update(gone, history, read, 0, cameraAt(0, 0, 1), particlesOf(simulation)) == LIBERA_OK);
            for (const auto& point : centres(gg)) LIBERAFX_CHECK(near(point, 4, 5, 6));
        }
        // Source rows need a particle topology.
        auto list = Definition{};
        list.sourceDrawRows = rowsOf(10);
        list.hasSourceDrawRows = true;
        LIBERAFX_CHECK(!validate(list));
    }
    {
        // A Trail records effect-world positions: moving the Draw Matrix later does not move the history.
        auto trail = ribbon(LIBERA_RIBBON_TOPOLOGY_TRAIL, 4);
        trail.sourceDrawRows = rowsOf(40);
        trail.hasSourceDrawRows = true;
        LIBERAFX_CHECK(validate(trail));
        auto history = HistoryScope{};
        auto geometry = Geometry(trail);
        const auto still = std::vector<std::array<float, 3>>{{0, 0, 0}};
        matrices.set(40, translate(10, 0, 0));
        LIBERAFX_CHECK(geometry.update(trail, history, read, 0, cameraAt(0, 0, 1), particlesOf(still)) == LIBERA_OK);
        matrices.set(40, translate(20, 0, 0));
        LIBERAFX_CHECK(geometry.update(trail, history, read, 1, cameraAt(0, 0, 1), particlesOf(still)) == LIBERA_OK);
        const auto points = centres(geometry);
        LIBERAFX_CHECK(points.size() >= 2);
        LIBERAFX_CHECK(contains(points, 10, 0, 0) && contains(points, 20, 0, 0));
    }
    std::puts("ribbon topology Draw Matrix tests passed");
    return 0;
}
