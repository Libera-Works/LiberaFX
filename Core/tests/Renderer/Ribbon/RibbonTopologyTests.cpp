#include "liberafx/LiberaFX.h"
#include "../../TestCheck.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <unordered_set>
#include <vector>

namespace {

auto particle(std::uint64_t id, double x, double y = 0, double size = 1) -> LiberaCpuParticleSnapshot
{
    auto p = LiberaCpuParticleSnapshot{};
    p.id = id;
    p.position[0] = x;
    p.position[1] = y;
    p.color[0] = p.color[1] = p.color[2] = p.color[3] = 1;
    p.size[0] = p.size[1] = size;
    return p;
}

struct Mesh {
    std::vector<LiberaSpriteVertex> vertices;
    std::vector<uint32_t> indices;
};

auto generate(LiberaRibbonTopologyHandle topology, float widthScale = 1, uint32_t mode = 0) -> Mesh
{
    auto options = LiberaRibbonOptions{0, 0, 0, 0, 1, 0, 0, 0, 1};
    const float tint[4] = {1, 0.5f, 1, 1};
    auto counts = LiberaRibbonCounts{};
    const auto sized = libera_ribbon_topology_generate(topology, &options, mode, widthScale, tint, nullptr, 0, nullptr, 0, &counts);
    LIBERAFX_CHECK(sized == LIBERA_OK || sized == LIBERA_INSUFFICIENT_WORK);
    auto mesh = Mesh{std::vector<LiberaSpriteVertex>(counts.vertices), std::vector<uint32_t>(counts.indices)};
    if (counts.vertices == 0) return mesh;
    // Storage is untouched when it is too small.
    mesh.vertices[0].x = 123;
    LIBERAFX_CHECK(libera_ribbon_topology_generate(topology, &options, mode, widthScale, tint, mesh.vertices.data(),
        counts.vertices - 1, mesh.indices.data(), counts.indices, &counts) == LIBERA_INSUFFICIENT_WORK);
    LIBERAFX_CHECK(mesh.vertices[0].x == 123);
    LIBERAFX_CHECK(libera_ribbon_topology_generate(topology, &options, mode, widthScale, tint, mesh.vertices.data(),
        counts.vertices, mesh.indices.data(), counts.indices, &counts) == LIBERA_OK);
    for (const auto index : mesh.indices) LIBERAFX_CHECK(index < mesh.vertices.size());
    return mesh;
}

void chain()
{
    auto desc = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 16, 1, 1, 0, 1};
    auto topology = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK && topology);
    // Out of order input is joined in spawn (id) order.
    const LiberaCpuParticleSnapshot particles[] = {particle(3, 2), particle(1, 0), particle(2, 1)};
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, particles, 3) == LIBERA_OK);
    auto mesh = generate(topology, 2);
    LIBERAFX_CHECK(mesh.vertices.size() == 6 && mesh.indices.size() == 12);
    LIBERAFX_CHECK(mesh.vertices[0].x == 0 && mesh.vertices[4].x == 2);
    LIBERAFX_CHECK(std::abs(mesh.vertices[0].y) == 1 && mesh.vertices[0].g == 0.5f); // width 1 x 2 = 2 (half 1), tint applied
    // maxSegment splits the chain: two strips with their own vertices.
    libera_ribbon_topology_destroy(topology);
    desc.maxSegment = 1.5f;
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    const LiberaCpuParticleSnapshot gap[] = {particle(1, 0), particle(2, 1), particle(3, 5), particle(4, 6)};
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, gap, 4) == LIBERA_OK);
    mesh = generate(topology);
    LIBERAFX_CHECK(mesh.vertices.size() == 8 && mesh.indices.size() == 12);
    LIBERAFX_CHECK(mesh.indices[6] == 4); // the second strip's indices refer to its own vertices
    // One particle draws nothing.
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, gap, 1) == LIBERA_OK && generate(topology).vertices.empty());
    // Errors leave the state alone.
    const LiberaCpuParticleSnapshot duplicate[] = {particle(1, 0), particle(1, 1)};
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, duplicate, 2) == LIBERA_INVALID_ARGUMENT);
    auto bad = particle(2, std::numeric_limits<double>::quiet_NaN());
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, &bad, 1) == LIBERA_INVALID_ARGUMENT);
    std::vector<LiberaCpuParticleSnapshot> many;
    for (auto id = 1u; id <= 17; ++id) many.push_back(particle(id, id));
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, many.data(), 17) == LIBERA_INSUFFICIENT_WORK);
    libera_ribbon_topology_destroy(topology);
}

