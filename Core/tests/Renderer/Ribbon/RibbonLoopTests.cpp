// #186 Ribbon loop: closed strips (LIBERA_RIBBON_STRIP_CLOSED) and the renderer's Loop.
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbRibbonUv.h"
#include "liberafx/engine/Renderer/LbRibbonAdapter.h"
#include "../../../Source/Renderer/Ribbon/LbRibbonTopologyInternal.h"
#include "../../Topology/TopologyComputeEmulator.h"
#include "../../TestCheck.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace ribbon_loop_tests {

auto near(double a, double b) -> bool
{
    return std::abs(a - b) < 1e-5;
}

auto sameVertex(const LiberaSpriteVertex& a, const LiberaSpriteVertex& b) -> bool
{
    return a.x == b.x && a.y == b.y && a.z == b.z && a.v == b.v && a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

struct Strip final {
    std::vector<LiberaSpriteVertex> vertices;
    std::vector<std::uint32_t> indices;
    LiberaRibbonCounts counts{};
    LiberaResult result = LIBERA_OK;
};

auto generate(const LiberaRibbonPoint* points, std::uint32_t count, const LiberaRibbonOptions& options,
    std::uint32_t mode, std::uint32_t flags) -> Strip
{
    auto strip = Strip{};
    strip.result = libera_ribbon_generate_strip(points, count, nullptr, nullptr, &options, mode, flags, nullptr, 0, nullptr, 0,
        nullptr, &strip.counts);
    if (strip.result != LIBERA_INSUFFICIENT_WORK) return strip;
    strip.vertices.resize(strip.counts.vertices);
    strip.indices.resize(strip.counts.indices);
    strip.result = libera_ribbon_generate_strip(points, count, nullptr, nullptr, &options, mode, flags, strip.vertices.data(),
        strip.counts.vertices, strip.indices.data(), strip.counts.indices, nullptr, &strip.counts);
    return strip;
}

// A square of side 2 in the XZ plane, drawn with a fixed up (Y), so every side lies flat.
constexpr std::array<LiberaRibbonPoint, 4> kLbSquare{{
    {0, 0, 0, 0.5f, 1, 0, 0, 1},
    {2, 0, 0, 0.5f, 0, 1, 0, 1},
    {2, 0, 2, 0.5f, 0, 0, 1, 1},
    {0, 0, 2, 0.5f, 1, 1, 0, 1}
}};

void loopOffIsUnchanged()
{
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (auto mode = 0u; mode < 2u; ++mode)
    {
        const auto open = generate(kLbSquare.data(), 4, options, mode, 0);
        auto counts = LiberaRibbonCounts{};
        auto vertices = std::vector<LiberaSpriteVertex>(open.counts.vertices);
        auto indices = std::vector<std::uint32_t>(open.counts.indices);
        LIBERAFX_CHECK(open.result == LIBERA_OK);
        LIBERAFX_CHECK(libera_ribbon_generate_ribbon(kLbSquare.data(), 4, &options, mode, vertices.data(),
            static_cast<std::uint32_t>(vertices.size()), indices.data(), static_cast<std::uint32_t>(indices.size()), &counts) == LIBERA_OK);
        LIBERAFX_CHECK(counts.vertices == open.counts.vertices && counts.indices == open.counts.indices);
        LIBERAFX_CHECK(std::memcmp(vertices.data(), open.vertices.data(), vertices.size() * sizeof(LiberaSpriteVertex)) == 0);
        LIBERAFX_CHECK(indices == open.indices);
        LIBERAFX_CHECK(open.counts.vertices == 4u * 2u * (mode + 1u) && open.counts.indices == 3u * 6u * (mode + 1u));
    }
    // Two points (or two distinct ones) never close.
    const auto two = generate(kLbSquare.data(), 2, options, 0, LIBERA_RIBBON_STRIP_CLOSED);
    const auto twoOpen = generate(kLbSquare.data(), 2, options, 0, 0);
    LIBERAFX_CHECK(two.result == LIBERA_OK && two.counts.vertices == 4 && two.counts.indices == 6);
    LIBERAFX_CHECK(std::memcmp(two.vertices.data(), twoOpen.vertices.data(), 4 * sizeof(LiberaSpriteVertex)) == 0);
    auto repeated = std::array<LiberaRibbonPoint, 3>{kLbSquare[0], kLbSquare[1], kLbSquare[0]};
    const auto collapsed = generate(repeated.data(), 3, options, 0, LIBERA_RIBBON_STRIP_CLOSED);
    LIBERAFX_CHECK(collapsed.result == LIBERA_OK && collapsed.counts.vertices == 6 && collapsed.counts.indices == 12);
    // Unknown flags are refused.
    auto counts = LiberaRibbonCounts{};
    LIBERAFX_CHECK(libera_ribbon_generate_strip(kLbSquare.data(), 4, nullptr, nullptr, &options, 0, 2, nullptr, 0, nullptr, 0,
        nullptr, &counts) == LIBERA_INVALID_ARGUMENT);
}

void closedSquare()
{
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (auto mode = 0u; mode < 2u; ++mode)
    {
        const auto planes = mode + 1u;
        const auto ring = generate(kLbSquare.data(), 4, options, mode, LIBERA_RIBBON_STRIP_CLOSED);
        LIBERAFX_CHECK(ring.result == LIBERA_OK);
        // One more segment than the open strip: 4 segments, 5 vertex rings per plane.
        LIBERAFX_CHECK(ring.counts.vertices == 5u * 2u * planes && ring.counts.indices == 4u * 6u * planes);
        for (auto plane = 0u; plane < planes; ++plane)
        {
            const auto* v = ring.vertices.data() + plane * 10u;
            // The seam ring repeats the first ring (place, side, colour), only U runs on.
            LIBERAFX_CHECK(sameVertex(v[8], v[0]) && sameVertex(v[9], v[1]));
            LIBERAFX_CHECK(v[0].u == 0 && v[8].u == 1 && near(v[2].u, 0.25) && near(v[6].u, 0.75));
            // The last quad joins the last point's ring to the seam ring.
            const auto* index = ring.indices.data() + plane * 24u + 18u;
            const auto base = plane * 10u;
            LIBERAFX_CHECK(index[0] == base + 6 && index[1] == base + 7 && index[2] == base + 8 && index[5] == base + 9);
        }
        // Corner directions wrap: the first point's side follows the diagonal (last -> second), so the seam does not
        // kink. Its ring is at x = z = +-0.25 / sqrt(2) around the origin, mirrored across the corner.
        const auto& left = ring.vertices[0];
        const auto& right = ring.vertices[1];
        LIBERAFX_CHECK(near(std::abs(left.x), std::abs(left.z)) && near(left.x, -right.x) && near(left.z, -right.z));
        LIBERAFX_CHECK(near(std::sqrt(left.x * left.x + left.z * left.z), 0.25));
    }
    // Tile repeats per loop length (8): the seam ring's U is 8 / repeat.
    options.uvMode = LIBERA_RIBBON_UV_TILE;
    options.repeatLength = 2;
    const auto tiled = generate(kLbSquare.data(), 4, options, 0, LIBERA_RIBBON_STRIP_CLOSED);
    LIBERAFX_CHECK(tiled.result == LIBERA_OK && near(tiled.vertices[8].u, 4.0) && near(tiled.vertices[2].u, 1.0));
    // A last point that repeats the first is the seam, not a segment of its own.
    auto closedByHand = std::array<LiberaRibbonPoint, 5>{kLbSquare[0], kLbSquare[1], kLbSquare[2], kLbSquare[3], kLbSquare[0]};
    options.uvMode = LIBERA_RIBBON_UV_STRETCH;
    const auto same = generate(closedByHand.data(), 5, options, 0, LIBERA_RIBBON_STRIP_CLOSED);
    const auto reference = generate(kLbSquare.data(), 4, options, 0, LIBERA_RIBBON_STRIP_CLOSED);
    LIBERAFX_CHECK(same.counts.vertices == reference.counts.vertices && same.indices == reference.indices);
    LIBERAFX_CHECK(std::memcmp(same.vertices.data(), reference.vertices.data(), 10 * sizeof(LiberaSpriteVertex)) == 0);
}

// #501: on a quarter of a circle in the XY plane, seen from Z, the strip is flat and every normal is Z. With the circle's own way out as the
// points' Normal it is a band around the circle: each vertex looks straight out, the seam of a ring like its start, and the second
// plane of a cross ribbon looks along Z. Asking for the normals changes nothing else.
void surfaceNormals()
{
    constexpr auto count = 8u;
    auto points = std::array<LiberaRibbonPoint, count>{};
    auto out = std::array<float, count * 3>{};
    for (auto index = 0u; index < count; ++index)
    {
        const auto angle = index * 6.283185307179586 / count;
        out[index * 3] = static_cast<float>(std::cos(angle));
        out[index * 3 + 1] = static_cast<float>(std::sin(angle));
        points[index] = {2 * out[index * 3], 2 * out[index * 3 + 1], 0, 0.5f, 1, 1, 1, 1};
    }
    auto options = LiberaRibbonOptions{0, 0, 0, 0, 1, 0, 0, 0, 1};
    for (const auto* given : {static_cast<const float*>(nullptr), static_cast<const float*>(out.data())})
        for (auto mode = 0u; mode < 2u; ++mode)
            for (const auto flags : {0u, static_cast<std::uint32_t>(LIBERA_RIBBON_STRIP_CLOSED)})
            {
                const auto rings = flags ? count + 1 : count;
                auto vertices = std::vector<LiberaSpriteVertex>(rings * 2 * (mode + 1)), plain = vertices;
                auto indices = std::vector<std::uint32_t>((rings - 1) * 6 * (mode + 1)), plainIndices = indices;
                auto normals = std::vector<float>(vertices.size() * 3);
                auto counts = LiberaRibbonCounts{};
                const auto run = [&](std::vector<LiberaSpriteVertex>& to, std::vector<std::uint32_t>& toIndices, float* surface) {
                    return libera_ribbon_generate_strip(points.data(), count, given, nullptr, &options, mode, flags, to.data(), static_cast<std::uint32_t>(to.size()),
                        toIndices.data(), static_cast<std::uint32_t>(toIndices.size()), surface, &counts);
                };
                LIBERAFX_CHECK(run(plain, plainIndices, nullptr) == LIBERA_OK && run(vertices, indices, normals.data()) == LIBERA_OK);
                LIBERAFX_CHECK(counts.vertices == vertices.size() && indices == plainIndices);
                LIBERAFX_CHECK(std::memcmp(vertices.data(), plain.data(), vertices.size() * sizeof(LiberaSpriteVertex)) == 0);
                auto wrong = 0;
                for (auto vertex = 0u; vertex < counts.vertices; ++vertex)
                {
                    const auto ring = vertex / 2 % rings % count;
                    const auto second = vertex / 2 >= rings;
                    // The ends of an open strip look across their only piece, which leans by half a step.
                    if (!flags && (ring == 0 || ring + 1 == count)) continue;
                    const auto radial = (given != nullptr) != second;
                    const auto along = radial ? normals[vertex * 3] * out[ring * 3] + normals[vertex * 3 + 1] * out[ring * 3 + 1] : normals[vertex * 3 + 2];
                    wrong += !near(std::abs(along), 1);
                }
                LIBERAFX_CHECK(wrong == 0);
            }
    // #494: a width direction is the side: the normal lies across it and the strip, on the side of the reference as on the GPU, and has length 1 also where it lies along the strip.
    const auto line = std::array<LiberaRibbonPoint, 2>{{{0, 0, 0, 0.5f, 1, 1, 1, 1}, {0, 1, 0, 0.5f, 1, 1, 1, 1}}};
    for (const auto x : {0.8f, -0.8f, 0.0f})
    {
        const auto direction = std::array<float, 3>{x, x != 0 ? 0.6f : 1.0f, 0};
        const auto directions = std::array{direction, direction};
        auto vertices = std::array<LiberaSpriteVertex, 4>{};
        auto indices = std::array<std::uint32_t, 6>{};
        auto normals = std::array<float, 12>{};
        auto counts = LiberaRibbonCounts{};
        LIBERAFX_CHECK(libera_ribbon_generate_strip(line.data(), 2, nullptr, directions[0].data(), &options, 0, 0, vertices.data(), 4,
            indices.data(), 6, normals.data(), &counts) == LIBERA_OK && counts.vertices == 4);
        for (auto vertex = 0u; vertex < 4; ++vertex)
            LIBERAFX_CHECK(near(normals[vertex * 3], 0) && near(normals[vertex * 3 + 1], 0) && near(normals[vertex * 3 + 2], 1));
    }
}

void tangentsWrap()
{
    auto tangents = std::array<float, 15>{};
    auto closedByHand = std::array<LiberaRibbonPoint, 5>{kLbSquare[0], kLbSquare[1], kLbSquare[2], kLbSquare[3], kLbSquare[0]};
    LIBERAFX_CHECK(libera_ribbon_tangents_strip(closedByHand.data(), 5, LIBERA_RIBBON_STRIP_CLOSED, tangents.data()) == LIBERA_OK);
    const auto diagonal = 1.0 / std::sqrt(2.0);
    // Point 0: from point 3 (0, 0, 2) to point 1 (2, 0, 0); the repeated seam point takes the same direction.
    LIBERAFX_CHECK(near(tangents[0], diagonal) && near(tangents[1], 0) && near(tangents[2], -diagonal));
    LIBERAFX_CHECK(tangents[12] == tangents[0] && tangents[13] == tangents[1] && tangents[14] == tangents[2]);
    // Point 3: from point 2 (2, 0, 2) to point 0.
    LIBERAFX_CHECK(near(tangents[9], -diagonal) && near(tangents[11], -diagonal));
    // Open: one-sided ends.
    LIBERAFX_CHECK(libera_ribbon_tangents_strip(kLbSquare.data(), 4, 0, tangents.data()) == LIBERA_OK);
    LIBERAFX_CHECK(near(tangents[0], 1) && near(tangents[2], 0) && near(tangents[9], -1) && near(tangents[11], 0));
}

// A Chain topology of four particles on a square: the strips carry no flags, and the renderer's Loop closes them.
void topologyLoop()
{
    auto desc = LiberaRibbonTopologyDesc{};
    desc.rule = LIBERA_RIBBON_TOPOLOGY_CHAIN;
    desc.maxParticles = 16;
    desc.tailWidth = 1;
    desc.tailAlpha = 1;
    desc.subdivisions = 1;
    auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    auto particles = std::array<LiberaCpuParticleSnapshot, 4>{};
    for (auto index = 0u; index < 4u; ++index)
    {
        particles[index].id = index + 1;
        particles[index].position[0] = kLbSquare[index].x;
        particles[index].position[2] = kLbSquare[index].z;
        particles[index].size[0] = 0.5;
        particles[index].color[0] = particles[index].color[1] = particles[index].color[2] = particles[index].color[3] = 1;
    }
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, particles.data(), 4) == LIBERA_OK);
    const std::uint32_t* flags = nullptr;
    auto stripCount = 0u;
    LIBERAFX_CHECK(libera_ribbon_topology_strip_flags(topology, &flags, &stripCount) == LIBERA_OK);
    LIBERAFX_CHECK(stripCount == 1 && flags[0] == 0);
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    const float tint[4] = {1, 1, 1, 1};
    auto counts = LiberaRibbonCounts{};
    LIBERAFX_CHECK(libera_ribbon_topology_generate_strips(topology, nullptr, 0, nullptr, nullptr, &options, 0, 0, 1, tint, nullptr, 0,
        nullptr, 0, nullptr, &counts) == LIBERA_INSUFFICIENT_WORK);
    LIBERAFX_CHECK(counts.vertices == 8 && counts.indices == 18);
    LIBERAFX_CHECK(libera_ribbon_topology_generate_strips(topology, nullptr, 0, nullptr, nullptr, &options, 0, LIBERA_RIBBON_STRIP_CLOSED,
        1, tint, nullptr, 0, nullptr, 0, nullptr, &counts) == LIBERA_INSUFFICIENT_WORK);
    LIBERAFX_CHECK(counts.vertices == 10 && counts.indices == 24);
    auto vertices = std::vector<LiberaSpriteVertex>(counts.vertices);
    auto indices = std::vector<std::uint32_t>(counts.indices);
    LIBERAFX_CHECK(libera_ribbon_topology_generate_strips(topology, nullptr, 0, nullptr, nullptr, &options, 0, LIBERA_RIBBON_STRIP_CLOSED,
        1, tint, vertices.data(), counts.vertices, indices.data(), counts.indices, nullptr, &counts) == LIBERA_OK);
    const auto direct = generate(kLbSquare.data(), 4, options, 0, LIBERA_RIBBON_STRIP_CLOSED);
    // The particles are white: compare the geometry and U.
    for (auto index = 0u; index < 10u; ++index)
        LIBERAFX_CHECK(vertices[index].x == direct.vertices[index].x && vertices[index].y == direct.vertices[index].y &&
            vertices[index].z == direct.vertices[index].z && vertices[index].u == direct.vertices[index].u &&
            vertices[index].v == direct.vertices[index].v);
    LIBERAFX_CHECK(libera_ribbon_topology_generate_strips(topology, nullptr, 0, nullptr, nullptr, &options, 0, 4, 1, tint, nullptr, 0,
        nullptr, 0, nullptr, &counts) == LIBERA_INVALID_ARGUMENT);
    libera_ribbon_topology_destroy(topology);
}

