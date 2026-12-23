// #183 Sort Points (PointSet::sort) and the Point Order topology rule: the order and the strips a Point Set's points
// are joined in, on a procedural Disk (rings in angle order) and on hand-made points.
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/LiberaFX.h"
#include "../Procedural/ModelPacket.h"
#include "../TestCheck.h"
#include <cmath>
#include <cstdint>
#include <vector>

using namespace liberafx;
using namespace liberafx::point_set;

namespace point_set_sort_tests_detail {
constexpr auto kLbPi = 3.14159265358979323846;

auto position(const PointSet& set, std::uint32_t point, double* out) -> void
{
    LIBERAFX_CHECK(set.read(Location{0, Domain::Point, point, 0, 0}, static_cast<std::uint32_t>(Attribute::Position), out) == Result::Ok);
}

// The angle around +Y the way Sort Points measures it: from +Z towards +X.
auto angleY(const double* p) -> double
{
    auto angle = std::atan2(p[0], p[2]);
    return angle < 0 ? angle + 2 * kLbPi : angle;
}

// The points as Point Order reads them: id = strip << 32 | (index + 1).
auto snapshots(const PointSet& set) -> std::vector<LiberaCpuParticleSnapshot>
{
    auto out = std::vector<LiberaCpuParticleSnapshot>(set.count(Domain::Point));
    for (auto point = 0u; point < out.size(); ++point) {
        double p[4]{};
        position(set, point, p);
        auto& snapshot = out[point];
        snapshot.id = (std::uint64_t{set.strip(point)} << 32) | (point + 1);
        for (auto lane = 0; lane < 3; ++lane) snapshot.position[lane] = static_cast<float>(p[lane]);
        snapshot.color[0] = snapshot.color[1] = snapshot.color[2] = snapshot.color[3] = 1;
        snapshot.size[0] = snapshot.size[1] = 1;
    }
    return out;
}

// #192 places: what a Procedural Model copies its geometry to.
auto placesOfAMesh() -> void
{
    const auto box = model_packet::build(model_packet::steps(model_packet::simpleShape(LIBERA_SHAPE_BOX)));
    const auto& view = box.view();
    auto set = PointSet{};
    LIBERAFX_CHECK(set.configure(view) == Result::Ok);
    auto positions = std::vector<float>{}, normals = std::vector<float>{};
    LIBERAFX_CHECK(places(set, positions, normals) == Result::Ok && positions.size() == normals.size());
    LIBERAFX_CHECK(positions.size() / 3 < view.vertexCount); // the corners and edges are split between the faces
    for (auto i = std::size_t{}; i < positions.size(); i += 3)
    {
        auto length = 0.0f;
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto at = positions[i + axis], n = normals[i + axis];
            length += n * n;
            LIBERAFX_CHECK(std::abs(std::abs(at) - .5f) > 1e-5f ? std::abs(n) < 1e-5f : n * at > 0); // out of every face it is on
        }
        LIBERAFX_CHECK(std::abs(length - 1) < 1e-5f);
        for (auto other = i + 3; other < positions.size(); other += 3)
            LIBERAFX_CHECK(positions[i] != positions[other] || positions[i + 1] != positions[other + 1] || positions[i + 2] != positions[other + 2]);
    }
    // Points without faces stay as they are, also two at one place.
    auto loose = std::vector<LiberaProceduralModelVertex>(view.vertices, view.vertices + 2);
    loose[1] = loose[0];
    loose[1].normal[0] = loose[1].normal[1] = loose[1].normal[2] = 0;
    auto two = LiberaProceduralModelView{};
    two.vertices = loose.data();
    two.vertexCount = 2;
    LIBERAFX_CHECK(set.configure(two) == Result::Ok);
    LIBERAFX_CHECK(places(set, positions, normals) == Result::Ok && positions.size() == 6 && normals[4] == 1);
}

