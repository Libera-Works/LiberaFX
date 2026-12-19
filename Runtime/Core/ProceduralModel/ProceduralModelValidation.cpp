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
        m.reserved0 != 0 || m.reserved1 != 0 || m.reserved2 != 0 || m.values[15] != 0)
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

auto validate(const LiberaProceduralModelDescriptor& d,
    const LiberaProceduralModelModifier* modifiers, std::uint32_t count) -> LiberaResult
{
    const auto animated = (d.flags & LIBERA_PROCEDURAL_ANIMATED) != 0;
    if (!validShape(d) || count > LIBERA_PROCEDURAL_MAX_MODIFIERS || (count != 0 && modifiers == nullptr) ||
        ((d.flags & LIBERA_PROCEDURAL_ANIMATED_BASE) != 0 && !animated))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    for (auto i = 0u; i < count; ++i)
    {
        const auto& m = modifiers[i];
        const auto timed = (m.flags & LIBERA_MOD_ENABLED) != 0 &&
            (m.kind == LIBERA_MOD_WAVE || m.kind == LIBERA_MOD_NOISE) && m.values[3] != 0;
        if (!validModifier(m) || (!animated && ((m.flags & LIBERA_MOD_ANIMATED) != 0 || timed)))
        {
            return LIBERA_INVALID_ARGUMENT;
        }
    }
    return LIBERA_OK;
}

auto shapeCounts(const LiberaProceduralModelDescriptor& d) -> MeshCounts
{
    const auto u = static_cast<std::uint64_t>(d.segmentsU);
    const auto v = static_cast<std::uint64_t>(d.shape == LIBERA_SHAPE_BOX ? d.segmentsU : d.segmentsV);
    const auto patches = d.shape == LIBERA_SHAPE_BOX ? 6u :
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
    return out;
}

auto copiedCounts(const MeshCounts& c, std::uint32_t copies) -> MeshCounts
{
    return {c.vertices * copies, c.triangles * copies, c.edges * copies, c.boundary * copies};
}

auto subdividedCounts(const MeshCounts& c) -> MeshCounts
{
    return {c.vertices + c.edges, c.triangles * 4, 2 * c.edges + 3 * c.triangles, c.boundary * 2};
}

auto solidifiedCounts(const MeshCounts& c) -> MeshCounts
{
    return {2 * c.vertices + 4 * c.boundary, 2 * c.triangles + 2 * c.boundary, 2 * c.edges + 5 * c.boundary,
        c.boundary * 6};
}

auto predict(const LiberaProceduralModelDescriptor& d,
    const LiberaProceduralModelModifier* modifiers, std::uint32_t count,
    LiberaProceduralModelCounts& counts) -> LiberaResult
{
    const auto valid = validate(d, modifiers, count);
    if (valid != LIBERA_OK)
    {
        return valid;
    }
    auto mesh = shapeCounts(d);
    if (d.pivotMode == LIBERA_PIVOT_VERTEX && d.pivotVertex >= mesh.vertices)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    const auto animated = (d.flags & LIBERA_PROCEDURAL_ANIMATED) != 0;
    const auto maxVertices = std::min<std::uint64_t>(d.maxVertices == 0 ? LIBERA_PROCEDURAL_MAX_VERTICES : d.maxVertices,
        animated ? LIBERA_PROCEDURAL_MAX_ANIMATED_VERTICES : LIBERA_PROCEDURAL_MAX_VERTICES);
    const auto maxTriangles = std::min<std::uint64_t>(d.maxTriangles == 0 ? LIBERA_PROCEDURAL_MAX_TRIANGLES : d.maxTriangles,
        animated ? LIBERA_PROCEDURAL_MAX_ANIMATED_TRIANGLES : LIBERA_PROCEDURAL_MAX_TRIANGLES);
    auto retained = std::uint64_t{};
    auto maximumVertices = mesh.vertices;
    auto maximumTriangles = mesh.triangles;
    const auto account = [&]() -> bool
    {
        if (mesh.vertices > maxVertices || mesh.triangles > maxTriangles)
        {
            return false;
        }
        maximumVertices = std::max(maximumVertices, mesh.vertices);
        maximumTriangles = std::max(maximumTriangles, mesh.triangles);
        // Index connectivity/parity, weld/smoothing IDs, and worst-case edge maps.
        retained += mesh.triangles * 16 + mesh.vertices * 8 + mesh.edges * 8;
        return retained <= LIBERA_PROCEDURAL_MAX_WORK_BYTES;
    };
    if (!account())
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    for (auto i = 0u; i < count; ++i)
    {
        const auto& m = modifiers[i];
        if ((m.flags & LIBERA_MOD_ENABLED) == 0)
        {
            continue;
        }
        if (m.kind == LIBERA_MOD_MIRROR || m.kind == LIBERA_MOD_ARRAY)
        {
            const auto copies = m.kind == LIBERA_MOD_ARRAY ? m.count :
                (m.flags & LIBERA_MOD_MIRROR_KEEP_ORIGINAL) != 0 ? 2u : 1u;
            mesh = copiedCounts(mesh, copies);
        }
        else if (m.kind == LIBERA_MOD_SUBDIVIDE)
        {
            for (auto level = 0u; level < m.count; ++level)
            {
                mesh = subdividedCounts(mesh);
                if (!account())
                {
                    return LIBERA_INSUFFICIENT_WORK;
                }
            }
            continue;
        }
        else if (m.kind == LIBERA_MOD_SOLIDIFY)
        {
            mesh = solidifiedCounts(mesh);
        }
        else
        {
            continue;
        }
        if (!account())
        {
            return LIBERA_INSUFFICIENT_WORK;
        }
    }
    // Published/staging geometry, ping-pong vertices, normal/tangent accumulators,
    // and corrected winding indices are bounded before any geometry allocation.
    retained += maximumVertices * (4 * sizeof(LiberaProceduralModelVertex) + 3 * sizeof(Vec3)) +
        maximumTriangles * 3 * sizeof(std::uint32_t) * 2;
    if (retained > LIBERA_PROCEDURAL_MAX_WORK_BYTES)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    counts.vertices = static_cast<std::uint32_t>(mesh.vertices);
    counts.indices = static_cast<std::uint32_t>(mesh.triangles * 3);
    counts.retainedBytes = retained;
    return LIBERA_OK;
}

auto sameTopology(const LiberaProceduralModelDescriptor& a, const LiberaProceduralModelDescriptor& b,
    const std::vector<LiberaProceduralModelModifier>& original,
    const LiberaProceduralModelModifier* modifiers, std::uint32_t count) -> bool
{
    if (a.version != b.version || a.shape != b.shape || a.segmentsU != b.segmentsU ||
        a.segmentsV != b.segmentsV || a.flags != b.flags || a.maxVertices != b.maxVertices ||
        a.maxTriangles != b.maxTriangles || count != original.size())
    {
        return false;
    }
    for (auto i = 0u; i < count; ++i)
    {
        const auto& x = original[i];
        const auto& y = modifiers[i];
        if (x.kind != y.kind || x.axis != y.axis || x.flags != y.flags || x.count != y.count)
        {
            return false;
        }
    }
    return true;
}

}