// The adapter's Loop on a Point List ribbon (Direct Ribbon Renderer): one more segment, seam on the first ring.
void adapterLoop()
{
    auto definition = liberafx::ribbon_adapter::Definition{};
    definition.points.assign(kLbSquare.begin(), kLbSquare.end());
    definition.options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (auto name : {"width", "tint"})
    {
        auto input = liberafx::ribbon_adapter::Input{};
        input.id = name;
        input.defaults = {1, 1, 1, 1};
        input.width = std::string(name) == "width" ? 1u : 4u;
        definition.inputs.push_back(input);
    }
    for (auto index = 0u; index < 4u; ++index)
    {
        auto input = liberafx::ribbon_adapter::Input{};
        input.id = "position" + std::to_string(index);
        input.defaults = {kLbSquare[index].x, kLbSquare[index].y, kLbSquare[index].z, 0};
        input.width = 3;
        definition.inputs.push_back(input);
    }
    for (const auto loop : {false, true})
    {
        definition.loop = loop;
        auto geometry = liberafx::ribbon_adapter::Geometry{definition};
        auto history = liberafx::ribbon_adapter::HistoryScope{};
        const auto read = liberafx::ribbon_adapter::Read{};
        LIBERAFX_CHECK(geometry.update(definition, history, read, 0, liberafx::ribbon_adapter::cameraAt(0, 5, 0)) == LIBERA_OK);
        const auto counts = geometry.counts();
        LIBERAFX_CHECK(counts.vertices == (loop ? 10u : 8u) && counts.indices == (loop ? 24u : 18u));
        if (loop)
        {
            const auto& v = geometry.vertices();
            LIBERAFX_CHECK(sameVertex(v[8], v[0]) && sameVertex(v[9], v[1]) && v[8].u == 1);
        }
    }
}

