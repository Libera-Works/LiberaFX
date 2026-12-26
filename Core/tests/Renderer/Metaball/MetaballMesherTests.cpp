#include "liberafx/engine/Renderer/LbMetaballMemory.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

#include "../../TestCheck.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

// The GPU surface vertex budget every engine sizes its buffers with.
static_assert(liberafx::metaball::GpuVertexBudget(8) == 49152u);
static_assert(liberafx::metaball::GpuVertexBudget(48) == 165888u);
static_assert(liberafx::metaball::GpuVertexBudget(96) == 663552u);
static_assert(liberafx::metaball::GpuVertexBudget(500) == 663552u);
static_assert(liberafx::metaball::GpuVertexBudget(1) == 49152u);

namespace {

void TestEmptyInput() {
    liberafx::metaball::Settings settings;
    auto mesh = liberafx::metaball::BuildMesh(nullptr, 0, settings);
    LIBERAFX_CHECK(mesh.vertices.empty());
    LIBERAFX_CHECK(mesh.indices.empty());
}

// Everything would lie inside a level of 0 or less: there is no surface then, not one along the edges of what was calculated.
void TestLevelNotAboveZero() {
    liberafx::metaball::Sphere sphere{{0.0f, 0.0f, 0.0f}, 0.5f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}};
    for (const float level : {0.0f, -0.0f, -0.5f, std::numeric_limits<float>::quiet_NaN()}) {
        const auto mesh = liberafx::metaball::BuildMesh(&sphere, 1, {level, 0.1f, 32});
        LIBERAFX_CHECK(mesh.vertices.empty() && mesh.indices.empty());
    }
}

void TestSingleSphereOutwardNormalsAndColor() {
    liberafx::metaball::Sphere sphere{
        {0.0f, 0.0f, 0.0f},
        0.5f,
        1.0f,
        {0.2f, 0.8f, 0.4f, 1.0f}
    };
    liberafx::metaball::Settings settings{0.5f, 0.1f, 32};
    auto mesh = liberafx::metaball::BuildMesh(&sphere, 1, settings);
    LIBERAFX_CHECK(!mesh.vertices.empty());
    LIBERAFX_CHECK(mesh.indices.size() > mesh.vertices.size() && mesh.indices.size() % 3 == 0); // shared vertices (#499)

    for (const auto& v : mesh.vertices) {
        const float dot = v.position[0] * v.normal[0] + v.position[1] * v.normal[1] + v.position[2] * v.normal[2];
        LIBERAFX_CHECK(dot > 0.0f);
        LIBERAFX_CHECK(std::abs(v.color[0] - 0.2f) < 0.02f);
        LIBERAFX_CHECK(std::abs(v.color[1] - 0.8f) < 0.02f);
        LIBERAFX_CHECK(std::abs(v.color[2] - 0.4f) < 0.02f);
    }
}

// #567: light above 1 and an alpha outside 0 to 1 stay as they are, also where two balls blend.
void TestColorsOutsideZeroToOne() {
    const liberafx::metaball::Sphere spheres[2]{
        {{-0.2f, 0.0f, 0.0f}, 0.5f, 1.0f, {4.0f, 0.5f, -1.0f, 1.5f}},
        {{0.2f, 0.0f, 0.0f}, 0.5f, 1.0f, {4.0f, 0.5f, -1.0f, -0.5f}}
    };
    float lowest = 1.0f, highest = 0.0f;
    const auto mesh = liberafx::metaball::BuildMesh(spheres, 2, {0.5f, 0.08f, 48});
    LIBERAFX_CHECK(!mesh.vertices.empty());
    for (const auto& v : mesh.vertices) {
        LIBERAFX_CHECK(std::abs(v.color[0] - 4.0f) < 0.001f && std::abs(v.color[1] - 0.5f) < 0.001f && std::abs(v.color[2] + 1.0f) < 0.001f);
        lowest = std::min(lowest, v.color[3]);
        highest = std::max(highest, v.color[3]);
    }
    LIBERAFX_CHECK(std::abs(lowest + 0.5f) < 0.001f && std::abs(highest - 1.5f) < 0.001f);
}

void TestTwoSpheresBlendColors() {
    liberafx::metaball::Sphere spheres[2]{
        {{-0.2f, 0.0f, 0.0f}, 0.5f, 1.0f, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.2f, 0.0f, 0.0f}, 0.5f, 1.0f, {0.0f, 0.0f, 1.0f, 1.0f}}
    };
    liberafx::metaball::Settings settings{0.5f, 0.08f, 48};
    auto mesh = liberafx::metaball::BuildMesh(spheres, 2, settings);
    LIBERAFX_CHECK(!mesh.vertices.empty());

    bool foundBlended = false;
    for (const auto& v : mesh.vertices) {
        if (std::abs(v.position[0]) < 0.1f && v.color[0] > 0.25f && v.color[2] > 0.25f) {
            foundBlended = true;
            break;
        }
    }
    LIBERAFX_CHECK(foundBlended);
}

void TestGridClamping() {
    liberafx::metaball::Sphere spheres[2]{
        // Radius 4: the clamped grid (16 cells over ~28 m) still samples each ball inside its iso surface.
        {{-10.0f, 0.0f, 0.0f}, 4.0f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{10.0f, 0.0f, 0.0f}, 4.0f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}}
    };
    liberafx::metaball::Settings settings{0.5f, 0.05f, 16};
    auto mesh = liberafx::metaball::BuildMesh(spheres, 2, settings);
    LIBERAFX_CHECK(!mesh.vertices.empty());
}