auto pointOrder(const std::vector<LiberaCpuParticleSnapshot>& points, std::vector<std::uint32_t>& starts,
    std::vector<std::uint32_t>* flags = nullptr, bool closed = false) -> std::vector<LiberaRibbonPoint>
{
    auto desc = LiberaRibbonTopologyDesc{};
    desc.rule = LIBERA_RIBBON_TOPOLOGY_POINT_ORDER;
    desc.closed = closed ? 1u : 0u;
    desc.maxParticles = 65536;
    desc.tailWidth = desc.tailAlpha = 1;
    desc.subdivisions = 1;
    auto topology = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, points.data(), static_cast<std::uint32_t>(points.size())) == LIBERA_OK);
    const LiberaRibbonPoint* strips = nullptr;
    const std::uint32_t* first = nullptr;
    auto pointCount = 0u, stripCount = 0u;
    LIBERAFX_CHECK(libera_ribbon_topology_strips(topology, &strips, &pointCount, &first, &stripCount) == LIBERA_OK);
    auto out = std::vector<LiberaRibbonPoint>(strips, strips + pointCount);
    starts.assign(first, first + stripCount);
    if (flags) {
        const std::uint32_t* stripFlags = nullptr;
        auto flagCount = 0u;
        LIBERAFX_CHECK(libera_ribbon_topology_strip_flags(topology, &stripFlags, &flagCount) == LIBERA_OK && flagCount == stripCount);
        flags->assign(stripFlags, stripFlags + flagCount);
    }
    libera_ribbon_topology_destroy(topology);
    return out;
}
} // namespace point_set_sort_tests_detail
using namespace point_set_sort_tests_detail;

