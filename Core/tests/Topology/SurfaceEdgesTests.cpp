// #479 the rule Surface Edges: PointSet::surfaceEdges and libera_ribbon_topology_set_surface, on procedural surfaces.
#include "liberafx/engine/Math/LbRandom.generated.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/LiberaFX.h"
#include "../Procedural/ModelPacket.h"
#include "../TestCheck.h"
#include "TopologyComputeEmulator.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <vector>

using namespace liberafx;
using namespace liberafx::point_set;

namespace surface_edges_tests {

using Pair = std::array<std::uint64_t, 2>;

static auto surface(std::uint32_t shape) -> PointSet
{
    const auto model = model_packet::build(model_packet::steps(model_packet::simpleShape(shape)));
    auto set = PointSet{};
    LIBERAFX_CHECK(set.configure(model.view()) == Result::Ok);
    return set;
}

static auto edgesOf(const PointSet& set) -> SurfaceEdges
{
    auto out = SurfaceEdges{};
    LIBERAFX_CHECK(set.surfaceEdges(out) == Result::Ok && out.points == set.count(Domain::Point));
    return out;
}

static auto place(const PointSet& set, std::uint32_t point) -> std::array<double, 3>
{
    double p[4]{};
    LIBERAFX_CHECK(set.read(Location{0, Domain::Point, point, 0, 0}, 0, p) == Result::Ok);
    // The points of a pole differ in their last digits.
    const auto near = [](double value) { return std::round(value * 1.e5) / 1.e5 + 0.0; };
    return {near(p[0]), near(p[1]), near(p[2])};
}

// A ball has as many edges as corners and faces together, less two, however many of its points lie at one place.
static void closedSurface(std::uint32_t shape)
{
    const auto set = surface(shape);
    const auto edges = edgesOf(set);
    auto places = std::set<std::array<double, 3>>{};
    for (auto point = 0u; point < edges.points; ++point) places.insert(place(set, point));
    auto faces = 0u;
    for (auto index = 0u; index < set.count(Domain::Primitive); ++index)
    {
        std::uint32_t corners[3]{};
        LIBERAFX_CHECK(set.corners(index, corners));
        const auto a = place(set, corners[0]), b = place(set, corners[1]), c = place(set, corners[2]);
        if (a != b && b != c && c != a) ++faces;
    }
    LIBERAFX_CHECK(edges.edges.size() + 2 == places.size() + faces);
    auto joined = std::set<std::array<std::array<double, 3>, 2>>{};
    for (const auto& edge : edges.edges)
    {
        auto a = place(set, edge[0]), b = place(set, edge[1]);
        LIBERAFX_CHECK(edge[0] < edge[1] && a != b);
        if (b < a) std::swap(a, b);
        LIBERAFX_CHECK(joined.insert({a, b}).second); // no line lies on another
    }
}

// Merge Distance: the points of a surface that are at one place count once, and the surface itself stays as it is.
static void merged(std::uint32_t shape)
{
    const auto whole = surface(shape);
    auto places = std::set<std::array<double, 3>>{};
    for (auto point = 0u; point < whole.count(Domain::Point); ++point) places.insert(place(whole, point));
    LIBERAFX_CHECK(places.size() < whole.count(Domain::Point)); // the shape has seams
    auto set = whole;
    LIBERAFX_CHECK(set.merge(1.e-4) == Result::Ok);
    LIBERAFX_CHECK(set.count(Domain::Point) == whole.count(Domain::Point) && set.pickCount(Domain::Point) == places.size());
    LIBERAFX_CHECK(set.pickCount(Domain::Primitive) == whole.pickCount(Domain::Primitive));
    auto left = std::vector<std::uint32_t>{};
    for (auto point = 0u; point < set.count(Domain::Point); ++point)
    {
        const auto first = set.mergedInto(point);
        LIBERAFX_CHECK(first <= point && set.mergedInto(first) == first && place(set, first) == place(set, point));
        if (first == point) left.push_back(point);
    }
    LIBERAFX_CHECK(set.chains() && set.chains()->leaveOutGone && set.chains()->points == left);
    // The edges are numbered by the points that are left, so an edge is a pair of particles, one a point.
    auto edges = SurfaceEdges{}, before = SurfaceEdges{};
    LIBERAFX_CHECK(set.surfaceEdges(edges) == Result::Ok && whole.surfaceEdges(before) == Result::Ok);
    LIBERAFX_CHECK(edges.points == places.size() && edges.edges.size() == before.edges.size());
    for (auto index = std::size_t{}; index < edges.edges.size(); ++index)
        for (auto end = 0u; end < 2; ++end) LIBERAFX_CHECK(left[edges.edges[index][end]] == before.edges[index][end]);
    // The GPU picks its points from the same list: a count and the numbers.
    auto words = std::vector<std::uint32_t>{};
    std::uint32_t header[kLbGpuSetWords]{};
    set.appendGpu(words, 0, header);
    LIBERAFX_CHECK(header[25] != 0 && words[header[25] + 1] == 0);
    const auto list = words[header[25]];
    LIBERAFX_CHECK(words[list] == left.size() && std::equal(left.begin(), left.end(), words.begin() + list + 1));
    // It lasts through a pose and a weight; a larger distance leaves fewer, a wrong one is refused.
    auto xyz = std::vector<float>{};
    for (auto point = 0u; point < set.count(Domain::Point); ++point)
        for (const auto value : place(set, point)) xyz.push_back(static_cast<float>(value) * 2);
    auto moved = set;
    LIBERAFX_CHECK(moved.reposition(xyz.data(), set.count(Domain::Point)) == Result::Ok && moved.weighMerged() == Result::Ok);
    LIBERAFX_CHECK(moved.pickCount(Domain::Point) == places.size());
    auto one = whole;
    LIBERAFX_CHECK(one.merge(1000) == Result::Ok && one.pickCount(Domain::Point) == 1);
    LIBERAFX_CHECK(one.merge(-1) == Result::InvalidArgument && one.merge(std::nan("")) == Result::InvalidArgument);
}

static auto topology() -> LiberaRibbonTopologyHandle
{
    auto desc = LiberaRibbonTopologyDesc{};
    desc.rule = LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES;
    desc.maxParticles = 65536;
    desc.tailWidth = desc.tailAlpha = 1;
    desc.subdivisions = 1;
    auto out = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &out) == LIBERA_OK);
    desc.radius = 1; // a setting of another rule
    auto none = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &none) != LIBERA_OK);
    return out;
}

