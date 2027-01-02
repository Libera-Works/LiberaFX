#include "ProceduralModelInternal.h"

namespace liberafx::procedural_model {

auto validShape(const LiberaProceduralModelDescriptor& d) -> bool
{
    if (d.version != LIBERA_PROCEDURAL_VERSION || d.shape >= LIBERA_SHAPE_COUNT ||
        d.segmentsU < 1 || d.segmentsU > 256 || d.segmentsV < 1 || d.segmentsV > 128 ||
        d.pivotMode > LIBERA_PIVOT_VERTEX || (d.flags & ~15u) != 0 || d.reserved != 0 ||
        d.maxVertices > LIBERA_PROCEDURAL_MAX_VERTICES || d.maxTriangles > LIBERA_PROCEDURAL_MAX_TRIANGLES)
    {
        return false;
    }
    for (auto axis = 0u; axis < 3; ++axis)
    {
        if (!std::isfinite(d.size[axis]) || d.size[axis] < 0 || d.size[axis] > 10000 ||
            !std::isfinite(d.pivot[axis]) || std::abs(d.pivot[axis]) > kLbMaximumCoordinate)
        {
            return false;
        }
    }
    return std::isfinite(d.innerRadius) && d.innerRadius >= 0 && d.innerRadius <= 1 &&
        std::isfinite(d.sweepDegrees) && d.sweepDegrees > 0 && d.sweepDegrees <= 360 &&
        std::isfinite(d.turns) && d.turns > 0 && d.turns <= 64 &&
        std::isfinite(d.tubeRadius) && d.tubeRadius >= 0 && d.tubeRadius <= .5f;
}

auto validModifier(const LiberaProceduralModelModifier& m) -> bool
{
    if (m.kind >= LIBERA_MOD_COUNT || m.axis > 2 || (m.flags & ~31u) != 0 ||
        m.smoothBelow > (m.kind == LIBERA_MOD_SOLIDIFY ? 180u : 0u) || m.reserved1 != 0 || m.reserved2 != 0 || m.values[15] != 0)
    {
        return false;
    }
    for (const auto value : m.values)
    {
        if (!std::isfinite(value) || std::abs(value) > kLbMaximumCoordinate)
        {
            return false;
        }
    }
    const auto maximumCount = m.kind == LIBERA_MOD_ARRAY ? LIBERA_PROCEDURAL_MAX_COPIES :
        m.kind == LIBERA_MOD_SUBDIVIDE ? LIBERA_PROCEDURAL_MAX_SUBDIVISION : m.kind == LIBERA_MOD_NOISE ? 8 : 1;
    return m.count != 0 && m.count <= static_cast<std::uint32_t>(maximumCount) &&
        !(m.kind == LIBERA_MOD_ROUND && (m.values[0] < 0 || m.values[0] > 1 || m.values[1] < 0)) &&
        !(m.kind == LIBERA_MOD_SOLIDIFY && (m.values[0] < 0 || m.values[1] < -1 || m.values[1] > 1)) &&
        !(m.kind == LIBERA_MOD_NOISE && (m.values[1] < 0 || m.values[4] < 0 || m.values[4] > 1));
}

auto shapeCounts(const LiberaProceduralModelDescriptor& d) -> MeshCounts
{
    if (evenSphere(d.shape)) return evenSphereCounts(d);
    const auto box = boxSegments(d);
    const auto u = static_cast<std::uint64_t>(box != 0 ? box : d.segmentsU);
    const auto v = static_cast<std::uint64_t>(box != 0 ? box : d.segmentsV);
    const auto patches = box != 0 ? 6u :
        d.shape == LIBERA_SHAPE_CROSS || d.shape == LIBERA_SHAPE_DOUBLE_HELIX ? 2u : 1u;
    auto out = MeshCounts{};
    out.vertices = (u + 1) * (v + 1) * patches;
    out.triangles = 2 * u * v * patches;
    out.edges = (3 * u * v + u + v) * patches;
    out.boundary = 2 * (u + v) * patches;
    const auto capped = (d.flags & LIBERA_PROCEDURAL_CAPPED) != 0;
    const auto roundCaps = capped && (d.shape == LIBERA_SHAPE_CYLINDER || d.shape == LIBERA_SHAPE_CONE ||
        d.shape == LIBERA_SHAPE_FLARE || d.shape == LIBERA_SHAPE_SPIKE);
    const auto tubeCaps = capped && (d.shape == LIBERA_SHAPE_COIL || d.shape == LIBERA_SHAPE_DOUBLE_HELIX);
    const auto caps = roundCaps || tubeCaps ? 2u * patches :
        capped && d.shape == LIBERA_SHAPE_HEMISPHERE ? 1u : 0u;
    const auto capSegments = tubeCaps ? v : u;
    out.vertices += caps * (capSegments + 2);
    out.triangles += caps * capSegments;
    out.edges += caps * (2 * capSegments + 1);
    out.boundary += caps * (capSegments + 2);
    out.places = shapePlaces(d);
    return out;
}

auto copiedCounts(const MeshCounts& c, std::uint32_t copies) -> MeshCounts
{
    return {c.vertices * copies, c.triangles * copies, c.edges * copies, c.boundary * copies, c.places * copies};
}

auto subdividedCounts(const MeshCounts& c) -> MeshCounts
{
    return {c.vertices + c.edges, c.triangles * 4, 2 * c.edges + 3 * c.triangles, c.boundary * 2,
        c.places + c.edges};
}

auto solidifiedCounts(const MeshCounts& c) -> MeshCounts
{
    return {2 * c.vertices + 4 * c.boundary, 2 * c.triangles + 2 * c.boundary, 2 * c.edges + 5 * c.boundary,
        c.boundary * 6, 2 * c.places};
}

}
