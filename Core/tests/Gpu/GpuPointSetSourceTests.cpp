#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "../TestCheck.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

// #140 (docs/design/gpu-point-set-sources.md): CPU and GPU sources give the same Point Set for the same particles and
// the same strips. The GPU side is the C++ reference of the shader modules (publishParticles / publishTopology).
using namespace liberafx;
using namespace liberafx::gpu_point_set;

namespace gpu_point_set_source_tests_detail {
auto near(double a, double b) -> bool { return std::fabs(a - b) <= 1e-5 * std::max(1.0, std::fabs(a)); }

auto real(std::uint32_t word) -> float {
    float value;
    std::memcpy(&value, &word, 4);
    return value;
}

// Every point's six built-in columns of `a` equal the vertex list `b` (within float rounding), and the primitives.
void same(const point_set::PointSet& a, const std::vector<LiberaProceduralModelVertex>& b, const std::vector<std::uint32_t>& indices) {
    LIBERAFX_CHECK(a.count(point_set::Domain::Point) == b.size());
    LIBERAFX_CHECK(a.count(point_set::Domain::Primitive) == indices.size() / 3);
    for (auto index = 0u; index < b.size(); ++index) {
        const float* expected[] = {b[index].position, b[index].normal, b[index].tangent, b[index].uv, b[index].uv2, b[index].color};
        for (auto column = 0u; column < 6; ++column) {
            double lanes[4] = {};
            LIBERAFX_CHECK(a.read(point_set::Location{0, point_set::Domain::Point, index}, column, lanes) == Result::Ok);
            for (auto lane = 0u; lane < a.width(column); ++lane) {
                if (!near(lanes[lane], expected[column][lane]))
                    std::printf("point %u column %u lane %u: %g vs %g\n", index, column, lane, lanes[lane], expected[column][lane]);
                LIBERAFX_CHECK(near(lanes[lane], expected[column][lane]));
            }
        }
    }
    for (auto primitive = 0u; primitive < indices.size() / 3; ++primitive) {
        std::uint32_t corners[3];
        LIBERAFX_CHECK(a.corners(primitive, corners));
        for (auto k = 0; k < 3; ++k) LIBERAFX_CHECK(corners[k] == indices[3 * primitive + k]);
    }
}

struct Particle { std::uint32_t words[liberafx::gpu::kLbGpuFullParticleBytes / 4]; };

auto gpuParticle(float x, float y, float z, std::uint32_t seed, bool alive) -> Particle {
    auto values = liberafx::gpu::LbGpuParticleValues{{x, y, z}, {0.5f, -1.0f, 2.0f}, {0.1f * seed, 0.2f, 0.3f, 1.0f}, {0.05f, 0.07f}};
    values.age = 0.25f * seed;
    values.lifetime = 2.0f + seed;
    values.seed = seed * 7919u + 3u;
    values.alive = alive;
    if (seed == 4) values.velocity[0] = values.velocity[1] = values.velocity[2] = 0; // at rest: Normal +Y
    if (seed == 6) values.color[2] = std::numeric_limits<float>::quiet_NaN();
    auto p = Particle{};
    liberafx::gpu::writeGpuParticle(&p, 0, values);
    return p;
}

// The event copy of a particle (LiberaEventCopy).
auto eventCopy(const Particle& particle) -> Particle {
    auto values = liberafx::gpu::readGpuParticle(&particle, 0);
    values.age = values.lifetime > 0 ? values.age / values.lifetime : 0.0f;
    values.lifetime = 1;
    auto copy = Particle{};
    liberafx::gpu::writeGpuParticle(&copy, 0, values);
    return copy;
}
} // namespace gpu_point_set_source_tests_detail
using namespace gpu_point_set_source_tests_detail;