static auto particle(std::uint64_t id) -> LiberaCpuParticleSnapshot
{
    auto out = LiberaCpuParticleSnapshot{};
    out.id = id;
    out.position[0] = static_cast<double>(id & 0xffffu); // tells who an end of a strip is
    out.color[0] = out.color[1] = out.color[2] = out.color[3] = out.size[0] = out.size[1] = 1;
    return out;
}

// The two-point strips of an update, each as the ids (low words) of its ends, the tail first.
static auto strips(LiberaRibbonTopologyHandle handle, const std::vector<std::uint64_t>& ids) -> std::vector<Pair>
{
    auto particles = std::vector<LiberaCpuParticleSnapshot>{};
    for (const auto id : ids) particles.push_back(particle(id));
    LIBERAFX_CHECK(libera_ribbon_topology_update(handle, 0, particles.data(), static_cast<std::uint32_t>(particles.size())) == LIBERA_OK);
    const LiberaRibbonPoint* points = nullptr;
    const std::uint32_t* starts = nullptr;
    auto pointCount = 0u, stripCount = 0u;
    LIBERAFX_CHECK(libera_ribbon_topology_strips(handle, &points, &pointCount, &starts, &stripCount) == LIBERA_OK);
    LIBERAFX_CHECK(pointCount == stripCount * 2);
    auto out = std::vector<Pair>{};
    for (auto strip = 0u; strip < stripCount; ++strip)
        out.push_back({static_cast<std::uint64_t>(points[starts[strip]].x), static_cast<std::uint64_t>(points[starts[strip] + 1].x)});
    return out;
}

