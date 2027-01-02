#pragma once

// The arithmetic of the modifiers, for the geometry plan (Core/Source/GeometryPlan).
#include "ProceduralModelInternal.h"
#include "../Math/LbDeterministicMath.h"

namespace liberafx::procedural_model {

struct Affine {
    Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, translation;
    auto apply(Vec3 p) const -> Vec3 { return x * p.x + y * p.y + z * p.z + translation; }
};

using Uv = std::array<float, 2>;

// Where a modifier that keeps the points (all but Inflate, which needs normals) moves each of `count` positions. A point
// with selected[i] == 0 stays; null selects all. The loop is here because a call for every point cost a third more.
void deformPositions(const LiberaProceduralModelModifier& modifier, const Vec3* positions, const Uv* uvs,
    const std::uint8_t* selected, std::uint32_t count, const Bounds& bounds, Vec3 pivot, double time, Vec3* out);
auto copyTransform(const LiberaProceduralModelModifier& modifier, std::uint32_t copy, Vec3 pivot) -> Affine;
// Scaled, turned by `degrees` about X, Y and Z, then with +Y turned the shortest way to `up` (length 1), and with
// `pivot` on `point`.
auto placeTransform(Vec3 point, Vec3 up, Vec3 degrees, float scale, Vec3 pivot) -> Affine;

// Outer and inner surface distance of Solidify along the shared displacement.
inline auto solidifyDistance(const LiberaProceduralModelModifier& m, bool outer) -> float
{
    return outer ? m.values[0] * .5f * (1 + m.values[1]) : m.values[0] * .5f * (m.values[1] - 1);
}

// One displacement per weld into work.normalSums. normalAt(i) is the normal of vertex i.
template<typename NormalAt>
void weldDisplacements(const Topology& topology, EvaluationWork& work, NormalAt normalAt)
{
    std::fill_n(work.normalSums.begin(), topology.weldCount, Vec3{});
    std::fill_n(work.tangentSums.begin(), topology.weldCount, Vec3{1, 0, 0});
    const auto* welds = topology.welds.data();
    auto* normalSums = work.normalSums.data();
    auto* smallest = work.tangentSums.data(); // x: the smallest cosine to a normal of the weld
    for (auto i = 0u; i < topology.vertexCount; ++i)
    {
        const auto weld = welds[i];
        normalSums[weld] = normalSums[weld] + normalAt(i);
    }
    for (auto weld = 0u; weld < topology.weldCount; ++weld)
    {
        normalSums[weld] = normalized(normalSums[weld]);
    }
    for (auto i = 0u; i < topology.vertexCount; ++i)
    {
        const auto weld = welds[i];
        smallest[weld].x = std::min(smallest[weld].x,
            dot(normalSums[weld], normalAt(i)));
    }
    for (auto weld = 0u; weld < topology.weldCount; ++weld)
    {
        // Shared displacement seals UV/hard-normal duplicates. A bounded miter
        // preserves box face thickness without exploding at nearly folded edges.
        normalSums[weld] = normalSums[weld] / std::max(.25f, smallest[weld].x);
    }
}

// How much a triangle counts for the smooth normal at its corners a, b and c: the angle it has there (#495), each divided by
// the length of `face`, its cross product, so that a sum of face * weight adds unit normals. By area a square would pull the
// normals toward its diagonal. All 0 for a triangle that is a line, as at the pole of a ball: what is left of its area is
// rounding, and its direction with it.
inline auto cornerWeights(Vec3 edgeA, Vec3 edgeB, Vec3 face) -> std::array<float, 3>
{
    const auto square = static_cast<double>(face.x) * face.x + static_cast<double>(face.y) * face.y +
        static_cast<double>(face.z) * face.z;
    const auto length = std::sqrt(square);
    constexpr auto kLbLine = 1.e-5; // height of the triangle for each length
    if (!(length > kLbLine * static_cast<double>(std::max(dot(edgeA, edgeA), dot(edgeB, edgeB))))) return {};
    const auto far = edgeB - edgeA;
    const auto a = math::deterministic::atan2Radians(length, static_cast<double>(dot(edgeA, edgeB)));
    const auto b = math::deterministic::atan2Radians(length, -static_cast<double>(dot(edgeA, far)));
    constexpr auto kLbStraight = 3.14159265358979323846;
    return {static_cast<float>(a / length), static_cast<float>(b / length),
        static_cast<float>(std::max(0.0, kLbStraight - a - b) / length)};
}

// Smooth normals and tangents from the triangles. `mesh` gives positionOf, uOf and vOf and takes store(i, normal,
// tangent, sign); reversed(t) says whether triangle t is wound the other way than the topology has it.
template<typename Mesh, typename Reversed>
void rebuildNormalsOf(const Topology& topology, EvaluationWork& work, bool tangents, Mesh&& mesh, Reversed reversed)
{
    std::fill_n(work.normalSums.begin(), topology.normalGroupCount, Vec3{});
    if (tangents)
    {
        std::fill_n(work.tangentSums.begin(), topology.normalGroupCount, Vec3{});
        std::fill_n(work.bitangentSums.begin(), topology.normalGroupCount, Vec3{});
    }
    // Plain pointers: the sums are written in the loops, so a vector's own pointer would be read again each time.
    const auto triangles = topology.indices.size() / 3;
    const auto* indices = topology.indices.data();
    const auto* groups = topology.normalGroups.data();
    auto* normalSums = work.normalSums.data();
    auto* tangentSums = work.tangentSums.data();
    auto* bitangentSums = work.bitangentSums.data();
    for (auto triangle = std::size_t{}; triangle < triangles; ++triangle)
    {
        const auto reverse = reversed(triangle);
        const auto a = indices[triangle * 3];
        const auto b = indices[triangle * 3 + (reverse ? 2 : 1)];
        const auto c = indices[triangle * 3 + (reverse ? 1 : 2)];
        const auto edgeA = mesh.positionOf(b) - mesh.positionOf(a);
        const auto edgeB = mesh.positionOf(c) - mesh.positionOf(a);
        const auto face = cross(edgeA, edgeB);
        const auto weights = cornerWeights(edgeA, edgeB, face);
        const std::uint32_t corners[]{a, b, c};
        for (auto corner = 0; corner < 3; ++corner)
        {
            auto& sum = normalSums[groups[corners[corner]]];
            sum = sum + face * weights[corner];
        }
        if (!tangents)
        {
            continue;
        }
        const auto u1 = mesh.uOf(b) - mesh.uOf(a);
        const auto v1 = mesh.vOf(b) - mesh.vOf(a);
        const auto u2 = mesh.uOf(c) - mesh.uOf(a);
        const auto v2 = mesh.vOf(c) - mesh.vOf(a);
        const auto determinant = u1 * v2 - u2 * v1;
        if (std::abs(determinant) <= 1.e-12f)
        {
            continue;
        }
        const auto tangent = (edgeA * v2 - edgeB * v1) / determinant;
        const auto bitangent = (edgeB * u1 - edgeA * u2) / determinant;
        for (const auto vertex : {a, b, c})
        {
            const auto group = groups[vertex];
            tangentSums[group] = tangentSums[group] + tangent;
            bitangentSums[group] = bitangentSums[group] + bitangent;
        }
    }
    for (auto vertex = 0u; vertex < topology.vertexCount; ++vertex)
    {
        const auto group = groups[vertex];
        const auto n = normalized(normalSums[group]);
        const auto fallback = normalized(cross(std::abs(n.y) < .9f ? Vec3{0, 1, 0} : Vec3{0, 0, 1}, n), {1, 0, 0});
        const auto sum = tangents ? tangentSums[group] : fallback;
        auto tangent = normalized(sum - n * dot(n, sum), fallback);
        // Where sides with other directions of U meet, as in the corner of a Rounded Box, the sum can lie along the normal. What is left then
        // is the error of rounding, and no direction.
        if (std::abs(dot(n, tangent)) > 5.e-4f) tangent = fallback;
        mesh.store(vertex, n, tangent,
            tangents && dot(cross(n, tangent), bitangentSums[group]) < 0 ? -1.0f : 1.0f);
    }
}

inline void storeFrame(LiberaProceduralModelVertex& output, Vec3 n, Vec3 tangent, float sign)
{
    output.normal[0] = n.x;
    output.normal[1] = n.y;
    output.normal[2] = n.z;
    output.tangent[0] = tangent.x;
    output.tangent[1] = tangent.y;
    output.tangent[2] = tangent.z;
    output.tangent[3] = sign;
}

}
