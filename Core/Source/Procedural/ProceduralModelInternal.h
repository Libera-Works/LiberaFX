#pragma once

#include "liberafx/LiberaFX.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace liberafx::procedural_model {

constexpr float kLbPi = 3.14159265358979323846f;
constexpr float kLbDegrees = kLbPi / 180.0f;
constexpr float kLbMaximumCoordinate = 1000000.0f;

inline auto sameBaseValues(const LiberaProceduralModelDescriptor& a, const LiberaProceduralModelDescriptor& b) -> bool
{
    return std::memcmp(a.size, b.size, sizeof(a.size)) == 0 && a.innerRadius == b.innerRadius &&
        a.sweepDegrees == b.sweepDegrees && a.turns == b.turns && a.tubeRadius == b.tubeRadius;
}

struct Vec3 {
    float x = 0, y = 0, z = 0;
    float& operator[](std::size_t index) { return index == 0 ? x : index == 1 ? y : z; }
    float operator[](std::size_t index) const { return index == 0 ? x : index == 1 ? y : z; }
};

inline auto operator+(Vec3 a, Vec3 b) -> Vec3 { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline auto operator-(Vec3 a, Vec3 b) -> Vec3 { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline auto operator*(Vec3 a, float b) -> Vec3 { return {a.x * b, a.y * b, a.z * b}; }
inline auto operator/(Vec3 a, float b) -> Vec3 { return a * (1.0f / b); }
inline auto dot(Vec3 a, Vec3 b) -> float { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline auto cross(Vec3 a, Vec3 b) -> Vec3
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline auto normalized(Vec3 value, Vec3 fallback = {0, 1, 0}) -> Vec3
{
    const auto square = dot(value, value);
    if (!std::isfinite(square) || square <= 1.e-20f)
    {
        return fallback;
    }
    return value / std::sqrt(square);
}
inline auto finite(Vec3 value) -> bool
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) &&
        std::abs(value.x) <= kLbMaximumCoordinate && std::abs(value.y) <= kLbMaximumCoordinate &&
        std::abs(value.z) <= kLbMaximumCoordinate;
}
inline void setPosition(LiberaProceduralModelVertex& vertex, Vec3 value)
{
    vertex.position[0] = value.x;
    vertex.position[1] = value.y;
    vertex.position[2] = value.z;
}

struct Bounds {
    Vec3 minimum{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Vec3 maximum{-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    void add(Vec3 value)
    {
        for (auto axis = 0u; axis < 3; ++axis)
        {
            minimum[axis] = std::min(minimum[axis], value[axis]);
            maximum[axis] = std::max(maximum[axis], value[axis]);
        }
    }
    auto center() const -> Vec3 { return (minimum + maximum) * .5f; }
};

// Connectivity and smoothing identity are separate: a UV seam must not become
// an open solidify boundary, and a box/cap seam must retain its hard normal.
struct Topology {
    std::uint32_t vertexCount = 0, weldCount = 0, normalGroupCount = 0;
    std::vector<std::uint32_t> indices, welds, normalGroups;
    auto triangles() const -> std::uint32_t { return static_cast<std::uint32_t>(indices.size() / 3); }
};

struct SourceSample {
    float u = 0, v = 0;
    std::uint32_t patch = 0;
};

// What Subdivide and Solidify leave for their points: Subdivide appends the midpoints of `edges` in this order, Solidify
// four side-wall vertices for each edge of the border.
struct Stage {
    std::vector<std::array<std::uint32_t, 2>> edges;
    std::vector<std::uint32_t> edgeTriangles; // Solidify: the triangle each edge belongs to
};

struct Base {
    std::shared_ptr<const Topology> topology;
    std::vector<SourceSample> samples;
};

struct EvaluationWork {
    std::vector<Vec3> normalSums, tangentSums, bitangentSums;
};

// Counts that a plan of steps adds up before it builds anything; edges, boundary and places are upper bounds.
struct MeshCounts {
    std::uint64_t vertices = 0, triangles = 0, edges = 0, boundary = 0;
    std::uint64_t places = 0; // welds: vertices that a seam splits count once
};
// The exact number of welds buildBase gives a shape.
auto shapePlaces(const LiberaProceduralModelDescriptor& descriptor) -> std::uint64_t;
auto shapeCounts(const LiberaProceduralModelDescriptor& descriptor) -> MeshCounts;
auto copiedCounts(const MeshCounts& counts, std::uint32_t copies) -> MeshCounts;
auto subdividedCounts(const MeshCounts& counts) -> MeshCounts;
auto solidifiedCounts(const MeshCounts& counts) -> MeshCounts;

auto validShape(const LiberaProceduralModelDescriptor& descriptor) -> bool;
auto validModifier(const LiberaProceduralModelModifier& modifier) -> bool;
// The mesh of a shape within the limits; its points come from basePosition and baseUv of the samples.
auto buildBase(const LiberaProceduralModelDescriptor& descriptor) -> Base;
auto basePosition(const LiberaProceduralModelDescriptor& descriptor, const SourceSample& sample) -> Vec3;
auto copiedTopology(const Topology& source, std::uint32_t copies, bool mirror) -> std::shared_ptr<const Topology>;
auto subdividedTopology(const Topology& source, Stage& stage) -> std::shared_ptr<const Topology>;
// Side faces share their normal where the border turns by up to smoothBelow degrees at these positions; null: every edge is hard.
auto solidifiedTopology(const Topology& source, const Vec3* positions, std::uint32_t smoothBelow, Stage& stage)
    -> std::shared_ptr<const Topology>;
// `chosen` is the position of vertex pivotVertex, or null when the shape has no such vertex.
auto resolvePivot(const LiberaProceduralModelDescriptor& descriptor, const Vec3* chosen,
    const Bounds& bounds, Vec3& pivot) -> LiberaResult;
auto baseUv(const LiberaProceduralModelDescriptor& descriptor, const SourceSample& sample) -> std::array<float, 2>;
// The segments of each side of a Box or a Rounded Box, which are six grids; 0 for the other shapes. A Rounded Box has segmentsU on
// the flat part and segmentsV from there to the middle of each rounded edge.
auto boxSegments(const LiberaProceduralModelDescriptor& descriptor) -> std::uint32_t;

// #479 the shapes of ProceduralModelEvenSphere.cpp. A sample's patch says which point of the ball it is.
using AddVertex = std::function<std::uint32_t(SourceSample sample, std::uint64_t weld, std::uint32_t smoothing)>;
using AddTriangle = std::function<void(std::uint32_t a, std::uint32_t b, std::uint32_t c)>;
auto evenSphere(std::uint32_t shape) -> bool;
auto evenSphereCounts(const LiberaProceduralModelDescriptor& descriptor) -> MeshCounts;
auto evenSpherePosition(const LiberaProceduralModelDescriptor& descriptor, std::uint32_t code) -> Vec3;
void buildEvenSphere(const LiberaProceduralModelDescriptor& descriptor, const AddVertex& vertex, const AddTriangle& triangle);

}