static void rule()
{
    const auto handle = topology();
    // Two triangles with the common side 1-2, given in any order.
    const std::uint32_t square[10] = {2, 3, 0, 1, 1, 2, 0, 2, 1, 3};
    LIBERAFX_CHECK(strips(handle, {1, 2, 3, 4}).empty()); // no surface yet
    LIBERAFX_CHECK(libera_ribbon_topology_set_surface(handle, square, 5, 4, 0) == LIBERA_OK);
    // The particle 4 is on the point 0, where Point Set Sample puts it.
    const auto whole = std::vector<Pair>{{4, 1}, {4, 2}, {1, 2}, {1, 3}, {2, 3}};
    LIBERAFX_CHECK(strips(handle, {4, 1, 3, 2}) == whole); // particles come in any order
    // The fifth to be born starts the next round: rounds are not joined with each other, and who is dead leaves a gap.
    LIBERAFX_CHECK((strips(handle, {1, 2, 3, 4, 5, 6, 8}) ==
        std::vector<Pair>{{4, 1}, {4, 2}, {1, 2}, {1, 3}, {2, 3}, {8, 5}, {8, 6}, {5, 6}}));
    LIBERAFX_CHECK((strips(handle, {1, 2, 3}) == std::vector<Pair>{{1, 2}, {1, 3}, {2, 3}}));
    const std::uint64_t torn[2] = {2, 1};
    LIBERAFX_CHECK(libera_ribbon_topology_set_broken_links(handle, torn, 1) == LIBERA_OK);
    LIBERAFX_CHECK((strips(handle, {1, 2, 3}) == std::vector<Pair>{{1, 3}, {2, 3}}));
    libera_ribbon_topology_reset(handle); // mends the link and keeps the surface
    LIBERAFX_CHECK(strips(handle, {1, 2, 3, 4}) == whole);
    // The points of a set: the low word is the point, the high word its strip, which joins nobody and parts nobody.
    LIBERAFX_CHECK(libera_ribbon_topology_set_surface(handle, square, 5, 4, 1) == LIBERA_OK);
    const auto far = std::uint64_t{1} << 32;
    LIBERAFX_CHECK((strips(handle, {1, 2, far | 3, far | 4}) == std::vector<Pair>{{1, 2}, {1, 3}, {2, 3}, {2, 4}, {3, 4}}));
    LIBERAFX_CHECK((strips(handle, {1, 2, 3, 5}) == std::vector<Pair>{{1, 2}, {1, 3}, {2, 3}})); // 5 is past the surface
    LIBERAFX_CHECK(libera_ribbon_topology_set_surface(handle, nullptr, 0, 0, 0) == LIBERA_OK);
    LIBERAFX_CHECK(strips(handle, {1, 2, 3, 4}).empty());
    // Refused: a corner past the points, corners in the wrong order, another rule.
    const std::uint32_t past[2] = {0, 4}, turned[2] = {1, 0};
    LIBERAFX_CHECK(libera_ribbon_topology_set_surface(handle, past, 1, 4, 0) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_ribbon_topology_set_surface(handle, turned, 1, 4, 0) == LIBERA_INVALID_ARGUMENT);
    libera_ribbon_topology_destroy(handle);
    auto desc = LiberaRibbonTopologyDesc{};
    desc.maxParticles = 4;
    desc.tailWidth = desc.tailAlpha = 1;
    desc.subdivisions = 1;
    auto chain = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &chain) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_set_surface(chain, square, 5, 4, 0) == LIBERA_INVALID_ARGUMENT);
    libera_ribbon_topology_destroy(chain);
}

// A set of lines has its lines as edges, and one of loose points none.
static void linesAndPoints()
{
    auto vertices = std::vector<LiberaProceduralModelVertex>(4);
    for (auto index = 0u; index < 4; ++index) vertices[index].position[0] = static_cast<float>(index == 3 ? 0 : index);
    const std::uint32_t lines[9] = {0, 1, 1, 2, 1, 1, 2, 3, 3};
    auto view = LiberaProceduralModelView{};
    view.vertices = vertices.data();
    view.vertexCount = 4;
    auto set = PointSet{};
    LIBERAFX_CHECK(set.configure(view) == Result::Ok && edgesOf(set).edges.empty());
    view.indices = lines;
    view.indexCount = 9;
    LIBERAFX_CHECK(set.configure(view, true) == Result::Ok);
    // The point 3 is at the place of the point 0, which stands for both.
    LIBERAFX_CHECK((edgesOf(set).edges == std::vector<std::array<std::uint32_t, 2>>{{0, 1}, {0, 2}, {1, 2}}));
}

// The CPU particle on the corner of the GPU particle `number`: the one counts from 1, the other from 0, and Point Set Sample puts
// both where their ID says.
static auto twin(std::uint32_t number, std::uint32_t corners) -> std::uint32_t
{
    return number % corners == 0 ? number + corners : number;
}

static auto seedOf(std::uint64_t id) -> std::uint32_t { return math::random_rule::LiberaParticleSeed(479, static_cast<std::uint32_t>(id)); }

