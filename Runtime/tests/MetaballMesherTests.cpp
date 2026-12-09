#ifdef NDEBUG
#undef NDEBUG
#endif
#include "liberafx/LbMetaballMesher.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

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
    assert(mesh.vertices.empty());
    assert(mesh.indices.empty());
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
    assert(!mesh.vertices.empty());
    assert(mesh.indices.size() == mesh.vertices.size());

    for (const auto& v : mesh.vertices) {
        const float dot = v.position[0] * v.normal[0] + v.position[1] * v.normal[1] + v.position[2] * v.normal[2];
        assert(dot > 0.0f);
        assert(std::abs(v.color[0] - 0.2f) < 0.02f);
        assert(std::abs(v.color[1] - 0.8f) < 0.02f);
        assert(std::abs(v.color[2] - 0.4f) < 0.02f);
    }
}

void TestTwoSpheresBlendColors() {
    liberafx::metaball::Sphere spheres[2]{
        {{-0.2f, 0.0f, 0.0f}, 0.5f, 1.0f, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.2f, 0.0f, 0.0f}, 0.5f, 1.0f, {0.0f, 0.0f, 1.0f, 1.0f}}
    };
    liberafx::metaball::Settings settings{0.5f, 0.08f, 48};
    auto mesh = liberafx::metaball::BuildMesh(spheres, 2, settings);
    assert(!mesh.vertices.empty());

    bool foundBlended = false;
    for (const auto& v : mesh.vertices) {
        if (std::abs(v.position[0]) < 0.1f && v.color[0] > 0.25f && v.color[2] > 0.25f) {
            foundBlended = true;
            break;
        }
    }
    assert(foundBlended);
}

void TestGridClamping() {
    liberafx::metaball::Sphere spheres[2]{
        // Radius 4: the clamped grid (16 cells over ~28 m) still samples each ball inside its iso surface.
        {{-10.0f, 0.0f, 0.0f}, 4.0f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{10.0f, 0.0f, 0.0f}, 4.0f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}}
    };
    liberafx::metaball::Settings settings{0.5f, 0.05f, 16};
    auto mesh = liberafx::metaball::BuildMesh(spheres, 2, settings);
    assert(!mesh.vertices.empty());
}

void TestNonFiniteSpheresAreSkipped() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    liberafx::metaball::Sphere valid{{0.0f, 0.0f, 0.0f}, 0.5f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}};
    liberafx::metaball::Settings settings{0.5f, 0.1f, 32};
    const auto reference = liberafx::metaball::BuildMesh(&valid, 1, settings);
    assert(!reference.vertices.empty());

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
    assert(mesh.vertices.size() == reference.vertices.size());
    for (const auto& v : mesh.vertices) {
        for (int a = 0; a < 3; ++a) {
            assert(std::isfinite(v.position[a]));
            assert(std::isfinite(v.normal[a]));
        }
        for (int c = 0; c < 4; ++c) {
            assert(std::isfinite(v.color[c]));
        }
    }

    liberafx::metaball::Sphere onlyBad[2]{
        {{nan, nan, nan}, 0.5f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{0.0f, 0.0f, 0.0f}, inf, inf, {1.0f, 1.0f, 1.0f, 1.0f}}
    };
    assert(liberafx::metaball::BuildMesh(onlyBad, 2, settings).vertices.empty());
}

} // namespace

int main() {
    TestEmptyInput();
    TestSingleSphereOutwardNormalsAndColor();
    TestTwoSpheresBlendColors();
    TestGridClamping();
    TestNonFiniteSpheresAreSkipped();
    std::printf("MetaballMesherTests passed.\n");
    return 0;
}