int main()
{
    placesOfAMesh();
    // A procedural Disk (radius 1, 32 segments, 2 rings): its points come row by row from the centre out, each row in
    // angle order around Y with the seam point repeated at the end.
    auto descriptor = LiberaProceduralModelDescriptor{};
    descriptor.version = 1;
    descriptor.shape = LIBERA_SHAPE_DISK;
    descriptor.segmentsU = 32;
    descriptor.segmentsV = 2;
    descriptor.size[0] = descriptor.size[1] = descriptor.size[2] = 2;
    descriptor.sweepDegrees = 360;
    descriptor.turns = 1;
    auto disk = PointSet{};
    LIBERAFX_CHECK(disk.configure(model_packet::build(model_packet::steps(descriptor)).view()) == Result::Ok);
    LIBERAFX_CHECK(disk.count(Domain::Point) == 3 * 33);
    double p[4]{}, q[4]{};
    for (auto point = 1u; point < 33; ++point) {
        // The rim (row 2) runs from +X towards +Z: equal steps of the angle, radius 1.
        position(disk, 66 + point - 1, p);
        position(disk, 66 + point, q);
        LIBERAFX_CHECK(std::abs(std::hypot(q[0], q[2]) - 1) < 1e-5 && std::abs(q[1]) < 1e-6);
        auto step = std::atan2(q[2], q[0]) - std::atan2(p[2], p[0]);
        if (step <= -kLbPi) step += 2 * kLbPi; // atan2 wraps at pi
        LIBERAFX_CHECK(std::abs(step - 2 * kLbPi / 32) < 1e-4);
    }

    // Unsorted: one strip through every row; the centre's copies join once (a seam is not next to its twin here).
    auto starts = std::vector<std::uint32_t>{};
    auto joined = pointOrder(snapshots(disk), starts);
    LIBERAFX_CHECK(starts.size() == 1 && joined.size() == 1 + 33 + 33);

    // Angle around Y, a strip a ring (UV0.y rounded to 0.5): strip 0 the centre, 1 the middle ring, 2 the rim.
    auto order = SortOrder{};
    order.key = 2;
    order.axis = 1;
    order.strips = 2;
    order.stripAttribute = static_cast<std::uint32_t>(Attribute::UV0);
    order.stripLane = 1;
    order.stripStep = .5;
    auto sorted = disk;
    const auto revision = sorted.revision();
    LIBERAFX_CHECK(sorted.sort(order) == Result::Ok && sorted.revision() == revision + 1);
    LIBERAFX_CHECK(sorted.count(Domain::Point) == 99 && sorted.count(Domain::Primitive) == disk.count(Domain::Primitive));
    LIBERAFX_CHECK(sorted.strip(0) == 0 && sorted.strip(33) == 1 && sorted.strip(66) == 2 && sorted.strip(98) == 2);
    LIBERAFX_CHECK(sorted.strip(1000) == 0);
    for (auto point = 67u; point < 99; ++point) {
        position(sorted, point - 1, p);
        position(sorted, point, q);
        LIBERAFX_CHECK(std::abs(std::hypot(q[0], q[2]) - 1) < 1e-5);
        LIBERAFX_CHECK(angleY(q) >= angleY(p));
    }
    // The primitives follow their points: the surface is the same.
    LIBERAFX_CHECK(std::abs(sorted.area() - disk.area()) < 1e-12);
    auto location = Location{};
    LIBERAFX_CHECK(sorted.sample(0, Domain::Primitive, 5, .3, .2, .4, location) == Result::Ok);
    double moved[4]{}, original[4]{};
    LIBERAFX_CHECK(sorted.read(location, 0, moved) == Result::Ok && disk.read(location, 0, original) == Result::Ok);
    LIBERAFX_CHECK(std::abs(moved[0] - original[0]) < 1e-6 && std::abs(moved[2] - original[2]) < 1e-6);
    // Point Order: the centre collapses to one point (no strip), the rings close their seam once.
    joined = pointOrder(snapshots(sorted), starts);
    LIBERAFX_CHECK(starts.size() == 2 && starts[0] == 0 && starts[1] == 32 && joined.size() == 64);
    // Closed (the rings sample): both rims are rings of 32 points.
    auto flags = std::vector<std::uint32_t>{};
    joined = pointOrder(snapshots(sorted), starts, &flags, true);
    LIBERAFX_CHECK(starts.size() == 2 && joined.size() == 64 && flags[0] == LIBERA_RIBBON_STRIP_CLOSED &&
        flags[1] == LIBERA_RIBBON_STRIP_CLOSED);
    for (auto index = 1u; index < 32; ++index) {
        const double a[3] = {joined[32 + index - 1].x, 0, joined[32 + index - 1].z};
        const double b[3] = {joined[32 + index].x, 0, joined[32 + index].z};
        LIBERAFX_CHECK(angleY(b) > angleY(a) && std::abs(std::hypot(b[0], b[2]) - 1) < 1e-5);
    }

    // Descending distance from the centre in 3 equal parts: the rim first.
    order = SortOrder{};
    order.key = 3;
    order.descending = true;
    order.strips = 1;
    order.parts = 3;
    sorted = disk;
    LIBERAFX_CHECK(sorted.sort(order) == Result::Ok);
    position(sorted, 0, p);
    position(sorted, 98, q);
    LIBERAFX_CHECK(std::abs(std::hypot(p[0], p[2]) - 1) < 1e-5 && std::hypot(q[0], q[2]) < 1e-6);
    LIBERAFX_CHECK(sorted.strip(0) == 0 && sorted.strip(32) == 0 && sorted.strip(33) == 1 && sorted.strip(98) == 2);

    // Along X, by an attribute (UV0.x), and keeping the order with equal parts.
    auto points = std::vector<LiberaProceduralModelVertex>(4);
    const float xs[] = {3, 1, 2, 1};
    for (auto index = 0u; index < 4; ++index) {
        points[index].position[0] = xs[index];
        points[index].uv[0] = static_cast<float>(4 - index);
        points[index].color[3] = 1;
    }
    auto cloud = LiberaProceduralModelView{};
    cloud.vertices = points.data();
    cloud.vertexCount = 4;
    auto line = PointSet{};
    LIBERAFX_CHECK(line.configure(cloud) == Result::Ok);
    order = SortOrder{};
    order.key = 1;
    order.axis = 0;
    sorted = line;
    LIBERAFX_CHECK(sorted.sort(order) == Result::Ok);
    // Ties keep their order: the x = 1 points stay 1 then 3 (UV0.x 3 then 1).
    double uv[4]{};
    const double expected[][2] = {{1, 3}, {1, 1}, {2, 2}, {3, 4}};
    for (auto index = 0u; index < 4; ++index) {
        position(sorted, index, p);
        LIBERAFX_CHECK(sorted.read(Location{0, Domain::Point, index, 0, 0}, static_cast<std::uint32_t>(Attribute::UV0), uv) == Result::Ok);
        LIBERAFX_CHECK(p[0] == expected[index][0] && uv[0] == expected[index][1]);
    }
    order.key = 4;
    order.attribute = static_cast<std::uint32_t>(Attribute::UV0);
    order.lane = 0;
    sorted = line;
    LIBERAFX_CHECK(sorted.sort(order) == Result::Ok);
    position(sorted, 0, p);
    LIBERAFX_CHECK(p[0] == 1); // UV0.x 1 first
    order = SortOrder{};
    order.strips = 1;
    order.parts = 2;
    sorted = line;
    LIBERAFX_CHECK(sorted.sort(order) == Result::Ok);
    position(sorted, 0, p);
    LIBERAFX_CHECK(p[0] == 3 && sorted.strip(1) == 0 && sorted.strip(2) == 1);
    LIBERAFX_CHECK(pointOrder(snapshots(sorted), starts).size() == 4 && starts.size() == 2);

    // #116 the one table of strips: more parts than points leaves empty strips; a set can also be given its strips.
    order.parts = 6;
    sorted = line;
    LIBERAFX_CHECK(sorted.sort(order) == Result::Ok && sorted.stripCount() == 6);
    LIBERAFX_CHECK((sorted.strips()->first == std::vector<std::uint32_t>{0, 1, 2, 2, 3, 4, 4}));
    LIBERAFX_CHECK(sorted.strip(1) == 1 && sorted.strip(2) == 3 && sorted.strip(3) == 4);
    auto given = line;
    LIBERAFX_CHECK(given.stripCount() == 1 && given.setStrips(Strips{{0, 0, 3, 4}, {0, 1, 0}}) == Result::Ok);
    LIBERAFX_CHECK(given.stripCount() == 3 && given.strip(0) == 1 && given.strip(3) == 2 && !given.shares(line));
    for (const auto& wrong : {Strips{}, Strips{{0, 3}, {0}}, Strips{{1, 4}, {0}}, Strips{{0, 3, 2, 4}, {0, 0, 0}}, Strips{{0, 4}, {0, 0}}})
        LIBERAFX_CHECK(given.setStrips(wrong) == Result::InvalidArgument && given.stripCount() == 3);

    // Refused: bad settings, and curves (already in order along the curve).
    order = SortOrder{};
    order.key = 5;
    LIBERAFX_CHECK(sorted.sort(order) == Result::InvalidArgument);
    order = SortOrder{};
    order.strips = 1;
    order.parts = 0;
    LIBERAFX_CHECK(sorted.sort(order) == Result::InvalidArgument);
    order = SortOrder{};
    order.strips = 2;
    order.stripStep = 0;
    LIBERAFX_CHECK(sorted.sort(order) == Result::InvalidArgument);
    order = SortOrder{};
    order.key = 4;
    order.attribute = static_cast<std::uint32_t>(Attribute::UV0);
    order.lane = 2;
    LIBERAFX_CHECK(sorted.sort(order) == Result::InvalidArgument);
    CurveKnot knots[2]{};
    knots[1].position[0] = 1;
    for (auto& knot : knots) knot.scale[0] = knot.scale[1] = knot.scale[2] = 1;
    auto curve = PointSet{};
    LIBERAFX_CHECK(curve.configureCurve(knots, 2, CurveType::CatmullRom, false) == Result::Ok);
    LIBERAFX_CHECK(curve.sort(SortOrder{}) == Result::InvalidArgument);

    // Point Order of particles (ids below 2^32): one strip in id (birth) order.
    auto particles = std::vector<LiberaCpuParticleSnapshot>(3);
    for (auto index = 0u; index < 3; ++index) {
        particles[index].id = 10 - index;
        particles[index].position[0] = static_cast<float>(index);
        particles[index].size[0] = particles[index].size[1] = 1;
        particles[index].color[3] = 1;
    }
    joined = pointOrder(particles, starts);
    LIBERAFX_CHECK(starts.size() == 1 && joined.size() == 3 && joined[0].x == 2 && joined[2].x == 0);
    // Closed: every strip is a ring (#186's strip flag); a last point at the first one's place is the seam and goes,
    // and a strip of two points stays open.
    auto ring = std::vector<LiberaCpuParticleSnapshot>(6);
    const float ringX[] = {1, 0, -1, 1, 4, 5};
    const float ringZ[] = {0, 1, 0, 0, 0, 0};
    for (auto index = 0u; index < 6; ++index) {
        ring[index].id = (static_cast<std::uint64_t>(index < 4 ? 0 : 1) << 32) | (index + 1);
        ring[index].position[0] = ringX[index];
        ring[index].position[2] = ringZ[index];
        ring[index].size[0] = ring[index].size[1] = 1;
        ring[index].color[3] = 1;
    }
    joined = pointOrder(ring, starts, &flags, true);
    LIBERAFX_CHECK(starts.size() == 2 && starts[1] == 3 && joined.size() == 5);
    LIBERAFX_CHECK(flags[0] == LIBERA_RIBBON_STRIP_CLOSED && flags[1] == 0);
    joined = pointOrder(ring, starts, &flags, false);
    LIBERAFX_CHECK(starts.size() == 2 && starts[1] == 4 && joined.size() == 6 && flags[0] == 0 && flags[1] == 0);

    // A Point Order desc takes no Chain or Trail settings, and Closed is Point Order's alone.
    auto desc = LiberaRibbonTopologyDesc{};
    desc.rule = LIBERA_RIBBON_TOPOLOGY_POINT_ORDER;
    desc.maxParticles = 4;
    desc.tailWidth = desc.tailAlpha = 1;
    desc.subdivisions = 1;
    desc.maxSegment = 1;
    auto topology = LiberaRibbonTopologyHandle{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT && !topology);
    desc.maxSegment = 0;
    desc.closed = 2;
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT && !topology);
    desc.closed = 1;
    desc.rule = LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL;
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_INVALID_ARGUMENT && !topology);
    return 0;
}