// The strip-flag API #183 uses: a rule adds a ring with addStyledStrip(..., LIBERA_RIBBON_STRIP_CLOSED).
void topologyRingStrip()
{
    auto desc = LiberaRibbonTopologyDesc{};
    desc.rule = LIBERA_RIBBON_TOPOLOGY_CHAIN;
    desc.maxParticles = 16;
    desc.tailWidth = 1;
    desc.tailAlpha = 1;
    desc.subdivisions = 1;
    auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    const auto ring = std::vector<LiberaRibbonStripPoint>(kLbSquare.begin(), kLbSquare.end());
    liberafx::ribbon_topology::addStyledStrip(*topology, ring, 0, LIBERA_RIBBON_STRIP_CLOSED);
    // Two points cannot close: the flag is dropped.
    liberafx::ribbon_topology::addStyledStrip(*topology, {kLbSquare[0], kLbSquare[1]}, 0, LIBERA_RIBBON_STRIP_CLOSED);
    const std::uint32_t* flags = nullptr;
    auto stripCount = 0u;
    LIBERAFX_CHECK(libera_ribbon_topology_strip_flags(topology, &flags, &stripCount) == LIBERA_OK);
    LIBERAFX_CHECK(stripCount == 2 && flags[0] == LIBERA_RIBBON_STRIP_CLOSED && flags[1] == 0);
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    const float tint[4] = {1, 1, 1, 1};
    auto counts = LiberaRibbonCounts{};
    // The ring's own flag closes it without the renderer's Loop: 5 rings + the open pair's 2.
    LIBERAFX_CHECK(libera_ribbon_topology_generate_strips(topology, nullptr, 0, nullptr, nullptr, &options, 0, 0, 1, tint, nullptr, 0,
        nullptr, 0, nullptr, &counts) == LIBERA_INSUFFICIENT_WORK);
    LIBERAFX_CHECK(counts.vertices == 10 + 4 && counts.indices == 24 + 6);
    // Subdivisions smooth the closing segment too: 4 segments x 4 steps, the last point before the first.
    topology->desc.subdivisions = 4;
    topology->points.clear();
    topology->starts.clear();
    liberafx::ribbon_topology::addStyledStrip(*topology, ring, 0, LIBERA_RIBBON_STRIP_CLOSED);
    LIBERAFX_CHECK(topology->points.size() == 16 && liberafx::ribbon_topology::stripFlags(*topology, 0) == LIBERA_RIBBON_STRIP_CLOSED);
    // A Filter shorter than a side cuts the ring into open runs.
    topology->desc.subdivisions = 1;
    topology->desc.filterLength = 1;
    topology->points.clear();
    topology->starts.clear();
    liberafx::ribbon_topology::addStyledStrip(*topology, ring, 0, LIBERA_RIBBON_STRIP_CLOSED);
    LIBERAFX_CHECK(libera_ribbon_topology_strip_flags(topology, &flags, &stripCount) == LIBERA_OK);
    for (auto strip = 0u; strip < stripCount; ++strip) LIBERAFX_CHECK(flags[strip] == 0);
    libera_ribbon_topology_destroy(topology);
}