void TestNonFiniteSpheresAreSkipped() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    liberafx::metaball::Sphere valid{{0.0f, 0.0f, 0.0f}, 0.5f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}};
    liberafx::metaball::Settings settings{0.5f, 0.1f, 32};
    const auto reference = liberafx::metaball::BuildMesh(&valid, 1, settings);
    LIBERAFX_CHECK(!reference.vertices.empty());

    liberafx::metaball::Sphere spheres[7]{
        valid,
        {{nan, 0.0f, 0.0f}, 0.5f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{0.0f, inf, 0.0f}, 0.5f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{0.3f, 0.0f, 0.0f}, nan, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{0.3f, 0.0f, 0.0f}, inf, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{0.3f, 0.0f, 0.0f}, 0.5f, nan, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{0.3f, 0.0f, 0.0f}, 0.5f, inf, {nan, 1.0f, 1.0f, 1.0f}}
    };
    const auto mesh = liberafx::metaball::BuildMesh(spheres, 7, settings);
    LIBERAFX_CHECK(mesh.vertices.size() == reference.vertices.size());
    for (const auto& v : mesh.vertices) {
        for (int a = 0; a < 3; ++a) {
            LIBERAFX_CHECK(std::isfinite(v.position[a]));
            LIBERAFX_CHECK(std::isfinite(v.normal[a]));
        }
        for (int c = 0; c < 4; ++c) {
            LIBERAFX_CHECK(std::isfinite(v.color[c]));
        }
    }

    liberafx::metaball::Sphere onlyBad[2]{
        {{nan, nan, nan}, 0.5f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{0.0f, 0.0f, 0.0f}, inf, inf, {1.0f, 1.0f, 1.0f, 1.0f}}
    };
    LIBERAFX_CHECK(liberafx::metaball::BuildMesh(onlyBad, 2, settings).vertices.empty());
}

// #492: balls at rest keep their mesh; one changed bit of a ball, a setting or the place builds a new one.
void TestSurfaceMemory() {
    using namespace liberafx::metaball;
    std::vector<Sphere> balls(3);
    balls[1].position[0] = std::numeric_limits<float>::quiet_NaN();
    Settings settings{0.5f, 0.1f, 32};
    std::vector<double> place{1.0, 2.0, 3.0};
    SurfaceMemory memory;
    const auto must = [&] { return memory.mustBuild(balls.data(), balls.size(), settings, place.data(), place.size()); };
    LIBERAFX_CHECK(must());
    LIBERAFX_CHECK(must()); // not built: the host failed on the way
    memory.built();
    LIBERAFX_CHECK(!must() && !must());
    const auto rebuilds = [&](auto change) {
        change();
        LIBERAFX_CHECK(must());
        memory.built();
        LIBERAFX_CHECK(!must());
    };
    const auto next = [](float& value) { value = std::nextafter(value, 1.0e9f); };
    for (int lane = 0; lane < 3; ++lane) rebuilds([&] { next(balls[2].position[lane]); });
    rebuilds([&] { next(balls[0].radius); });
    rebuilds([&] { next(balls[2].weight); });
    for (int lane = 0; lane < 4; ++lane) rebuilds([&] { next(balls[2].color[lane]); });
    rebuilds([&] { next(settings.isoLevel); });
    rebuilds([&] { next(settings.voxelSize); });
    rebuilds([&] { ++settings.maxGridResolution; });
    rebuilds([&] { place[2] = std::nextafter(place[2], 9.0); });
    rebuilds([&] { place.clear(); });
    rebuilds([&] { balls.pop_back(); });
    rebuilds([&] { balls.clear(); });
    rebuilds([&] { balls.resize(2); });
}

// What the question costs when the balls move: `--memory-cost`, no part of the test.
void MeasureSurfaceMemory() {
    using namespace liberafx::metaball;
    for (const auto count : {30, 1000, 100000}) {
        std::vector<Sphere> balls(static_cast<std::size_t>(count));
        SurfaceMemory memory;
        const auto rounds = 20000000 / count;
        for (const auto which : {0, count - 1}) {
            auto builds = 0;
            const auto start = std::chrono::steady_clock::now();
            for (auto round = 0; round < rounds; ++round) {
                balls[static_cast<std::size_t>(which)].position[0] = static_cast<float>(round);
                builds += memory.mustBuild(balls.data(), balls.size(), Settings{}, nullptr, 0);
                memory.built();
            }
            const std::chrono::duration<double, std::micro> time = std::chrono::steady_clock::now() - start;
            std::printf("%d balls, ball %d moves: %.3f us an update (%d builds)\n", count, which, time.count() / rounds, builds);
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--memory-cost") == 0) {
        MeasureSurfaceMemory();
        return 0;
    }
    TestSurfaceMemory();
    TestEmptyInput();
    TestLevelNotAboveZero();
    TestSingleSphereOutwardNormalsAndColor();
    TestTwoSpheresBlendColors();
    TestColorsOutsideZeroToOne();
    TestGridClamping();
    TestNonFiniteSpheresAreSkipped();
    std::printf("MetaballMesherTests passed.\n");
    return 0;
}
