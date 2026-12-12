#include "liberafx/LbRibbonDraw.h"
#include "TestCheck.h"
#include <cmath>
#include <cstdint>
#include <limits>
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

auto strips(LiberaRibbonTopologyDesc desc, const std::vector<LiberaCpuParticleSnapshot>& particles, Mesh* out = nullptr) -> std::size_t
{
    auto topology = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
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

} // namespace

int main()
{
    chain();
    trail();
    style();
    validation();
    radial();
    neighbours();
    return 0;
}