// #193: a strip ends where the Constraint broke the link, and no strip joins the two ends; a ring opens there and runs
// over its seam; the renderer's Loop closes whole strips only; the Filter and Tile (World) U go on as before.
struct Torn final {
    std::vector<std::vector<int>> strips;
    std::vector<std::uint32_t> flags;
    std::vector<double> origins;
    std::uint32_t looped = 0; // segments drawn with the renderer's Loop on
};

auto tear(std::uint32_t closed, float filter, const std::vector<std::uint64_t>& broken, float maxSegment = 0) -> Torn
{
    auto desc = LiberaRibbonTopologyDesc{};
    desc.rule = closed ? LIBERA_RIBBON_TOPOLOGY_POINT_ORDER : LIBERA_RIBBON_TOPOLOGY_CHAIN;
    desc.closed = closed;
    desc.maxParticles = 16;
    desc.tailWidth = desc.tailAlpha = 1;
    desc.subdivisions = 1;
    desc.filterLength = filter;
    desc.maxSegment = maxSegment;
    const auto cuts = (filter > 0 && filter < 3) || (maxSegment > 0 && maxSegment < 3);
    auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    // Points 1..8 along X, one apart but for 6 -> 7, which is 3.
    auto particles = std::vector<LiberaCpuParticleSnapshot>(8);
    for (auto index = 0; index < 8; ++index)
    {
        particles[index].id = static_cast<std::uint64_t>(index) + 1;
        particles[index].position[0] = index + (index > 5 ? 2 : 0);
        particles[index].size[0] = particles[index].color[3] = 1;
    }
    LIBERAFX_CHECK(libera_ribbon_topology_set_broken_links(topology, broken.data(), static_cast<std::uint32_t>(broken.size() / 2)) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, particles.data(), 8) == LIBERA_OK);
    LIBERAFX_CHECK(topology->links.size() == 7 + closed - (maxSegment > 0 && maxSegment < 3 ? 1 : 0)); // the Constraint still sees every pair
    auto out = Torn{};
    for (auto strip = std::size_t{}; strip < topology->starts.size(); ++strip)
    {
        const auto end = strip + 1 < topology->starts.size() ? topology->starts[strip + 1] : topology->points.size();
        auto& points = out.strips.emplace_back();
        for (auto at = std::size_t{topology->starts[strip]}; at < end; ++at)
        {
            const auto x = static_cast<int>(topology->points[at].x);
            points.push_back(x > 5 ? x - 1 : x + 1);
        }
        out.flags.push_back(liberafx::ribbon_topology::stripFlags(*topology, strip));
        out.origins.push_back(topology->origins[strip]);
    }
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    const float tint[4] = {1, 1, 1, 1};
    auto counts = LiberaRibbonCounts{};
    (void)libera_ribbon_topology_generate_strips(topology, nullptr, 0, nullptr, nullptr, &options, 0, LIBERA_RIBBON_STRIP_CLOSED, 1, tint,
        nullptr, 0, nullptr, 0, nullptr, &counts);
    out.looped = counts.indices / 6;
    libera_ribbon_topology_reset(topology); // a reset mends
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, particles.data(), 8) == LIBERA_OK);
    LIBERAFX_CHECK(topology->starts.size() == (cuts ? 2u : 1u));
    libera_ribbon_topology_destroy(topology);
    return out;
}

