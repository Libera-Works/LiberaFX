#pragma once
#include "liberafx/engine/Host/LbThreads.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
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

/// What makes a particle a box, a capsule or a ring (#489, docs/design/metaball-shapes.md): the fourteen floats of its Render Graph row, in their order.
struct Shape {
    float shape = 0.0f;                     // 0 Sphere (Sphere::radius, as without a Shape), 1 Box, 2 Capsule, 3 Ring
    float size[3]{0.5f, 0.5f, 0.5f};        // the whole box around it, before it is turned
    float melt = 0.1f;                      // how far from its face it reaches
    float xAxis[3]{1.0f, 0.0f, 0.0f};       // its directions; their lengths scale the size
    float yAxis[3]{0.0f, 1.0f, 0.0f};
    float zAxis[3]{0.0f, 0.0f, 1.0f};
};
constexpr std::size_t kLbShapeFloats = sizeof(Shape) / sizeof(float);
static_assert(kLbShapeFloats == 14);

/// The shape in a row of a Render Graph, from where its output `shape` starts (Draw::renderSlots[4]).
inline Shape ShapeAt(const double* row) {
    const auto at = [row](std::size_t i) { return static_cast<float>(row[i]); };
    return {at(0), {at(1), at(2), at(3)}, at(4), {at(5), at(6), at(7)}, {at(8), at(9), at(10)}, {at(11), at(12), at(13)}};
}

/// The outputs of a Render Graph that are a Shape: all of them or none, one after the other.
struct ShapeOutput { const char* id; std::uint32_t width, at; };
inline constexpr ShapeOutput kLbShapeOutputs[] = {{"shape", 1, 0}, {"size", 3, 1}, {"melt", 1, 4}, {"xAxis", 3, 5}, {"yAxis", 3, 8}, {"zAxis", 3, 11}};

/// Where the Shape starts in a row, or -1 when the particles are balls. `find(id, offset, width)` gives an output of the graph, or false.
/// Returns what is wrong, or null. 0 is no place for it: a work list of the GPU says balls with it.
template <typename Find>
const char* FindShape(const Find& find, std::int32_t& start) {
    start = -1;
    std::uint32_t found = 0, first = 0;
    for (const auto& output : kLbShapeOutputs) {
        std::uint32_t offset = 0, width = 0;
        if (!find(output.id, offset, width)) continue;
        if (output.at == 0) first = offset;
        if (width != output.width || offset != first + output.at || first == 0)
            return "the outputs shape, size, melt, xAxis, yAxis and zAxis of a metaball must follow each other after the others";
        ++found;
    }
    if (found == 0) return nullptr;
    if (found != std::size(kLbShapeOutputs)) return "a metaball with a shape needs all of the outputs shape, size, melt, xAxis, yAxis and zAxis";
    start = static_cast<std::int32_t>(first);
    return nullptr;
}

/// Where a ball of radius 1 and weight 1 has its surface: sqrt(1 - cbrt(isoLevel)), 0 from a level of 1 on. With it a shape alone shows its own face.
inline float SurfaceCore(float isoLevel) {
    if (!(isoLevel < 1.0f)) return 0.0f;
    if (!(isoLevel > 0.0f)) return 1.0f;
    double root = 1.0; // Newton from above, no library function: the same on every platform
    for (int i = 0; i < 64; ++i) root = (2.0 * root + static_cast<double>(isoLevel) / (root * root)) / 3.0;
    return std::sqrt(static_cast<float>(1.0 - root));
}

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
/// shapes: null (all are balls), or count of them.
LIBERA_RUNTIME_CORE_API Mesh BuildMesh(const Sphere* spheres, std::size_t count, const Settings& settings,
                                       const Threads& threads = {}, const Shape* shapes = nullptr);

} // namespace liberafx::metaball