void trail()
{
    auto desc = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_TRAIL, 3, 1.0, 0, 8, 1, 1, 0, 1};
    auto topology = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    auto a = particle(1, 0), b = particle(2, 0, 5);
    LiberaCpuParticleSnapshot both[] = {a, b};
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, both, 2) == LIBERA_OK);
    LIBERAFX_CHECK(generate(topology).vertices.empty()); // one point per particle so far
    both[0].position[0] = 1;
    both[1].position[0] = 1;
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0.1, both, 2) == LIBERA_OK);
    auto mesh = generate(topology);
    LIBERAFX_CHECK(mesh.vertices.size() == 8); // two trails of two points
    both[0].position[0] = 2;
    both[1].position[0] = 2;
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0.2, both, 2) == LIBERA_OK);
    both[0].position[0] = 3;
    both[1].position[0] = 3;
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0.3, both, 2) == LIBERA_OK);
    mesh = generate(topology, 1, 1);
    LIBERAFX_CHECK(mesh.vertices.size() == 2 * 3 * 2 * 2); // capacity 3 points, cross mode, two trails
    // Particle 2 dies: its trail stays until its points are older than maxAge.
    both[0].position[0] = 4;
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0.4, both, 1) == LIBERA_OK);
    LIBERAFX_CHECK(generate(topology).vertices.size() == 12);
    both[0].position[0] = 5;
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 1.25, both, 1) == LIBERA_OK);
    mesh = generate(topology);
    // Particle 1 keeps 0.3, 0.4 and 1.25; particle 2 has one point left (0.3) and draws nothing.
    LIBERAFX_CHECK(mesh.vertices.size() == 6);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 1.35, both, 1) == LIBERA_OK);
    both[0].position[0] = 6;
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 1.4, both, 1) == LIBERA_OK);
    LIBERAFX_CHECK(generate(topology).vertices.size() == 4); // particle 1: 1.25 and 1.35 share a position; particle 2 is gone
    // Going back in time resets every trail.
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, both, 1) == LIBERA_OK && generate(topology).vertices.empty());
    libera_ribbon_topology_reset(topology);
    LIBERAFX_CHECK(generate(topology).vertices.empty());
    libera_ribbon_topology_destroy(topology);
}

void style()
{
    // Taper: the tail (oldest particle) is thin and transparent, the head keeps full width.
    auto desc = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 16, 0, 0, 0, 1};
    auto topology = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    const LiberaCpuParticleSnapshot line[] = {particle(1, 0), particle(2, 1), particle(3, 2)};
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, line, 3) == LIBERA_OK);
    auto mesh = generate(topology);
    LIBERAFX_CHECK(mesh.vertices[0].a == 0 && std::abs(mesh.vertices[0].y) < 1e-6f); // tail: zero width, zero alpha
    LIBERAFX_CHECK(std::abs(mesh.vertices[2].a - 0.5f) < 1e-6f && std::abs(std::abs(mesh.vertices[2].y) - 0.25f) < 1e-6f);
    LIBERAFX_CHECK(mesh.vertices[4].a == 1 && std::abs(std::abs(mesh.vertices[4].y) - 0.5f) < 1e-6f); // head
    libera_ribbon_topology_destroy(topology);
    // Subdivisions: 3 points with 4 subdivisions -> 9 points.
    desc = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 16, 1, 1, 0, 4};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    const LiberaCpuParticleSnapshot bend[] = {particle(1, 0), particle(2, 1, 1), particle(3, 2)};
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, bend, 3) == LIBERA_OK);
    mesh = generate(topology);
    LIBERAFX_CHECK(mesh.vertices.size() == 18 && mesh.vertices[8].x == 1); // passes through the middle particle
    libera_ribbon_topology_destroy(topology);
    // minDistance: small moves drag the head instead of adding points.
    desc = {LIBERA_RIBBON_TOPOLOGY_TRAIL, 8, 10, 0, 4, 1, 1, 1, 1};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    auto p = particle(1, 0);
    for (auto step = 0; step < 6; ++step)
    {
        p.position[0] = step * 0.4;
        LIBERAFX_CHECK(libera_ribbon_topology_update(topology, step * 0.1, &p, 1) == LIBERA_OK);
    }
    // x: 0 kept; 0.4 head -> 0.8 head (< 1 from 0) -> 1.2 appended; 1.6 head (< 1 from 1.2) -> 2.0 head.
    mesh = generate(topology);
    LIBERAFX_CHECK(mesh.vertices.size() == 6 && mesh.vertices[4].x == 2.0f);
    libera_ribbon_topology_destroy(topology);
}