void brokenLinks()
{
    using Strips = std::vector<std::vector<int>>;
    constexpr auto torn = std::uint32_t{LIBERA_RIBBON_STRIP_TORN};
    const auto whole = tear(0, 0, {2, 9, 1, 3}); // pairs the strip does not join cut nothing
    LIBERAFX_CHECK(whole.strips == Strips({{1, 2, 3, 4, 5, 6, 7, 8}}) && whole.flags[0] == 0 && whole.looped == 8);
    const auto one = tear(0, 0, {4, 3}); // either id first
    LIBERAFX_CHECK(one.strips == Strips({{1, 2, 3}, {4, 5, 6, 7, 8}}) && one.flags == std::vector<std::uint32_t>(2, torn));
    LIBERAFX_CHECK(one.origins == std::vector<double>({0, 3}) && one.looped == 2 + 4);
    // A point between two broken links draws nothing.
    LIBERAFX_CHECK(tear(0, 0, {3, 4, 4, 5}).strips == Strips({{1, 2, 3}, {5, 6, 7, 8}}));
    LIBERAFX_CHECK(tear(0, 2, {3, 4}).strips == Strips({{1, 2, 3}, {4, 5, 6}, {7, 8}}));
    LIBERAFX_CHECK(tear(1, 0, {}).flags == std::vector<std::uint32_t>(1, LIBERA_RIBBON_STRIP_CLOSED));
    const auto ring = tear(1, 0, {3, 4});
    LIBERAFX_CHECK(ring.strips == Strips({{4, 5, 6, 7, 8, 1, 2, 3}}) && ring.flags[0] == torn && ring.looped == 7);
    LIBERAFX_CHECK(tear(1, 0, {8, 1}).strips == Strips({{1, 2, 3, 4, 5, 6, 7, 8}}));
    LIBERAFX_CHECK(tear(1, 0, {3, 4, 6, 7}).strips == Strips({{4, 5, 6}, {7, 8, 1, 2, 3}}));
}

// #451: a strip that the Filter or Max Segment cuts stays open with the renderer's Loop; so does one whose closing link the
// Filter drops. A whole strip closes as before.
void cutStripsStayOpen()
{
    using Strips = std::vector<std::vector<int>>;
    constexpr auto torn = std::uint32_t{LIBERA_RIBBON_STRIP_TORN};
    for (const auto& cut : {tear(0, 2, {}), tear(0, 0, {}, 2), tear(1, 2, {})})
    {
        LIBERAFX_CHECK(cut.strips == Strips({{1, 2, 3, 4, 5, 6}, {7, 8}}));
        LIBERAFX_CHECK(cut.flags == std::vector<std::uint32_t>(2, torn) && cut.looped == 5 + 1);
    }
    const auto open = tear(0, 4, {}); // every link is short enough, the way back (9) is not
    LIBERAFX_CHECK(open.strips.size() == 1 && open.flags[0] == torn && open.looped == 7);
    const auto whole = tear(0, 10, {}, 5);
    LIBERAFX_CHECK(whole.strips.size() == 1 && whole.flags[0] == 0 && whole.looped == 8);
}

// The same six points through the Build kernel of GPU particles: x 0, 1, 2, then 5, 6, 7.
void gpuCutStripsStayOpen()
{
    using namespace lfx_topology_lsl;
    struct Case final { float filter, maxSegment; std::uint32_t points, segments, dropped; bool closed; };
    for (const auto& expected : {Case{0, 0, 7, 6, 0, true}, Case{10, 10, 7, 6, 0, true}, Case{2, 0, 6, 5, 1, false},
             Case{4, 0, 6, 5, 0, false}, Case{0, 2, 6, 4, 0, false}})
    {
        auto c = Context{};
        c.Capacity = 64;
        c.Rule = 0; // Chain
        c.PointCapacity = c.SegmentCapacity = 64;
        c.Planes = 1u | 256u;
        c.Tint = float4(1, 1, 1, 1);
        c.Neighbors = float4(0, 0, 0, expected.filter);
        c.MaxSegment = expected.maxSegment;
        c.Particles.assign(c.Capacity, LiberaParticle{});
        for (auto index = 0u; index < 6u; ++index)
        {
            auto& p = c.Particles[index];
            LiberaParticleSetPosition(p, float3(static_cast<float>(index + (index > 2 ? 2 : 0)), 0, 0));
            LiberaParticleSetAge(p, 10.0f - index);
            LiberaParticleSetSize(p, float2(1, 1));
            LiberaParticleSetColor(p, float4(1, 1, 1, 1));
            LiberaParticleSetAlive(p, true);
        }
        c.PointRows = {float4(1, 0, 0, 0), float4(0, 1, 0, 0), float4(0, 0, 1, 0)};
        c.Points.assign(c.PointCapacity * 3, float4{});
        c.Segments.assign(c.SegmentCapacity, 0);
        c.Counters.assign(16, 0);
        c.Drawn = c.Particles;
        g = &c;
        countAndBuild();
        g = nullptr;
        LIBERAFX_CHECK(c.Counters[0] == expected.points && c.Counters[1] == expected.segments);
        for (auto point = 0u; point < expected.points; ++point)
            LIBERAFX_CHECK((asuint(c.Points[point * 3 + 2].z) >> 31 != 0) == expected.closed);
        LIBERAFX_CHECK(std::count_if(c.Segments.begin(), c.Segments.begin() + expected.segments, [](auto first) { return first >= 0x80000000u; }) == static_cast<std::ptrdiff_t>(expected.dropped));
    }
}

