#pragma once
#include "liberafx/engine/Host/LbThreads.h"

#include <cstddef>
#include <cstdint>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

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

/// The Marching Cubes triangle table: 256 cases x 16 edge indices, -1 terminated. The GPU
/// Metaball Renderer's TriTable buffer (Shader SDK gpu-metaball) is uploaded from this.
constexpr std::size_t kLbTriTableSize = 256 * 16;
LIBERA_RUNTIME_CORE_API const int* TriTable();

/// Vertex capacity of a GPU Metaball surface (its Vertices buffer and indirect draw), the same in every
/// engine: 72 vertices per grid cell face of the clamped resolution, 49152..786432, whole triangles.
constexpr std::uint32_t GpuVertexBudget(std::int32_t maxGridResolution) {
    const std::uint32_t resolution = static_cast<std::uint32_t>(
        maxGridResolution < 8 ? 8 : maxGridResolution > 96 ? 96 : maxGridResolution);
    const std::uint32_t wanted = resolution * resolution * 72u;
    const std::uint32_t clamped = wanted < 49152u ? 49152u : wanted > 786432u ? 786432u : wanted;
    return clamped - clamped % 3u;
}

/// Evaluates the Wyvill metaball scalar field on a bounded 3D grid and extracts
/// an iso-surface triangle mesh with central-difference normals and blended vertex colors. Triangles share
/// their vertices. A large surface uses the game's threads when it gets them; the mesh is the same bit for bit.
LIBERA_RUNTIME_CORE_API Mesh BuildMesh(const Sphere* spheres, std::size_t count, const Settings& settings,
                                       const Threads& threads = {});

} // namespace liberafx::metaball
