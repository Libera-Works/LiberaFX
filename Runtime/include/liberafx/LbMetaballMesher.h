#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace liberafx::metaball {

struct Sphere {
    float position[3]{0.0f, 0.0f, 0.0f};
    float radius = 0.25f;
    float weight = 1.0f;
    float color[4]{1.0f, 1.0f, 1.0f, 1.0f};
};

struct Settings {
    float isoLevel = 0.5f;
    float voxelSize = 0.1f;
    std::int32_t maxGridResolution = 48;
};

struct Vertex {
    float position[3]{0.0f, 0.0f, 0.0f};
    float normal[3]{0.0f, 1.0f, 0.0f};
    float uv[2]{0.0f, 0.0f};
    float color[4]{1.0f, 1.0f, 1.0f, 1.0f};
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
};

/// Evaluates the Wyvill metaball scalar field on a bounded 3D grid and extracts
/// an iso-surface triangle mesh with central-difference normals and blended vertex colors.
Mesh BuildMesh(const Sphere* spheres, std::size_t count, const Settings& settings);

} // namespace liberafx::metaball