void validation()
{
    auto topology = LiberaRibbonTopologyHandle{};
    auto desc = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_TRAIL, 1, 1.0, 0, 8, 1, 1, 0, 1};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT && !topology);
    desc = {LIBERA_RIBBON_TOPOLOGY_TRAIL, 4, 0, 0, 8, 1, 1, 0, 1};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT);
    desc = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, -1, 8, 1, 1, 0, 1};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT);
    desc = {3, 0, 0, 0, 8, 1, 1, 0, 1};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT);
    desc = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 8, 1, 1, 0, 1, 1, 0, 0}; // a center only for radial
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT);
    desc = {LIBERA_RIBBON_TOPOLOGY_RADIAL, 0, 0, 0.5f, 8, 1, 1, 0, 1};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT);
    desc = {LIBERA_RIBBON_TOPOLOGY_RADIAL, 0, 0, 0, 8, 1, 1, 0, 1, std::numeric_limits<float>::infinity(), 0, 0};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT);
    desc = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 0, 1, 1, 0, 1};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT);
    desc = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 8, 1, 2, 0, 1};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT);
    desc = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 8, 1, 1, 0, 0};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT);
    desc = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 8, 1, 1, 0.5f, 1};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_ribbon_topology_update(nullptr, 0, nullptr, 0) == LIBERA_INVALID_HANDLE);
    libera_ribbon_topology_destroy(nullptr);
}

// W4: one strip per particle from the center to the particle, in id order.
void radial()
{
    auto desc = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_RADIAL, 0, 0, 0, 8, 0, 1, 0, 1, 0, 5, 0};
    auto topology = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    const LiberaCpuParticleSnapshot particles[] = {particle(7, 4, 1), particle(2, -4, 1)};
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, particles, 2) == LIBERA_OK);
    const auto mesh = generate(topology);
    LIBERAFX_CHECK(mesh.vertices.size() == 8 && mesh.indices.size() == 12);
    // First strip: id 2. Tail (center, width 0) first, then the particle.
    LIBERAFX_CHECK(mesh.vertices[0].x == 0 && mesh.vertices[0].y == 5 && mesh.vertices[1].y == 5);
    LIBERAFX_CHECK(std::abs((mesh.vertices[2].x + mesh.vertices[3].x) / 2 + 4) < 1e-5f && std::abs((mesh.vertices[6].x + mesh.vertices[7].x) / 2 - 4) < 1e-5f);
    LIBERAFX_CHECK(mesh.indices[6] == 4);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, particles, 0) == LIBERA_OK && generate(topology).vertices.empty());
    libera_ribbon_topology_destroy(topology);
}

auto neighbourDesc(uint32_t rule, float radius) -> LiberaRibbonTopologyDesc
{
    auto desc = LiberaRibbonTopologyDesc{rule, 0, 0, 0, 16, 1, 1, 0, 1};
    desc.radius = radius;
    desc.maxNeighbors = 4;
    if (rule == LIBERA_RIBBON_TOPOLOGY_PROPAGATION) { desc.passes = 1; desc.blendWeight = 1; desc.includeSelf = 1; }
    return desc;
}

auto strips(LiberaRibbonTopologyDesc desc, const std::vector<LiberaCpuParticleSnapshot>& particles, Mesh* out = nullptr,
    const std::vector<float>& groups = {}) -> std::size_t
{
    auto topology = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    if (desc.joinGroup != 0)
        LIBERAFX_CHECK(libera_ribbon_topology_set_groups(topology, groups.data(), static_cast<uint32_t>(groups.size())) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, particles.data(), static_cast<uint32_t>(particles.size())) == LIBERA_OK);
    auto mesh = generate(topology);
    libera_ribbon_topology_destroy(topology);
    if (out) *out = mesh;
    return mesh.indices.size() / 6; // a two-point strip is one quad
}