// The GPU build of the rule: `born` particles went through a ring of `capacity` slots, and those of `dead` are gone. The strips as
// the numbers of their ends, as strips() gives them.
// randoms: the random value that the material gets on each strip, when it reads one.
static auto kernel(const SurfaceEdges& surface, std::uint32_t capacity, std::uint32_t born, const std::set<std::uint32_t>& dead,
    std::map<Pair, float>* randoms = nullptr) -> std::vector<Pair>
{
    using namespace lfx_topology_lsl;
    auto emulator = TopologyComputeEmulator{};
    auto& c = emulator.context;
    c.Capacity = capacity;
    c.PointCapacity = c.SegmentCapacity = capacity * 6;
    c.Particles.resize(capacity);
    for (auto slot = 0u; slot < capacity; ++slot)
    {
        auto& p = c.Particles[slot];
        p = LiberaParticleEmpty();
        if (slot >= born) continue;
        const auto number = born - 1 - (born - 1 - slot) % capacity;
        const auto id = twin(number, surface.points);
        LiberaParticleSetPosition(p, float3(id, 0, 0));
        LiberaParticleSetSize(p, float2(1, 1));
        LiberaParticleSetColor(p, float4(1, 1, 1, 1));
        LiberaParticleSetAlive(p, dead.count(id) == 0);
        LiberaParticleSetSeed(p, seedOf(id));
    }
    c.Drawn = c.Particles;
    c.Tint = float4(1, 1, 1, 1);
    c.Points.resize(c.PointCapacity * 4);
    if (randoms) c.Planes = 1u | (1u << 9); // one value row a point
    c.Segments.resize(c.SegmentCapacity);
    c.Counters.resize(8);
    auto rows = std::vector<float>{};
    LIBERAFX_CHECK(packSurface(surface, rows) == Result::Ok && rows.size() % 4 == 0);
    c.PointRows = {float4(1, 0, 0, 0), float4(0, 1, 0, 0), float4(0, 0, 1, 0), float4(surface.points, born >> 16, born & 0xffffu, 0)};
    for (auto index = std::size_t{}; index < rows.size(); index += 4)
        c.PointRows.push_back(float4(rows[index], rows[index + 1], rows[index + 2], rows[index + 3]));
    emulator.rebuild(9);
    LIBERAFX_CHECK(c.Counters[0] == c.Counters[1] * 2 && c.Counters[0] <= c.PointCapacity);
    auto out = std::vector<Pair>{};
    for (auto segment = 0u; segment < c.Counters[1]; ++segment)
    {
        const auto first = c.Segments[segment];
        out.push_back({static_cast<std::uint64_t>(c.Points[first * 3].x), static_cast<std::uint64_t>(c.Points[first * 3 + 3].x)});
        if (!randoms) continue;
        const auto* rows = &c.Points[c.PointCapacity * 3 + first];
        LIBERAFX_CHECK(rows[0].w == rows[1].w);
        randoms->emplace(out.back(), rows[0].w);
    }
    std::sort(out.begin(), out.end());
    return out;
}

// The kernels join the same particles as the CPU, also when the ring has gone round and when a round is not whole.
static void gpu()
{
    const auto set = surface(LIBERA_SHAPE_EVEN_SPHERE);
    const auto edges = edgesOf(set);
    const auto handle = topology();
    auto flat = std::vector<std::uint32_t>{};
    for (const auto& edge : edges.edges) flat.insert(flat.end(), edge.begin(), edge.end());
    LIBERAFX_CHECK(libera_ribbon_topology_set_surface(handle, flat.data(), static_cast<std::uint32_t>(edges.edges.size()), edges.points, 0) == LIBERA_OK);
    struct Case final { std::uint32_t capacity, born; std::set<std::uint32_t> dead; };
    const auto n = edges.points;
    for (const auto& item : {Case{n, n, {}}, Case{n, n, {1, 7}}, Case{n * 2, n + 5, {}}, Case{n, n + n / 2, {n + 1}}, Case{n * 2 + 3, n * 7 + 11, {}},
             Case{64, 70000, {}}, Case{n, 0, {}}})
    {
        auto ids = std::vector<std::uint64_t>{};
        const auto oldest = item.born > item.capacity ? item.born - item.capacity : 0u;
        for (auto number = oldest; number < item.born; ++number)
            if (item.dead.count(twin(number, n)) == 0) ids.push_back(twin(number, n));
        auto wanted = strips(handle, ids);
        for (auto& pair : wanted) for (auto& end : pair) end &= 0xffffu;
        std::sort(wanted.begin(), wanted.end());
        auto built = kernel(edges, item.capacity, item.born, item.dead);
        for (auto& pair : built) for (auto& end : pair) end &= 0xffffu; // strips() tells the low half
        std::sort(built.begin(), built.end());
        LIBERAFX_CHECK(built == wanted);
        if (item.born == n && item.dead.empty()) LIBERAFX_CHECK(built.size() == edges.edges.size());
    }
    libera_ribbon_topology_destroy(handle);
}