// Lines of trailPoints births: where each strip begins, how long it is, and whether Loop closes it.
struct Lines final { std::vector<std::vector<int>> strips; std::vector<bool> open; };

auto operator==(const Lines& a, const Lines& b) -> bool { return a.strips == b.strips && a.open == b.open; }

// births: the alive ones, from 0, in any order.
auto cpuLines(std::uint32_t line, const std::vector<int>& births, float maxSegment = 0) -> Lines
{
    auto desc = LiberaRibbonTopologyDesc{LIBERA_RIBBON_TOPOLOGY_CHAIN, line, 0, maxSegment, 64, 1, 1, 0, 1};
    auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    auto particles = std::vector<LiberaCpuParticleSnapshot>(births.size());
    for (auto index = std::size_t{}; index < births.size(); ++index)
    {
        auto& p = particles[index];
        p.id = static_cast<std::uint64_t>(births[index]) + 1;
        p.position[0] = births[index];
        p.size[0] = p.size[1] = p.color[0] = p.color[1] = p.color[2] = p.color[3] = 1;
    }
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, particles.data(), static_cast<std::uint32_t>(particles.size())) == LIBERA_OK);
    // The same on compute is left to the CPU: the slots there do not count births.
    const LiberaTopologyComputeFrame* frame = nullptr;
    auto fallback = 0u;
    LIBERAFX_CHECK(libera_ribbon_topology_compute_prepare(topology, 0, particles.data(), static_cast<std::uint32_t>(particles.size()),
        &frame, &fallback) == LIBERA_OK);
    LIBERAFX_CHECK((fallback == LIBERA_TOPOLOGY_FALLBACK_RULE_NOT_ON_COMPUTE) == (line != 0));
    auto lines = Lines{};
    for (auto strip = std::size_t{}; strip < topology->starts.size(); ++strip)
    {
        const auto end = strip + 1 < topology->starts.size() ? topology->starts[strip + 1] : topology->points.size();
        auto& out = lines.strips.emplace_back();
        for (auto point = static_cast<std::size_t>(topology->starts[strip]); point < end; ++point) out.push_back(static_cast<int>(topology->points[point].x));
        lines.open.push_back(out.size() < 3 || (liberafx::ribbon_topology::stripFlags(*topology, strip) & LIBERA_RIBBON_STRIP_TORN) != 0); // two points are no ring
    }
    libera_ribbon_topology_destroy(topology);
    return lines;
}

// The same particles in the ring of a GPU emitter of 12: birth n in slot n mod 12.
auto gpuLines(std::uint32_t line, const std::vector<int>& births) -> Lines
{
    using namespace lfx_topology_lsl;
    auto c = Context{};
    c.Capacity = 12;
    c.Rule = 0;
    c.TrailPoints = std::max(line, 1u);
    c.PointCapacity = c.SegmentCapacity = 64;
    c.Planes = 1u | 256u;
    c.Tint = float4(1, 1, 1, 1);
    c.Particles.assign(c.Capacity, LiberaParticle{});
    for (const auto birth : births)
    {
        auto& p = c.Particles[static_cast<std::size_t>(birth) % 12];
        LiberaParticleSetPosition(p, float3(static_cast<float>(birth), 0, 0));
        LiberaParticleSetAge(p, 100.0f - birth);
        LiberaParticleSetSize(p, float2(1, 1));
        LiberaParticleSetColor(p, float4(1, 1, 1, 1));
        LiberaParticleSetAlive(p, true);
    }
    c.PointRows = {float4(1, 0, 0, 0), float4(0, 1, 0, 0), float4(0, 0, 1, 0)};
    c.Points.assign(c.PointCapacity * 3, float4{});
    c.Segments.assign(c.SegmentCapacity, 0);
    c.Counters.assign(16, 0);
    c.Drawn = c.Particles;
    g = &c;
    for (auto thread = 0u; thread < c.Capacity; ++thread) BuildMain(uint3{thread, 0, 0});
    g = nullptr;
    auto lines = Lines{};
    for (auto point = 0u; point < c.Counters[0];)
    {
        const auto last = asuint(c.Points[point * 3 + 2].w);
        const auto closed = asuint(c.Points[point * 3 + 2].z) >> 31 != 0;
        auto& out = lines.strips.emplace_back();
        for (; point <= last; ++point) out.push_back(static_cast<int>(c.Points[point * 3].x));
        if (closed) out.pop_back(); // the seam
        lines.open.push_back(!closed);
    }
    return lines;
}

void linesOfPoints()
{
    // One line, as before. Lines of four: full ones, one that still grows, one that lost a particle in its middle.
    LIBERAFX_CHECK((cpuLines(0, {0, 1, 2, 3, 4}) == Lines{{{0, 1, 2, 3, 4}}, {false}}));
    LIBERAFX_CHECK((cpuLines(4, {9, 8, 7, 6, 5, 4, 3, 2, 1, 0}) == Lines{{{0, 1, 2, 3}, {4, 5, 6, 7}, {8, 9}}, {false, false, true}}));
    LIBERAFX_CHECK((cpuLines(4, {0, 1, 3, 4, 5, 6, 7}) == Lines{{{0, 1, 3}, {4, 5, 6, 7}}, {true, false}}));
    // Whole lines may be gone, and a line is cut by Break longer than too, without opening the next one.
    LIBERAFX_CHECK((cpuLines(4, {8, 9, 10, 11}) == Lines{{{8, 9, 10, 11}}, {false}}));
    LIBERAFX_CHECK((cpuLines(5, {0, 1, 3, 4, 5, 6, 7, 8, 9}, 1.5f) == Lines{{{0, 1}, {3, 4}, {5, 6, 7, 8, 9}}, {true, true, false}}));
    // The GPU joins the same; in its ring line 3 (births 12 to 15) has taken the slots of line 0.
    for (const auto& births : {std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, {0, 1, 3, 4, 5, 6, 7}, {4, 5, 6, 7, 8, 9, 10, 11}})
        for (const auto line : {2u, 3u, 4u, 6u, 12u}) LIBERAFX_CHECK(cpuLines(line, births) == gpuLines(line, births));
    LIBERAFX_CHECK((gpuLines(4, {4, 5, 6, 7, 8, 9, 10, 11, 12, 13}) == Lines{{{12, 13}, {4, 5, 6, 7}, {8, 9, 10, 11}}, {true, false, false}}));
    LIBERAFX_CHECK((gpuLines(12, {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13}) == Lines{{{12, 13}, {2, 3, 4, 5, 6, 7, 8, 9, 10, 11}}, {true, true}}));
    // 1 is no line, and the other rules have none.
    for (const auto& [rule, line] : {std::pair{LIBERA_RIBBON_TOPOLOGY_CHAIN, 1u}, {LIBERA_RIBBON_TOPOLOGY_CHAIN, 65537u},
             {LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL, 4u}, {LIBERA_RIBBON_TOPOLOGY_POINT_ORDER, 4u}})
    {
        auto desc = LiberaRibbonTopologyDesc{static_cast<std::uint32_t>(rule), line, 0, 0, 64, 1, 1, 0, 1};
        auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
        LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT);
    }
}