// Restored DAG rules (topology-ops-restore T1): neighbours within radius.
void neighbours()
{
    const auto line = std::vector<LiberaCpuParticleSnapshot>{particle(3, 2), particle(1, 0), particle(2, 1), particle(4, 10)};
    // Spatial: 0-1 and 1-2 are within 1.5; 10 is alone.
    LIBERAFX_CHECK(strips(neighbourDesc(LIBERA_RIBBON_TOPOLOGY_SPATIAL, 1.5f), line) == 2);
    LIBERAFX_CHECK(strips(neighbourDesc(LIBERA_RIBBON_TOPOLOGY_SPATIAL, 20), line) == 6);
    auto one = neighbourDesc(LIBERA_RIBBON_TOPOLOGY_SPATIAL, 20);
    one.maxNeighbors = 1; // nearest only: 1-2, 2-1(same), 3-2, 4-3 -> pairs 1-2, 2-3, 3-4
    LIBERAFX_CHECK(strips(one, line) == 3);
    auto filtered = neighbourDesc(LIBERA_RIBBON_TOPOLOGY_SPATIAL, 20);
    filtered.filterLength = 1.5f; // drops every pair longer than 1.5
    LIBERAFX_CHECK(strips(filtered, line) == 2);

    // Shortest path from the oldest particle (id 1 at x 0).
    LIBERAFX_CHECK(strips(neighbourDesc(LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH, 1.5f), line) == 2);
    auto limited = neighbourDesc(LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH, 1.5f);
    limited.maxDistance = 1.5f;
    limited.falloff = 1;
    auto mesh = Mesh{};
    LIBERAFX_CHECK(strips(limited, line, &mesh) == 1);
    // Linear falloff over 1.5: the seed keeps alpha 1, the particle at distance 1 keeps 1/3.
    LIBERAFX_CHECK(std::abs(mesh.vertices[0].a - 1) < 1e-5f && std::abs(mesh.vertices[2].a - 1.0f / 3) < 1e-4f);

    // Neighbor Propagation: average with self, blend 1 -> both ends meet in the middle.
    auto red = particle(1, 0), blue = particle(2, 1);
    red.color[1] = red.color[2] = 0;
    blue.color[0] = blue.color[1] = 0;
    LIBERAFX_CHECK(strips(neighbourDesc(LIBERA_RIBBON_TOPOLOGY_PROPAGATION, 1.5f), {red, blue}, &mesh) == 1);
    LIBERAFX_CHECK(std::abs(mesh.vertices[0].r - 0.5f) < 1e-5f && std::abs(mesh.vertices[0].b - 0.5f) < 1e-5f);

    // Sequential: one strip in spawn order, red at the oldest.
    auto sequential = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL, 0, 0, 0, 16, 1, 1, 0, 1};
    LIBERAFX_CHECK(strips(sequential, line, &mesh) == 3);
    LIBERAFX_CHECK(mesh.vertices[0].r == 1 && mesh.vertices[0].b == 0);

    // Settings belong to their rules.
    auto topology = LiberaRibbonTopologyHandle{};
    auto bad = neighbourDesc(LIBERA_RIBBON_TOPOLOGY_SPATIAL, 0);
    LIBERAFX_CHECK(libera_ribbon_topology_create(&bad, &topology) == LIBERA_INVALID_ARGUMENT);
    bad = neighbourDesc(LIBERA_RIBBON_TOPOLOGY_SPATIAL, 1);
    bad.maxNeighbors = 65;
    LIBERAFX_CHECK(libera_ribbon_topology_create(&bad, &topology) == LIBERA_INVALID_ARGUMENT);
    auto chainWithRadius = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 16, 1, 1, 0, 1};
    chainWithRadius.radius = 1;
    LIBERAFX_CHECK(libera_ribbon_topology_create(&chainWithRadius, &topology) == LIBERA_INVALID_ARGUMENT);
    bad = neighbourDesc(LIBERA_RIBBON_TOPOLOGY_SPATIAL, 1);
    bad.passes = 1;
    LIBERAFX_CHECK(libera_ribbon_topology_create(&bad, &topology) == LIBERA_INVALID_ARGUMENT);
}