// Particle Seed on a net: each link has a number of its own, the same on the CPU and the GPU, bit for bit.
static void ownNumbers()
{
    using math::random_rule::LiberaLinkRandom;
    LIBERAFX_CHECK(LiberaLinkRandom(.25f, .75f) == LiberaLinkRandom(.75f, .25f) && LiberaLinkRandom(.25f, .75f) != LiberaLinkRandom(.375f, .625f));
    LIBERAFX_CHECK(LiberaLinkRandom(0, 0) == 0); // points without random values
    const auto edges = edgesOf(surface(LIBERA_SHAPE_EVEN_SPHERE));
    const auto handle = topology();
    auto flat = std::vector<std::uint32_t>{};
    for (const auto& edge : edges.edges) flat.insert(flat.end(), edge.begin(), edge.end());
    LIBERAFX_CHECK(libera_ribbon_topology_set_surface(handle, flat.data(), static_cast<std::uint32_t>(edges.edges.size()), edges.points, 0) == LIBERA_OK);
    auto ids = std::vector<std::uint64_t>{};
    auto rows = std::vector<float>{};
    for (auto number = 0u; number < edges.points; ++number)
    {
        ids.push_back(twin(number, edges.points));
        rows.insert(rows.end(), {static_cast<float>(ids.back()), 0, 0, math::random_rule::LiberaParticleRandom(seedOf(ids.back()))});
    }
    LIBERAFX_CHECK(libera_ribbon_topology_set_values(handle, rows.data(), edges.points, 4) == LIBERA_OK);
    const auto pairs = strips(handle, ids);
    auto floats = std::uint32_t{};
    LIBERAFX_CHECK(libera_ribbon_topology_point_values(handle, nullptr, 0, &floats) == LIBERA_INSUFFICIENT_WORK && floats == pairs.size() * 8);
    auto values = std::vector<float>(floats);
    LIBERAFX_CHECK(libera_ribbon_topology_point_values(handle, values.data(), floats, &floats) == LIBERA_OK);
    auto cpu = std::map<Pair, float>{}, gpu = cpu;
    auto corner = std::map<std::uint64_t, std::set<float>>{};
    auto links = std::map<std::uint64_t, std::size_t>{};
    for (auto index = std::size_t{}; index < pairs.size(); ++index)
    {
        const auto* own = &values[index * 8];
        LIBERAFX_CHECK(own[3] == own[7] && own[0] == static_cast<float>(pairs[index][0]) && own[4] == static_cast<float>(pairs[index][1]));
        cpu.emplace(pairs[index], own[3]);
        for (const auto end : pairs[index])
        {
            corner[end].insert(own[3]);
            ++links[end];
        }
    }
    for (const auto& [end, numbers] : corner) LIBERAFX_CHECK(numbers.size() == links[end]); // no two links of a corner are alike
    kernel(edges, edges.points, edges.points, {}, &gpu);
    LIBERAFX_CHECK(gpu == cpu && cpu.size() == edges.edges.size());
    libera_ribbon_topology_destroy(handle);
}
}

int main()
{
    using namespace surface_edges_tests;
    for (const auto shape : {LIBERA_SHAPE_BOX, LIBERA_SHAPE_SPHERE, LIBERA_SHAPE_EVEN_SPHERE}) closedSurface(static_cast<std::uint32_t>(shape));
    for (const auto shape : {LIBERA_SHAPE_BOX, LIBERA_SHAPE_SPHERE}) merged(static_cast<std::uint32_t>(shape));
    rule();
    linesAndPoints();
    surface_edges_tests::gpu();
    ownNumbers();
    std::cout << "Surface Edges tests passed\n";
}