int main() {
    // The random value (#213): the particle's Seed through the shared rule (kLbRandomParticleSample), CPU and GPU alike.
    LIBERAFX_CHECK(particleRandom(16331616) == 13180655.0f / 16777216.0f && particleRandom(1) >= 0 && particleRandom(1) < 1);
    LIBERAFX_CHECK(regionWords(10, 0) == 8 + 180 && regionWords(4, 3) == 8 + 72 + 12 && chunks(65) == 2 && scratchWords(64, 0) == 6);

    // Particles: slots 0..9, three dead and one with a non-finite colour; the live ones in slot order.
    std::vector<Particle> slots;
    for (auto slot = 0u; slot < 10; ++slot) slots.push_back(gpuParticle(1.0f + slot, -2.0f * slot, 0.5f, slot, slot % 4 != 1));
    std::vector<LiberaProceduralModelVertex> expected;
    for (auto slot = std::size_t{0}; slot < slots.size(); ++slot) {
        const auto p = liberafx::gpu::readGpuParticle(slots.data(), slot);
        if (!p.alive) continue;
        const double position[3] = {p.position[0], p.position[1], p.position[2]};
        const double velocity[3] = {p.velocity[0], p.velocity[1], p.velocity[2]};
        const double size[2] = {p.size[0], p.size[1]};
        const double color[4] = {p.color[0], p.color[1], p.color[2], p.color[3]};
        auto vertex = LiberaProceduralModelVertex{};
        // The CPU capture's conversion (capturePointSetParticles) with the GPU particle's key.
        if (particleVertex(position, velocity, p.age, p.lifetime, p.seed, size, color, vertex))
            expected.push_back(vertex);
    }
    LIBERAFX_CHECK(expected.size() == 6);
    LIBERAFX_CHECK(expected[3].normal[1] == 1.0f && expected[3].normal[0] == 0.0f); // slot 4 rests
    std::vector<std::uint32_t> region;
    publishParticles(slots.data(), static_cast<std::uint32_t>(slots.size()), 16, region);
    LIBERAFX_CHECK(region.size() == regionWords(16, 0) && region[0] == 6 && region[1] == 0 && region[3] == 16 && region[5] == kLbKindParticles);
    auto set = point_set::PointSet{};
    LIBERAFX_CHECK(decode(region.data(), region.size(), 16, 0, kLbKindParticles, set) == Result::Ok);
    same(set, expected, {});
    // #225: the same particles without the row of Velocity and Rotation, and without that of Color: what nobody stored has its default.
    {
        const auto layout = liberafx::gpu::gpuParticleLayout(0);
        auto rows = std::vector<std::uint8_t>(slots.size() * liberafx::gpu::gpuParticleBytes(layout));
        for (auto slot = std::size_t{}; slot < slots.size(); ++slot)
            liberafx::gpu::writeGpuParticle(rows.data(), slot, liberafx::gpu::readGpuParticle(slots.data(), slot), layout);
        auto fewer = std::vector<std::uint32_t>{};
        publishParticles(rows.data(), 10, 16, fewer, 0, layout);
        LIBERAFX_CHECK(rows.size() == 320 && fewer[0] == 7); // slot 6 too: its Color is not stored
        auto small = point_set::PointSet{};
        LIBERAFX_CHECK(decode(fewer.data(), fewer.size(), 16, 0, kLbKindParticles, small) == Result::Ok);
        double lanes[4] = {};
        LIBERAFX_CHECK(small.read({0, point_set::Domain::Point, 0}, 1, lanes) == Result::Ok && lanes[0] == 0 && lanes[1] == 1 && lanes[2] == 0);
        LIBERAFX_CHECK(small.read({0, point_set::Domain::Point, 0}, 5, lanes) == Result::Ok && lanes[0] == 1 && lanes[3] == 1);
    }
    std::printf("CPU capture and GPU publish agree on %zu particles.\n", expected.size());

    // Truncation: a region of 4 keeps the first 4 live slots.
    publishParticles(slots.data(), static_cast<std::uint32_t>(slots.size()), 4, region);
    LIBERAFX_CHECK(region[0] == 4 && decode(region.data(), region.size(), 4, 0, kLbKindParticles, set) == Result::Ok);
    same(set, std::vector<LiberaProceduralModelVertex>(expected.begin(), expected.begin() + 4), {});

    // #175 Event Points: 2 x 5 copies (Emit Event copies 0..4, deaths 5..9) of the same particles; the kinds pick halves.
    auto events = std::vector<Particle>{};
    for (const auto& slot : slots) events.push_back(eventCopy(slot));
    publishParticles(events.data(), 10, 16, region, 1u); // deaths: copies 5..9 that are set and finite (7, 8)
    LIBERAFX_CHECK(region[0] == 2 && decode(region.data(), region.size(), 16, 0, kLbKindParticles, set) == Result::Ok);
    same(set, std::vector<LiberaProceduralModelVertex>(expected.begin() + 4, expected.end()), {});
    publishParticles(events.data(), 10, 16, region, 2u); // Emit Event: copies 0..4 (0, 2, 3, 4)
    LIBERAFX_CHECK(region[0] == 4 && decode(region.data(), region.size(), 16, 0, kLbKindParticles, set) == Result::Ok);
    same(set, std::vector<LiberaProceduralModelVertex>(expected.begin(), expected.begin() + 4), {});
    publishParticles(events.data(), 10, 16, region, 3u); // both, Emit Events first
    LIBERAFX_CHECK(region[0] == 6);

    // #347 stored values: the same points, with the user column Velocity behind them.
    LIBERAFX_CHECK(publishCopies(kLbPublishVelocity) == 1 && publishCopies(kLbPublishVelocity | 3u) == 2 && publishColumns(kLbPublishVelocity) == 1 &&
        publishColumns(3) == 0 && publishColumns(kLbEventLinks) == 2 && eventKinds(kLbPublishVelocity | 2u) == 2);
    for (const auto kinds : {0u, 2u}) {
        publishParticles(kinds != 0 ? events.data() : slots.data(), 10, 16, region, kinds | kLbPublishVelocity);
        LIBERAFX_CHECK(region.size() == regionWords(16, 0, 1) && region[5] == kLbKindValues);
        const auto velocityColumn = 2u;
        LIBERAFX_CHECK(decode(region.data(), region.size(), 16, 0, kLbKindValues, set, &velocityColumn) == Result::Ok);
        same(set, std::vector<LiberaProceduralModelVertex>(expected.begin(), kinds == 0 ? expected.end() : expected.begin() + 4), {});
        const auto& column = set.userColumns()->at(velocityColumn);
        auto point = std::size_t{};
        for (auto slot = std::size_t{}; slot < 10 && point < region[0]; ++slot) {
            const auto p = liberafx::gpu::readGpuParticle(slots.data(), slot);
            const double position[3] = {p.position[0], p.position[1], p.position[2]}, velocity[3] = {p.velocity[0], p.velocity[1], p.velocity[2]};
            const double size[2] = {p.size[0], p.size[1]}, color[4] = {p.color[0], p.color[1], p.color[2], p.color[3]};
            auto vertex = LiberaProceduralModelVertex{};
            if (!p.alive || !particleVertex(position, velocity, p.age, p.lifetime, p.seed, size, color, vertex)) continue;
            for (auto lane = std::size_t{}; lane < 3; ++lane) LIBERAFX_CHECK(column[point * 4 + lane] == p.velocity[lane]);
            LIBERAFX_CHECK(column[point * 4 + 3] == 0);
            ++point;
        }
        LIBERAFX_CHECK(point == region[0]);
        LIBERAFX_CHECK(decode(region.data(), region.size(), 16, 0, kLbKindValues, set) == Result::InvalidArgument); // no column named
        LIBERAFX_CHECK(decode(region.data(), region.size(), 16, 0, kLbKindParticles, set) == Result::InvalidArgument);
    }

    // #347 names: a copy is in each set of one of its names, and in a set of any; the deaths have none.
    {
        auto named = std::vector<Particle>(8); // capacity 4: Emit Events 0..3, deaths 4..7
        const std::uint32_t masks[] = {1, 2, 3, 0, 1};
        for (auto slot = 0u; slot < 5; ++slot) {
            named[slot] = slots[0];
            liberafx::gpu::setGpuEventNames(named.data(), slot, masks[slot]);
            LIBERAFX_CHECK(liberafx::gpu::gpuEventNames(named.data(), slot) == masks[slot]);
        }
        const auto count = [&](std::uint32_t events) { publishParticles(named.data(), 8, 16, region, events); return region[0]; };
        LIBERAFX_CHECK(count(2) == 3 && count(2 | 1u << kLbPublishNames) == 2 && count(2 | 2u << kLbPublishNames) == 2 &&
            count(2 | 4u << kLbPublishNames) == 0 && count(3 | 4u << kLbPublishNames) == 1 && count(3 | 1u << kLbPublishNames) == 3);
    }

    // #193 broken links: ten copies a particle, the last eight its links; 4 words a point more for PointA and for PointB.
    // The copy carries the link as GpuConstraint writes it: middle, direction, stretch (Age), rest length (Size.x), ends.
    LIBERAFX_CHECK(publishCopies(0) == 1 && publishCopies(3) == 2 && publishCopies(4) == 10 && regionWords(10, 0, 2) == 8 + 260);
    auto copies = std::vector<Particle>(20); // capacity 2: 0..3 particle events, 4..19 links
    copies[1] = copies[3] = slots[0];
    const auto link = [](float x, float stretch, float rest, float a, float b) {
        auto values = liberafx::gpu::LbGpuParticleValues{{x, 1, 2}, {0, 0, -1}, {0.5f, 0.25f, 0, 1}, {rest, 0}};
        values.age = stretch;
        values.lifetime = a;
        values.rotation = b;
        values.seed = 77;
        values.alive = true;
        auto p = Particle{};
        liberafx::gpu::writeGpuParticle(&p, 0, values);
        return p;
    };
    copies[4] = link(3, 0.75f, 0.2f, 1, 2);
    copies[13] = link(4, 1.5f, 0.3f, 2, 900000);
    publishParticles(copies.data(), 20, 16, region, kLbEventLinks);
    LIBERAFX_CHECK(region.size() == regionWords(16, 0, 2) && region[0] == 2 && region[1] == 0 && region[5] == kLbKindLinks);
    const std::uint32_t ends[2] = {3, 1};
    LIBERAFX_CHECK(decode(region.data(), region.size(), 16, 0, kLbKindLinks, set, ends) == Result::Ok);
    const float expectedLinks[2][3] = {{3, 0.75f, 0.2f}, {4, 1.5f, 0.3f}};
    const float expectedEnds[2][2] = {{1, 2}, {2, 900000}};
    for (auto index = 0u; index < 2; ++index) {
        const auto at = point_set::Location{0, point_set::Domain::Point, index};
        double lanes[4] = {};
        LIBERAFX_CHECK(set.read(at, 0, lanes) == Result::Ok && lanes[0] == expectedLinks[index][0] && lanes[1] == 1 && lanes[2] == 2);
        LIBERAFX_CHECK(set.read(at, 1, lanes) == Result::Ok && lanes[0] == 0 && lanes[1] == 0 && lanes[2] == -1);
        LIBERAFX_CHECK(set.read(at, 3, lanes) == Result::Ok && near(lanes[0], expectedLinks[index][1]) && near(lanes[1], particleRandom(77)));
        LIBERAFX_CHECK(set.read(at, 4, lanes) == Result::Ok && near(lanes[0], expectedLinks[index][2]) && lanes[1] == 0);
        const auto& columns = *set.userColumns();
        LIBERAFX_CHECK(columns[3][index * 4] == expectedEnds[index][0] && columns[1][index * 4] == expectedEnds[index][1]);
    }
    LIBERAFX_CHECK(decode(region.data(), region.size(), 16, 0, kLbKindLinks, set) == Result::InvalidArgument); // no columns named
    LIBERAFX_CHECK(decode(region.data(), region.size(), 16, 0, kLbKindParticles, set) == Result::InvalidArgument);
    publishParticles(copies.data(), 20, 1, region, kLbEventLinks);
    LIBERAFX_CHECK(region[0] == 1 && decode(region.data(), region.size(), 1, 0, kLbKindLinks, set, ends) == Result::Ok);
    publishParticles(events.data(), 10, 16, region, 3u);

    // Decode rejects regions that do not match the package or are damaged.
    LIBERAFX_CHECK(decode(region.data(), region.size(), 5, 0, kLbKindParticles, set) == Result::InvalidArgument);
    LIBERAFX_CHECK(decode(region.data(), region.size(), 4, 0, kLbKindTopology, set) == Result::InvalidArgument);
    auto damaged = region;
    damaged[0] = 5;
    LIBERAFX_CHECK(decode(damaged.data(), damaged.size(), 4, 0, kLbKindParticles, set) == Result::InvalidArgument);
    damaged = region;
    damaged[kLbRegionHeaderWords] = 0x7fc00000u; // NaN position
    LIBERAFX_CHECK(decode(damaged.data(), damaged.size(), 4, 0, kLbKindParticles, set) == Result::InvalidArgument);
    LIBERAFX_CHECK(decode(nullptr, 0, 4, 0, kLbKindParticles, set) == Result::InvalidArgument);

    // Topology: two strips (3 points, 2 points) as the CPU rule builds them, and the same strips as GpuTopology writes
    // them (first / last per point, one segment per link, a dropped segment in between).
    const LiberaRibbonPoint ribbon[5] = {
        {0, 0, 0, 0.5f, 1, 0, 0, 1}, {1, 0, 0, 0.4f, 0, 1, 0, 1}, {1, 2, 0, 0.3f, 0, 0, 1, 1},
        {5, 5, 5, 0.2f, 1, 1, 0, 1}, {5, 5, 8, 0.1f, 0, 1, 1, 1}};
    const std::uint32_t starts[2] = {0, 3};
    std::vector<LiberaProceduralModelVertex> lines;
    std::vector<std::uint32_t> corners;
    LIBERAFX_CHECK(topologyLines(ribbon, 5, starts, 2, lines, corners) == Result::Ok);
    LIBERAFX_CHECK(lines.size() == 5 && corners.size() == 9);
    std::vector<TopologyPoint> built(8);
    for (auto index = 0u; index < 5; ++index) {
        const auto& p = ribbon[index];
        const std::uint32_t first = index < 3 ? 0 : 3, last = index < 3 ? 2 : 4;
        built[index] = TopologyPoint{{p.x, p.y, p.z, p.width}, {p.r, p.g, p.b, p.a}, {0, 0, 0, 0}};
        std::memcpy(&built[index].extra[2], &first, 4);
        std::memcpy(&built[index].extra[3], &last, 4);
    }
    const std::uint32_t segments[8] = {0, 1, kLbDroppedSegment | 2, 3, 4, 7, 0, 0};
    publishTopology(built.data(), 5, segments, 4, 8, 8, 8, region);
    LIBERAFX_CHECK(region.size() == regionWords(8, 8) && region[0] == 5 && region[1] == 3 && region[4] == 8 && region[5] == kLbKindTopology);
    LIBERAFX_CHECK(near(real(region[2]), 1 + 2 + 3)); // total length of the kept segments
    LIBERAFX_CHECK(decode(region.data(), region.size(), 8, 8, kLbKindTopology, set) == Result::Ok && set.lines());
    same(set, lines, corners);
    LIBERAFX_CHECK(std::fabs(set.area() - 6) < 1e-6);
    std::printf("CPU and GPU Topology Points agree on 2 strips and 3 segments.\n");

    // Limits: a region of 3 points keeps the first strip; segments past the kept points are dropped.
    publishTopology(built.data(), 5, segments, 4, 8, 3, 1, region);
    LIBERAFX_CHECK(region[0] == 3 && region[1] == 1 && near(real(region[2]), 1));
    LIBERAFX_CHECK(decode(region.data(), region.size(), 3, 1, kLbKindTopology, set) == Result::Ok && set.count(point_set::Domain::Primitive) == 1);

    // The GPU block: a reserved set points into a zeroed region after everything else; the tail marks it.
    auto mesh = point_set::PointSet{};
    std::vector<LiberaProceduralModelVertex> three(3);
    three[1].position[0] = 1;
    three[2].position[2] = 1;
    const std::uint32_t triangle[3] = {0, 1, 2};
    auto view = LiberaProceduralModelView{};
    view.vertices = three.data();
    view.vertexCount = 3;
    view.indices = triangle;
    view.indexCount = 3;
    LIBERAFX_CHECK(mesh.configure(view) == Result::Ok);
    const point_set::PointSet* sets[] = {&mesh, nullptr, &set};
    point_set::GpuReservation reservations[3] = {};
    reservations[2] = point_set::GpuReservation{true, true, 3, 1};
    std::vector<std::uint32_t> words(32, 0u);
    auto tail = std::uint32_t{};
    const auto block = point_set::packGpu(sets, 3, words, reservations, &tail);
    LIBERAFX_CHECK(block == 32 && words[block] == 3 && tail > block && words.size() == tail + regionWords(3, 1));
    const auto header = block + 1 + 2 * point_set::kLbGpuSetWords;
    LIBERAFX_CHECK(words[header] == 0 && words[header + 1] == 0 && words[header + 10] == 0);
    LIBERAFX_CHECK((words[header + 11] & point_set::kLbGpuPublishedFlag) != 0 && (words[header + 11] & 1u) != 0);
    LIBERAFX_CHECK(block + words[header + 2] == tail + kLbRegionHeaderWords && words[tail + 3] == 3 && words[tail + 4] == 1);
    LIBERAFX_CHECK(words[header + 8] == words[header + 2] + kLbPointWords * 3 && words[header + 9] == words[header + 8] + 3);
    // Copying a published region over the reservation (what GpuPointSetInstall does) reads as the set.
    std::copy(region.begin(), region.end(), words.begin() + tail);
    for (auto column = 0u; column < 3; ++column) LIBERAFX_CHECK(words[block + words[header + 2] + column] == region[kLbRegionHeaderWords + column]);
    // #347 a reserved set with stored values: its table of user columns points behind the points.
    auto stored = point_set::GpuReservation{true, false, 3, 0};
    stored.userColumns = 1;
    stored.columns[0] = 5;
    const point_set::PointSet* one[] = {nullptr};
    words.clear();
    LIBERAFX_CHECK(point_set::packGpu(one, 1, words, &stored, &tail) == 0 && words.size() == tail + regionWords(3, 0, 1) && words[tail + 5] == kLbKindValues);
    LIBERAFX_CHECK(words[words[1 + 24]] == 6 && words[words[1 + 24] + 6] == tail + kLbRegionHeaderWords + kLbPointWords * 3 && words[words[1 + 24] + 5] == 0);
    stored.columns[0] = 40; // #356: past 16
    words.clear();
    LIBERAFX_CHECK(point_set::packGpu(one, 1, words, &stored, &tail) == 0 && words.size() == tail + regionWords(3, 0, 1) && words[words[1 + 24]] == 41 &&
        words[words[1 + 24] + 41] == tail + kLbRegionHeaderWords + kLbPointWords * 3);
    std::printf("GPU point set source tests passed.\n");
    return 0;
}