// #524: no links between what is too near, or between particles that the Join Group keeps apart.
void nearAndGroups()
{
    const auto line = std::vector<LiberaCpuParticleSnapshot>{particle(3, 2), particle(1, 0), particle(2, 1), particle(4, 10)}; // x 0, 1, 2, 10
    constexpr auto spatial = LIBERA_RIBBON_TOPOLOGY_SPATIAL, path = LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH, spread = LIBERA_RIBBON_TOPOLOGY_PROPAGATION;
    const auto apart = [](uint32_t rule, float radius, float minimum, uint32_t neighbours = 4) {
        auto desc = neighbourDesc(rule, radius);
        desc.minDistance = minimum;
        desc.maxNeighbors = neighbours;
        return desc;
    };
    for (const auto rule : {spatial, spread})
    {
        LIBERAFX_CHECK(strips(apart(rule, 20, 1.5f), line) == 4); // all but 0-1 and 1-2
        LIBERAFX_CHECK(strips(apart(rule, 20, 1), line) == 6);    // as near as the distance is not too near
        LIBERAFX_CHECK(strips(apart(rule, 1.5f, 1.2f), line) == 0);
        LIBERAFX_CHECK(strips(apart(rule, 20, 1.5f, 1), line) == 3); // the near ones take no place: 0-2, 1-10, 2-10
    }
    LIBERAFX_CHECK(strips(apart(path, 20, 1.5f), line) == 3 && strips(apart(path, 2.5f, 1.5f), line) == 1);

    const auto joined = [](uint32_t rule, uint32_t join, uint32_t neighbours = 4) {
        auto desc = neighbourDesc(rule, 20);
        desc.joinGroup = join;
        desc.maxNeighbors = neighbours;
        return desc;
    };
    constexpr auto other = LIBERA_RIBBON_JOIN_OTHER_GROUP, same = LIBERA_RIBBON_JOIN_SAME_GROUP;
    const auto groups = std::vector<float>{7, 0, -0.0f, 7}; // in the order of the particles: x 0 and 1, x 2 and 10
    for (const auto rule : {spatial, spread})
    {
        LIBERAFX_CHECK(strips(joined(rule, other), line, nullptr, groups) == 4);
        LIBERAFX_CHECK(strips(joined(rule, same), line, nullptr, groups) == 2);
        LIBERAFX_CHECK(strips(joined(rule, other, 1), line, nullptr, groups) == 3); // the nearest of another group: 0-2, 1-2, 1-10
        LIBERAFX_CHECK(strips(joined(rule, other), line, nullptr, {3, 3, 3, 3}) == 0);
        LIBERAFX_CHECK(strips(joined(rule, same), line, nullptr, {3, 3, 3, 3}) == 6);
    }
    LIBERAFX_CHECK(strips(joined(path, other), line, nullptr, groups) == 3 && strips(joined(path, same), line, nullptr, groups) == 1);
    auto both = joined(spatial, other);
    both.minDistance = 1.5f;
    LIBERAFX_CHECK(strips(both, line, nullptr, groups) == 3); // 0-2, 0-10, 1-10

    // The settings belong to these rules, and the groups to a topology that compares them.
    auto topology = LiberaRibbonTopologyHandle{};
    const auto refused = [&](LiberaRibbonTopologyDesc desc) { return libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT; };
    LIBERAFX_CHECK(refused(joined(spatial, 3)) && refused(apart(spatial, 20, -1)) && refused(apart(spatial, 20, std::numeric_limits<float>::infinity())));
    auto chain = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 16, 1, 1, 0, 1};
    chain.joinGroup = other;
    LIBERAFX_CHECK(refused(chain));
    auto desc = joined(spatial, other);
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, line.data(), 4) == LIBERA_INVALID_ARGUMENT); // without groups
    LIBERAFX_CHECK(libera_ribbon_topology_set_groups(topology, groups.data(), 3) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, line.data(), 4) == LIBERA_INVALID_ARGUMENT); // too few
    libera_ribbon_topology_destroy(topology);
    desc.joinGroup = 0;
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_set_groups(topology, groups.data(), 4) == LIBERA_INVALID_ARGUMENT);
    libera_ribbon_topology_destroy(topology);
}

} // namespace

// #341 (docs/design/ribbon-materials.md): four floats per particle: three that mix and, in lane 3, the Random that does not.
auto valuesOf(LiberaRibbonTopologyHandle topology) -> std::vector<float>
{
    auto floats = 0u;
    const auto sized = libera_ribbon_topology_point_values(topology, nullptr, 0, &floats);
    LIBERAFX_CHECK(sized == (floats ? LIBERA_INSUFFICIENT_WORK : LIBERA_OK));
    auto values = std::vector<float>(floats);
    if (floats) LIBERAFX_CHECK(libera_ribbon_topology_point_values(topology, values.data(), floats, &floats) == LIBERA_OK);
    return values;
}

