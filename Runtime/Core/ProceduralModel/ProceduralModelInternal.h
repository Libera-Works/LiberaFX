#pragma once

#include "liberafx/LbProceduralModel.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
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
inline auto oddParity(std::uint32_t value) -> bool
{
    value ^= value >> 16;
    value ^= value >> 8;
    value ^= value >> 4;
    return ((0x6996u >> (value & 15u)) & 1u) != 0;
}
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
inline auto position(const LiberaProceduralModelVertex& vertex) -> Vec3
{
    return {vertex.position[0], vertex.position[1], vertex.position[2]};
}
inline void setPosition(LiberaProceduralModelVertex& vertex, Vec3 value)
{
    vertex.position[0] = value.x;
    vertex.position[1] = value.y;
    vertex.position[2] = value.z;
}
inline auto normal(const LiberaProceduralModelVertex& vertex) -> Vec3
{
    return {vertex.normal[0], vertex.normal[1], vertex.normal[2]};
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
    std::vector<std::uint32_t> indices, welds, normalGroups, triangleParity;
};

struct SourceSample {
    float u = 0, v = 0;
    std::uint32_t patch = 0;
};

struct Stage {
    std::uint32_t modifierIndex = 0;
    std::uint32_t inputParity = 0, outputParity = 0;
    std::shared_ptr<const Topology> input, output;
    // Subdivide appends midpoint vertices in this order. Solidify appends four
    // side-wall vertices per physical boundary edge; other stages use copy maps.
    std::vector<std::array<std::uint32_t, 2>> edges;
    std::vector<std::uint32_t> edgeTriangles; // Solidify: the triangle each boundary edge belongs to
};

struct Plan {
    std::shared_ptr<const Topology> base;
    std::vector<SourceSample> samples;
    std::vector<Stage> stages;
    std::uint32_t maximumVertices = 0, maximumIndices = 0;
    std::uint32_t finalParity = 0;
    std::uint64_t retainedBytes = 0;
};

struct Geometry {
    std::vector<LiberaProceduralModelVertex> vertices;
    std::vector<std::uint32_t> indices;
    Bounds bounds;
    Vec3 pivot;
    const Topology* indexTopology = nullptr;
    std::uint32_t indexSignature = 0;
};

struct Definition {
    std::uint64_t id = 0;
    LiberaProceduralModelDescriptor descriptor{};
    std::vector<LiberaProceduralModelModifier> modifiers;
    std::shared_ptr<const Plan> plan;
    std::shared_ptr<const Geometry> baseGeometry, prefix;
    std::shared_ptr<const Geometry> initial;
    std::size_t staticPrefix = 0;
    bool usesTime = false;
};

struct EvaluationWork {
    std::array<std::vector<LiberaProceduralModelVertex>, 2> vertices;
    std::vector<Vec3> normalSums, tangentSums, bitangentSums;
};

// Counts that a plan of steps adds up before it builds anything; edges and boundary are upper bounds.
struct MeshCounts {
    std::uint64_t vertices = 0, triangles = 0, edges = 0, boundary = 0;
};
auto shapeCounts(const LiberaProceduralModelDescriptor& descriptor) -> MeshCounts;
auto copiedCounts(const MeshCounts& counts, std::uint32_t copies) -> MeshCounts;
auto subdividedCounts(const MeshCounts& counts) -> MeshCounts;
auto solidifiedCounts(const MeshCounts& counts) -> MeshCounts;

auto validShape(const LiberaProceduralModelDescriptor& descriptor) -> bool;
auto validModifier(const LiberaProceduralModelModifier& modifier) -> bool;
auto validate(const LiberaProceduralModelDescriptor& descriptor,
    const LiberaProceduralModelModifier* modifiers, std::uint32_t count) -> LiberaResult;
auto predict(const LiberaProceduralModelDescriptor& descriptor,
    const LiberaProceduralModelModifier* modifiers, std::uint32_t count,
    LiberaProceduralModelCounts& counts) -> LiberaResult;
auto sameTopology(const LiberaProceduralModelDescriptor& left,
    const LiberaProceduralModelDescriptor& right,
    const std::vector<LiberaProceduralModelModifier>& original,
    const LiberaProceduralModelModifier* modifiers, std::uint32_t count) -> bool;
auto buildBase(const LiberaProceduralModelDescriptor& descriptor, Plan& plan) -> LiberaResult;
auto basePosition(const LiberaProceduralModelDescriptor& descriptor, const SourceSample& sample) -> Vec3;
auto copiedTopology(const Topology& source, std::uint32_t copies, bool mirror,
    std::uint32_t parityBit) -> std::shared_ptr<const Topology>;
auto subdividedTopology(const Topology& source, Stage& stage) -> std::shared_ptr<const Topology>;
auto solidifiedTopology(const Topology& source, Stage& stage) -> std::shared_ptr<const Topology>;
auto compileStages(const LiberaProceduralModelModifier* modifiers, std::uint32_t count, Plan& plan) -> LiberaResult;
// `chosen` is the position of vertex pivotVertex, or null when the shape has no such vertex.
auto resolvePivot(const LiberaProceduralModelDescriptor& descriptor, const Vec3* chosen,
    const Bounds& bounds, Vec3& pivot) -> LiberaResult;
auto resolvePivot(const LiberaProceduralModelDescriptor& descriptor,
    const std::vector<LiberaProceduralModelVertex>& vertices, const Bounds& bounds, Vec3& pivot) -> LiberaResult;
auto evaluate(const Definition& definition, const LiberaProceduralModelDescriptor& descriptor,
    const LiberaProceduralModelModifier* modifiers, double time,
    EvaluationWork& work, Geometry& result,
    std::size_t stageLimit = std::numeric_limits<std::size_t>::max()) -> LiberaResult;
auto generateBase(const LiberaProceduralModelDescriptor& descriptor, const Plan& plan,
    EvaluationWork& work, Geometry& result) -> LiberaResult;
void rebuildNormals(const Topology& topology, std::uint32_t activeSigns, std::uint32_t globalParity,
    std::vector<LiberaProceduralModelVertex>& vertices, EvaluationWork& work, bool tangents);
auto baseUv(const SourceSample& sample) -> std::array<float, 2>;
// Identifies built geometry for the engines' mesh caches, so every builder of a view takes its ids here.
auto nextDefinitionId() -> std::uint64_t;
auto stageParity(const LiberaProceduralModelModifier* modifiers, std::uint32_t count) -> std::uint32_t;
auto allocateWork(const Plan& plan, EvaluationWork& work, Geometry& result) -> LiberaResult;

}

struct LiberaProceduralModelInstance {
    std::shared_ptr<const liberafx::procedural_model::Definition> definition;
    std::shared_ptr<const liberafx::procedural_model::Geometry> sharedGeometry;
    liberafx::procedural_model::Geometry published, staging;
    liberafx::procedural_model::EvaluationWork work;
    LiberaProceduralModelDescriptor previousDescriptor{};
    std::vector<LiberaProceduralModelModifier> previousModifiers;
    double previousTime = 0;
    std::uint64_t vertexRevision = 1, indexRevision = 1;
    LiberaProceduralModelStats stats{};
    liberafx::procedural_model::Vec3 resolvedPivot;
    bool ownsGeometry = false;
};
