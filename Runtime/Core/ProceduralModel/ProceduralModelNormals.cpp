#include "ProceduralModelKernels.h"
#include "liberafx/math/LbDeterministicMath.h"

namespace liberafx::procedural_model {

void rebuildNormals(const Topology& topology, std::uint32_t activeSigns, std::uint32_t globalParity,
    std::vector<LiberaProceduralModelVertex>& vertices, EvaluationWork& work, bool tangents)
{
    struct Mesh {
        LiberaProceduralModelVertex* items;
        auto positionOf(std::uint32_t i) const -> Vec3 { return position(items[i]); }
        auto uOf(std::uint32_t i) const -> float { return items[i].uv[0]; }
        auto vOf(std::uint32_t i) const -> float { return items[i].uv[1]; }
        void store(std::uint32_t i, Vec3 n, Vec3 tangent, float sign) { storeFrame(items[i], n, tangent, sign); }
    };
    rebuildNormalsOf(topology, work, tangents, Mesh{vertices.data()},
        [parity = topology.triangleParity.data(), activeSigns, globalParity](std::size_t triangle)
    {
        return oddParity(activeSigns & (parity[triangle] ^ globalParity));
    });
}

auto allocateWork(const Plan& plan, EvaluationWork& work, Geometry& result) -> LiberaResult
{
    for (auto& vertices : work.vertices)
    {
        vertices.resize(plan.maximumVertices);
    }
    work.normalSums.resize(plan.maximumVertices);
    work.tangentSums.resize(plan.maximumVertices);
    work.bitangentSums.resize(plan.maximumVertices);
    result.vertices.reserve(plan.maximumVertices);
    result.indices.reserve(plan.maximumIndices);
    return LIBERA_OK;
}

auto baseUv(const SourceSample& sample) -> std::array<float, 2>
{
    if ((sample.patch & 0x10000000u) != 0)
    {
        return {.5f + .5f * sample.v * liberafx::math::deterministic::cos(2 * kLbPi * sample.u),
            .5f + .5f * sample.v * liberafx::math::deterministic::sin(2 * kLbPi * sample.u)};
    }
    return {sample.u, sample.v};
}

auto generateBase(const LiberaProceduralModelDescriptor& d, const Plan& plan,
    EvaluationWork& work, Geometry& result) -> LiberaResult
{
    result.vertices.resize(plan.samples.size());
    result.bounds = Bounds{};
    for (auto i = std::size_t{}; i < plan.samples.size(); ++i)
    {
        const auto& sample = plan.samples[i];
        const auto p = basePosition(d, sample);
        if (!finite(p))
        {
            return LIBERA_NON_FINITE;
        }
        auto& vertex = result.vertices[i];
        vertex = LiberaProceduralModelVertex{};
        setPosition(vertex, p);
        const auto uv = baseUv(sample);
        vertex.uv[0] = uv[0];
        vertex.uv[1] = uv[1];
        vertex.uv2[0] = vertex.uv[0];
        vertex.uv2[1] = vertex.uv[1];
        std::fill_n(vertex.color, 4, 1.0f);
        result.bounds.add(p);
    }
    const auto pivot = resolvePivot(d, result.vertices, result.bounds, result.pivot);
    if (pivot != LIBERA_OK)
    {
        return pivot;
    }
    rebuildNormals(*plan.base, 0, 0, result.vertices, work, (d.flags & LIBERA_PROCEDURAL_TANGENTS) != 0);
    result.indices.assign(plan.base->indices.begin(), plan.base->indices.end());
    result.indexTopology = plan.base.get();
    result.indexSignature = 0;
    return LIBERA_OK;
}

}