void particleValues()
{
    const auto near = [](float a, double b) { return std::abs(a - b) < 1e-5; };
    // Chain with Subdivisions: the values follow the id order and mix between the particles; Random stays the older one's.
    auto desc = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 16, 1, 1, 0, 4};
    auto topology = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    const LiberaCpuParticleSnapshot two[] = {particle(2, 1), particle(1, 0)};
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, two, 2) == LIBERA_OK && valuesOf(topology).empty());
    const float rows[] = {8, 80, 800, 0.9f, 4, 40, 400, 0.1f};
    LIBERAFX_CHECK(libera_ribbon_topology_set_values(topology, rows, 2, 3) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_ribbon_topology_set_values(topology, rows, 1, 4) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, two, 2) == LIBERA_INVALID_ARGUMENT); // a row per particle
    LIBERAFX_CHECK(libera_ribbon_topology_set_values(topology, rows, 2, 4) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, two, 2) == LIBERA_OK);
    auto values = valuesOf(topology);
    LIBERAFX_CHECK(values.size() == 5 * 4);
    for (auto index = 0u; index < 5; ++index)
        LIBERAFX_CHECK(near(values[index * 4], 4 + index) && near(values[index * 4 + 2], 400 + 100.0 * index) &&
            near(values[index * 4 + 3], index < 4 ? 0.1 : 0.9));
    libera_ribbon_topology_destroy(topology);

    // Radial: the centre has the particle's values.
    desc = {LIBERA_RIBBON_TOPOLOGY_RADIAL, 0, 0, 0, 16, 1, 1, 0, 1};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_set_values(topology, rows, 2, 4) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, two, 2) == LIBERA_OK);
    values = valuesOf(topology);
    LIBERAFX_CHECK(values.size() == 16 && values[0] == 4 && values[4] == 4 && values[8] == 8 && values[12] == 8);
    libera_ribbon_topology_destroy(topology);

    // Trail: each point keeps the values of its moment, also after the particle has died; Max Length mixes the cut point.
    desc = {LIBERA_RIBBON_TOPOLOGY_TRAIL, 8, 10.0, 0, 8, 1, 1, 0, 1};
    desc.maxLength = 1.5f;
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    for (auto step = 0; step < 3; ++step)
    {
        const auto p = particle(1, step);
        const float row[] = {static_cast<float>(step), 0, 5, 0.25f};
        LIBERAFX_CHECK(libera_ribbon_topology_set_values(topology, row, 1, 4) == LIBERA_OK);
        LIBERAFX_CHECK(libera_ribbon_topology_update(topology, step, &p, 1) == LIBERA_OK);
    }
    const auto trail = [&]() {
        values = valuesOf(topology);
        return values.size() == 12 && near(values[0], 0.5) && near(values[4], 1) && near(values[8], 2) && values[2] == 5 &&
            values[3] == 0.25f && values[11] == 0.25f;
    };
    LIBERAFX_CHECK(trail());
    LIBERAFX_CHECK(libera_ribbon_topology_set_values(topology, nullptr, 0, 4) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 3, nullptr, 0) == LIBERA_OK && trail());
    // Min Distance: the head has the values of now.
    libera_ribbon_topology_destroy(topology);
    desc.maxLength = 0;
    desc.minDistance = 10;
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    for (auto step = 0; step < 3; ++step)
    {
        const auto p = particle(1, step);
        const float row[] = {static_cast<float>(step), 0, 0, 0};
        LIBERAFX_CHECK(libera_ribbon_topology_set_values(topology, row, 1, 4) == LIBERA_OK);
        LIBERAFX_CHECK(libera_ribbon_topology_update(topology, step, &p, 1) == LIBERA_OK);
    }
    values = valuesOf(topology);
    LIBERAFX_CHECK(values.size() == 8 && values[0] == 0 && values[4] == 2);
    libera_ribbon_topology_destroy(topology);

    // Rings: points at one place make one, and a closed strip ends with its first point.
    const auto at = [](float x, float y) { return LiberaRibbonPoint{x, y, 0, 1, 1, 1, 1, 1}; };
    const LiberaRibbonPoint points[] = {at(0, 0), at(0, 0), at(1, 0), at(1, 1), at(0, 0)};
    std::uint32_t rings[8]{};
    auto count = 0u;
    LIBERAFX_CHECK(libera_ribbon_strip_rings(points, 5, 0, rings, 2, &count) == LIBERA_INSUFFICIENT_WORK && count == 4);
    LIBERAFX_CHECK(libera_ribbon_strip_rings(points, 5, 0, rings, 8, &count) == LIBERA_OK && count == 4);
    LIBERAFX_CHECK(rings[0] == 0 && rings[1] == 2 && rings[2] == 3 && rings[3] == 4);
    LIBERAFX_CHECK(libera_ribbon_strip_rings(points, 5, LIBERA_RIBBON_STRIP_CLOSED, rings, 8, &count) == LIBERA_OK);
    LIBERAFX_CHECK(count == 4 && rings[0] == 0 && rings[1] == 2 && rings[2] == 3 && rings[3] == 0);
}