// GPU vs CPU: the gpu-topology Build kernel (GpuTopology.lsl through the C++ shim) with the Loop bit closes a Chain of
// six particles on a hexagon exactly as the CPU generator closes the same points: one more point (the seam, the first
// point again, bit 31 on the first index), one more segment, and the same U at every point, in every UV mode.
void gpuBuildParity()
{
    using namespace lfx_topology_lsl;
    constexpr auto count = 6u;
    auto ring = std::array<LiberaRibbonPoint, count>{};
    for (auto index = 0u; index < count; ++index)
    {
        const auto angle = index * 2.0 * 3.14159265358979 / count + 0.3 * (index % 2); // uneven sides
        ring[index] = {static_cast<float>(2 * std::cos(angle)), static_cast<float>(0.25 * index),
            static_cast<float>(2 * std::sin(angle)), 0.4f, 1, 1, 1, 1};
    }
    const float uvs[3][4] = {{0, 0, 0, 0}, {1.5f, 0, 0, 0}, {1, 2, 0.25f, 0.25f}};
    const std::uint32_t modes[3] = {LIBERA_RIBBON_UV_STRETCH, LIBERA_RIBBON_UV_TILE, LIBERA_RIBBON_UV_THREE_SLICE_LENGTH};
    for (auto variant = 0u; variant < 3u; ++variant)
    {
        for (const auto loop : {false, true})
        {
            auto c = Context{};
            c.Capacity = 64;
            c.Rule = 0; // Chain
            c.PointCapacity = c.SegmentCapacity = 64;
            c.Planes = 1u | (loop ? 256u : 0u);
            c.UvMode = modes[variant];
            c.Uv = float4(uvs[variant][0], uvs[variant][1], uvs[variant][2], uvs[variant][3]);
            c.Tint = float4(1, 1, 1, 1);
            c.Particles.assign(c.Capacity, LiberaParticle{});
            for (auto index = 0u; index < count; ++index)
            {
                auto& p = c.Particles[index];
                LiberaParticleSetPosition(p, float3(ring[index].x, ring[index].y, ring[index].z));
                LiberaParticleSetAge(p, 10.0 - index); // younger later
                LiberaParticleSetSize(p, float2(ring[index].width, ring[index].width));
                LiberaParticleSetColor(p, float4(1, 1, 1, 1));
                LiberaParticleSetSeed(p, index);
                LiberaParticleSetAlive(p, true);
            }
            c.PointRows = {float4(1, 0, 0, 0), float4(0, 1, 0, 0), float4(0, 0, 1, 0)};
            c.Points.assign(c.PointCapacity * 3, float4{});
            c.Segments.assign(c.SegmentCapacity, 0);
            c.Counters.assign(16, 0);
            c.Drawn = c.Particles; // #277: no step between
            g = &c;
            countAndBuild();
            g = nullptr;
            const auto stored = loop ? count + 1 : count;
            LIBERAFX_CHECK(c.Counters[0] == stored && c.Counters[1] == stored - 1);
            const auto strip = c.Points[2];
            LIBERAFX_CHECK((asuint(strip.z) & 0x7fffffffu) == 0 && ((asuint(strip.z) >> 31) != 0) == loop);
            LIBERAFX_CHECK(asuint(strip.w) == stored - 1);
            for (auto segment = 0u; segment + 1 < stored; ++segment) LIBERAFX_CHECK(c.Segments[segment] == segment);
            auto options = liberafx::ribbon::gpuUvOptions(modes[variant], uvs[variant]);
            options.upY = 1;
            const auto cpu = generate(ring.data(), count, options, 0, loop ? LIBERA_RIBBON_STRIP_CLOSED : 0u);
            LIBERAFX_CHECK(cpu.result == LIBERA_OK && cpu.counts.vertices == stored * 2);
            for (auto index = 0u; index < stored; ++index)
            {
                // Each GPU point against the CPU ring of the same place (the seam is the first point again).
                const auto& gpu = c.Points[index * 3];
                const auto& source = ring[index % count];
                LIBERAFX_CHECK(gpu.x == source.x && gpu.y == source.y && gpu.z == source.z && gpu.w == source.width);
                LIBERAFX_CHECK(near(c.Points[index * 3 + 2].x, cpu.vertices[index * 2].u));
            }
        }
    }
}

