#include "liberafx/LbMetaballMesher.h"

#include <cassert>
#include <cmath>
#include <cstdio>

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
        {{-10.0f, 0.0f, 0.0f}, 1.0f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{10.0f, 0.0f, 0.0f}, 1.0f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}}
    };
    liberafx::metaball::Settings settings{0.5f, 0.05f, 16};
    auto mesh = liberafx::metaball::BuildMesh(spheres, 2, settings);
    assert(!mesh.vertices.empty());
}

} // namespace

int main() {
    TestEmptyInput();
    TestSingleSphereOutwardNormalsAndColor();
    TestTwoSpheresBlendColors();
    TestGridClamping();
    std::printf("MetaballMesherTests passed.\n");
    return 0;
}