// #388: one topology's updates refuse the same lists as a set of ids made anew for each: any order, any distance between
// two equal ids, ids of earlier updates, lists that grow and shrink.
void uniqueIds()
{
    auto desc = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 512, 1, 1, 0, 1};
    auto topology = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    auto state = std::uint64_t{88};
    const auto next = [&state] { return state = state * 6364136223846793005ull + 1442695040888963407ull; };
    auto accepted = 0, refused = 0;
    for (auto update = 0; update < 2000; ++update)
    {
        const auto count = static_cast<std::uint32_t>((next() >> 33) % (update % 50 == 0 ? 512 : 40));
        const auto kind = update % 4; // rising; dense in any order; any 64 bits; the same low half
        auto list = std::vector<LiberaCpuParticleSnapshot>{};
        for (auto index = 0u; index < count; ++index)
        {
            auto entry = particle(1, index);
            const auto random = next();
            entry.id = kind == 0 ? index + static_cast<std::uint64_t>(update) : kind == 1 ? (random >> 40) % (std::uint64_t{count} * count + 1)
                : kind == 2 ? random : (random >> 40) << 32;
            list.push_back(entry);
        }
        if (count > 1 && update % 7 == 0) list[(next() >> 33) % count].id = list[(next() >> 33) % count].id;
        const auto expected = [&] {
            auto ids = std::unordered_set<std::uint64_t>{};
            for (const auto& entry : list)
                if (!ids.insert(entry.id).second) return LIBERA_INVALID_ARGUMENT;
            return LIBERA_OK;
        }();
        LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, list.data(), count) == expected);
        ++(expected == LIBERA_OK ? accepted : refused);
    }
    LIBERAFX_CHECK(accepted > 200 && refused > 200);
    libera_ribbon_topology_destroy(topology);
}