// #341 the value rows of GpuTopology (Planes bits 9-11): behind the points of a looped Chain each point has its particle's
// values and the seam the first point's; without the bits nothing is written there. A Trail keeps the values of the moment a
// point was laid, the cut tail point lies between its neighbours (Random is the older one's), and the head has those of now.
void gpuParticleValues()
{
    using namespace lfx_topology_lsl;
    const auto run = [](Context& c, auto kernel)
    {
        c.Drawn = c.Particles; // #277: no step between
        g = &c;
        for (auto thread = 0u; thread < c.Capacity; ++thread) kernel(uint3{thread, 0, 0});
        g = nullptr;
    };
    const auto build = [](Context& c)
    {
        c.Drawn = c.Particles;
        g = &c;
        countAndBuild();
        g = nullptr;
    };
    const auto same = [](float4 a, float4 b) { return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z) && near(a.w, b.w); };
    const auto random = [](std::uint32_t seed) { return LiberaParticleRandom(seed); };
    const auto setup = [](Context& c, std::uint32_t rule, std::uint32_t rows)
    {
        c.Capacity = 64;
        c.Rule = rule;
        c.PointCapacity = c.SegmentCapacity = 32;
        c.Planes = 1u | (rows << 9u);
        c.Tint = float4(1, 1, 1, 1);
        c.Particles.assign(c.Capacity, LiberaParticle{});
        // #225: the lanes, by the slots of attributes: a fixed one, words of the named ones (a row of them) as a whole number and
        // as a bool, one that nothing writes, and from the next row on the second word as it is.
        constexpr auto named = LIBERA_PARTICLE_NAMED_SLOT + kFirstNamed;
        c.PointValues = {4, named | 1 << 16, (named + 1) | 3 << 16, 65535, named + 1, 65535, 65535, 65535};
        c.Named.assign(c.Capacity, {});
        c.PointRows = {float4(1, 0, 0, 0), float4(0, 1, 0, 0), float4(0, 0, 1, 0)};
        c.Meta.assign(c.Capacity, uint4(0, 0, 0, 0));
    };
    const auto place = [](Context& c, std::uint32_t slot, float3 position, double age, double custom)
    {
        auto& p = c.Particles[slot];
        LiberaParticleSetPosition(p, position);
        LiberaParticleSetAge(p, float(age));
        LiberaParticleSetLifetime(p, 8);
        LiberaParticleSetSize(p, float2(0.5, 0.5));
        LiberaParticleSetColor(p, float4(1, 1, 1, 1));
        LiberaParticleSetSeed(p, 100 + slot);
        LiberaParticleSetAlive(p, true);
        LiberaParticleSetRotation(p, float(custom));
        c.Named[slot] = uint4(std::uint32_t(-int(custom)), asuint(custom + 0.5), 0, 0);
    };
    const auto clear = [](Context& c, std::uint32_t rows)
    {
        c.Points.assign(c.PointCapacity * (3 + rows), float4(-7, -7, -7, -7));
        c.Segments.assign(c.SegmentCapacity, 0);
        c.Counters.assign(16, 0);
    };

    for (const auto rows : {0u, 1u, 2u, 3u})
    {
        auto c = Context{};
        setup(c, 0, rows);
        c.Planes |= 256u; // Loop
        place(c, 0, float3(0, 0, 0), 4, 1);
        place(c, 1, float3(1, 0, 0), 3, 2);
        place(c, 2, float3(1, 1, 0), 2, 3);
        clear(c, 3); // room for three rows, to see that fewer stay inside theirs
        build(c);
        LIBERAFX_CHECK(c.Counters[0] == 4 && c.Counters[1] == 3);
        for (auto point = 0u; point < 4; ++point)
        {
            const auto slot = point % 3;
            const auto base = c.PointCapacity * 3 + point * rows;
            if (rows > 0)
                LIBERAFX_CHECK(same(c.Points[base], float4((4.0 - slot) / 8, 4.0 - slot, 8, random(100 + slot))));
            if (rows > 1) LIBERAFX_CHECK(same(c.Points[base + 1], float4(1.0 + slot, -1.0 - slot, 1, 0)));
            if (rows > 2) LIBERAFX_CHECK(same(c.Points[base + 2], float4(1.5 + slot, 0, 0, 0)));
        }
        for (auto index = c.PointCapacity * 3 + 4 * rows; index < c.Points.size(); ++index) LIBERAFX_CHECK(c.Points[index].x == -7);
    }

    // A trail of one particle that moves 1 along x per step; Max Length 1.5 keeps half of the first segment.
    auto c = Context{};
    setup(c, 1, 2);
    c.TrailPoints = 4;
    c.MaxAge = 100;
    c.History.assign(c.Capacity * c.TrailPoints * 5, float4{});
    c.Center = float4(0, 0, 0, 1.5);
    for (auto step = 0; step < 3; ++step)
    {
        c.Time = float(step + 1);
        place(c, 5, float3(float(step), 0, 0), step, 10.0 * step);
        run(c, TrailMain);
    }
    // The head is the particle now, not yet a point of its trail: a step too short to commit.
    c.Time = 4;
    c.MinDistance = 0.5f;
    place(c, 5, float3(2.25f, 0, 0), 3, 30);
    run(c, TrailMain);
    clear(c, 2);
    build(c);
    LIBERAFX_CHECK(c.Counters[0] == 4);
    const auto base = c.PointCapacity * 3;
    const auto seed = random(105);
    LIBERAFX_CHECK(near(c.Points[0].x, 0.75) && near(c.Points[3].x, 1) && near(c.Points[6].x, 2) && near(c.Points[9].x, 2.25));
    // Cut twice, at 0.5 and at 0.75: each time between the point and the next one.
    LIBERAFX_CHECK(same(c.Points[base], float4(0.75 / 8, 0.75, 8, seed)));
    LIBERAFX_CHECK(same(c.Points[base + 1], float4(7.5, -7.5, 1, 0)));
    LIBERAFX_CHECK(same(c.Points[base + 2], float4(1.0 / 8, 1, 8, seed)) && near(c.Points[base + 3].x, 10));
    LIBERAFX_CHECK(same(c.Points[base + 4], float4(2.0 / 8, 2, 8, seed)) && near(c.Points[base + 5].x, 20));
    LIBERAFX_CHECK(same(c.Points[base + 6], float4(3.0 / 8, 3, 8, seed)) && near(c.Points[base + 7].x, 30));
    // What the pixel does with two rows: the older one's Random up to the next point.
    const auto mixed = LiberaRibbonStandard(float4(0, 0, 8, 0.2), float4(1, 8, 8, 0.9), 0.5f);
    LIBERAFX_CHECK(same(mixed, float4(0.5, 4, 8, 0.2)));
}

}

int main()
{
    ribbon_loop_tests::loopOffIsUnchanged();
    ribbon_loop_tests::closedSquare();
    ribbon_loop_tests::surfaceNormals();
    ribbon_loop_tests::tangentsWrap();
    ribbon_loop_tests::topologyLoop();
    ribbon_loop_tests::adapterLoop();
    ribbon_loop_tests::topologyRingStrip();
    ribbon_loop_tests::brokenLinks();
    ribbon_loop_tests::cutStripsStayOpen();
    ribbon_loop_tests::gpuCutStripsStayOpen();
    ribbon_loop_tests::linesOfPoints();
    ribbon_loop_tests::gpuBuildParity();
    ribbon_loop_tests::gpuParticleValues();
    return 0;
}