// #487: the mesh of all strips is that of libera_ribbon_generate_strip for each of them, bit for bit: strips of two points, smooth ones
// with bends, rings, both modes, every facing. A corner that overflows in the second strip changes nothing in the caller's storage.
void stripsAreThoseOfOneStrip()
{
    auto links = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_SPATIAL, 0, 0, 0, 512, 1, 1, 0, 1};
    links.radius = 1.4f;
    links.maxNeighbors = 5;
    auto smooth = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 1.2f, 512, 0.25f, 1, 0, 6};
    smooth.curve = 1;
    auto state = std::uint64_t{487};
    const auto next = [&state] {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>(state >> 40) / 16777216.0;
    };
    auto compared = std::size_t{};
    for (const auto& desc : {links, smooth})
    {
        auto topology = LiberaRibbonTopologyHandle{};
        LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
        auto list = std::vector<LiberaCpuParticleSnapshot>{};
        for (auto index = 0u; index < 120; ++index)
        {
            auto entry = particle(index + 1, next() * 6, next() * 6, 0.05 + next());
            entry.position[2] = next();
            list.push_back(entry);
        }
        LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, list.data(), static_cast<std::uint32_t>(list.size())) == LIBERA_OK);
        const LiberaRibbonPoint* points = nullptr;
        const std::uint32_t* starts = nullptr;
        auto pointCount = 0u, stripCount = 0u;
        LIBERAFX_CHECK(libera_ribbon_topology_strips(topology, &points, &pointCount, &starts, &stripCount) == LIBERA_OK && stripCount > 1);
        const std::uint32_t* own = nullptr;
        auto ownCount = 0u;
        LIBERAFX_CHECK(libera_ribbon_topology_strip_flags(topology, &own, &ownCount) == LIBERA_OK && ownCount == stripCount);
        const float tint[4] = {1, 1, 1, 1};
        for (auto facing = 0u; facing < 3; ++facing)
        for (auto mode = 0u; mode < 2; ++mode)
        for (const auto flags : {0u, static_cast<std::uint32_t>(LIBERA_RIBBON_STRIP_CLOSED)})
        {
            auto options = LiberaRibbonOptions{facing, 0, 0, 0, 1, 0, 2, 3, 9};
            auto counts = LiberaRibbonCounts{};
            LIBERAFX_CHECK(libera_ribbon_topology_generate_strips(topology, nullptr, 0, nullptr, nullptr, &options, mode, flags, 1, tint, nullptr, 0,
                nullptr, 0, nullptr, &counts) == LIBERA_INSUFFICIENT_WORK);
            auto mesh = Mesh{std::vector<LiberaSpriteVertex>(counts.vertices), std::vector<uint32_t>(counts.indices)};
            LIBERAFX_CHECK(libera_ribbon_topology_generate_strips(topology, nullptr, 0, nullptr, nullptr, &options, mode, flags, 1, tint,
                mesh.vertices.data(), counts.vertices, mesh.indices.data(), counts.indices, nullptr, &counts) == LIBERA_OK);
            auto vertex = 0u, index = 0u;
            for (auto strip = 0u; strip < stripCount; ++strip)
            {
                const auto end = strip + 1 < stripCount ? starts[strip + 1] : pointCount;
                auto part = LiberaRibbonCounts{};
                auto one = Mesh{std::vector<LiberaSpriteVertex>((end - starts[strip] + 1) * 4), std::vector<uint32_t>((end - starts[strip] + 1) * 12)};
                LIBERAFX_CHECK(libera_ribbon_generate_strip(points + starts[strip], end - starts[strip], nullptr, nullptr, &options, mode,
                    (own[strip] & LIBERA_RIBBON_STRIP_TORN) != 0 ? 0u : own[strip] | flags, // a cut strip takes no Loop (#451)
                    one.vertices.data(), static_cast<std::uint32_t>(one.vertices.size()), one.indices.data(),
                    static_cast<std::uint32_t>(one.indices.size()), nullptr, &part) == LIBERA_OK);
                LIBERAFX_CHECK(vertex + part.vertices <= counts.vertices && index + part.indices <= counts.indices);
                LIBERAFX_CHECK(std::memcmp(mesh.vertices.data() + vertex, one.vertices.data(), part.vertices * sizeof(LiberaSpriteVertex)) == 0);
                for (auto at = 0u; at < part.indices; ++at) LIBERAFX_CHECK(mesh.indices[index + at] == one.indices[at] + vertex);
                vertex += part.vertices;
                index += part.indices;
                ++compared;
            }
            LIBERAFX_CHECK(vertex == counts.vertices && index == counts.indices);
        }
        libera_ribbon_topology_destroy(topology);
    }
    LIBERAFX_CHECK(compared > 1000);

    auto desc = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 2.0f, 16, 1, 1, 0, 1};
    auto topology = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    const LiberaCpuParticleSnapshot far[] = {particle(1, 0), particle(2, 1), particle(3, 10, 0, 3e38), particle(4, 11, 0, 3e38)};
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, far, 4) == LIBERA_OK);
    const auto options = LiberaRibbonOptions{0, 0, 0, 0, 1, 0, 0, 0, 1};
    const float tint[4] = {1, 1, 1, 1};
    auto points = std::vector<LiberaRibbonPoint>{{0, 0, 0, 1, 1, 1, 1, 1}, {1, 0, 0, 1, 1, 1, 1, 1}, {0, 3e38f, 0, 3e38f, 1, 1, 1, 1},
        {1e38f, 3e38f, 0, 3e38f, 1, 1, 1, 1}};
    auto vertices = std::vector<LiberaSpriteVertex>(16);
    auto indices = std::vector<uint32_t>(48, 77u);
    vertices[0].x = 123;
    auto counts = LiberaRibbonCounts{};
    LIBERAFX_CHECK(libera_ribbon_topology_generate_strips(topology, points.data(), 4, nullptr, nullptr, &options, 0, 0, 1, tint, vertices.data(), 16,
        indices.data(), 48, nullptr, &counts) == LIBERA_ARITHMETIC_OVERFLOW);
    LIBERAFX_CHECK(vertices[0].x == 123 && indices[0] == 77u && counts.vertices == 0 && counts.indices == 0);
    libera_ribbon_topology_destroy(topology);
}

int main()
{
    chain();
    stripsAreThoseOfOneStrip();
    uniqueIds();
    trail();
    style();
    validation();
    radial();
    neighbours();
    nearAndGroups();
    particleValues();
    return 0;
}
