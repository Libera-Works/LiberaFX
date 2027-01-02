#include "ProceduralModelInternal.h"
#include <unordered_map>

namespace liberafx::procedural_model {

static auto periodicU(std::uint32_t shape) -> bool
{
    return shape == LIBERA_SHAPE_RING || shape == LIBERA_SHAPE_DISK || shape == LIBERA_SHAPE_TORUS ||
        shape == LIBERA_SHAPE_CYLINDER || shape == LIBERA_SHAPE_CONE || shape == LIBERA_SHAPE_FLARE ||
        shape == LIBERA_SHAPE_SPHERE || shape == LIBERA_SHAPE_HEMISPHERE || shape == LIBERA_SHAPE_CAPSULE ||
        shape == LIBERA_SHAPE_SPIKE || shape == LIBERA_SHAPE_FLAME_RING || shape == LIBERA_SHAPE_KNOT;
}

static auto periodicV(std::uint32_t shape) -> bool
{
    return shape == LIBERA_SHAPE_TORUS || shape == LIBERA_SHAPE_COIL ||
        shape == LIBERA_SHAPE_DOUBLE_HELIX || shape == LIBERA_SHAPE_KNOT;
}

auto boxSegments(const LiberaProceduralModelDescriptor& d) -> std::uint32_t
{
    return d.shape == LIBERA_SHAPE_BOX ? d.segmentsU : d.shape == LIBERA_SHAPE_ROUNDED_BOX ? d.segmentsU + 2 * d.segmentsV : 0;
}

static auto gridWeld(const LiberaProceduralModelDescriptor& d, std::uint32_t patch,
    std::uint32_t x, std::uint32_t y, std::uint32_t v) -> std::uint64_t
{
    if (const auto box = boxSegments(d); box != 0)
    {
        std::uint64_t px = 0, py = 0, pz = 0;
        switch (patch)
        {
        case 0: px = box; py = y; pz = x; break;
        case 1: px = 0; py = y; pz = x; break;
        case 2: px = x; py = box; pz = y; break;
        case 3: px = x; py = 0; pz = y; break;
        case 4: px = x; py = y; pz = box; break;
        default: px = x; py = y; pz = 0; break;
        }
        const auto stride = static_cast<std::uint64_t>(box + 1);
        return px + stride * (py + stride * pz);
    }
    if (periodicU(d.shape) && x == d.segmentsU)
    {
        x = 0;
    }
    if (periodicV(d.shape) && y == v)
    {
        y = 0;
    }
    if ((d.shape == LIBERA_SHAPE_SPHERE || d.shape == LIBERA_SHAPE_CAPSULE) && (y == 0 || y == v))
    {
        x = 0;
    }
    if ((d.shape == LIBERA_SHAPE_CONE || d.shape == LIBERA_SHAPE_SPIKE || d.shape == LIBERA_SHAPE_HEMISPHERE) && y == v)
    {
        x = 0;
    }
    if (d.shape == LIBERA_SHAPE_DISK && y == 0)
    {
        x = 0;
    }
    if ((d.shape == LIBERA_SHAPE_LEAF || d.shape == LIBERA_SHAPE_SLASH || d.shape == LIBERA_SHAPE_SWIRL) &&
        (x == 0 || x == d.segmentsU))
    {
        y = 0;
    }
    return (static_cast<std::uint64_t>(patch + 1) << 40) |
        (static_cast<std::uint64_t>(y) * (d.segmentsU + 1) + x);
}

auto shapePlaces(const LiberaProceduralModelDescriptor& d) -> std::uint64_t
{
    if (evenSphere(d.shape)) return evenSphereCounts(d).places;
    const auto u = static_cast<std::uint64_t>(d.segmentsU), v = static_cast<std::uint64_t>(d.segmentsV);
    if (const auto box = static_cast<std::uint64_t>(boxSegments(d)); box != 0)
    {
        return 6 * box * box + 2;
    }
    const auto columns = periodicU(d.shape) ? u : u + 1, rows = periodicV(d.shape) ? v : v + 1;
    auto places = columns * rows;
    switch (d.shape) // rows and columns that gridWeld puts in one place
    {
    case LIBERA_SHAPE_SPHERE: case LIBERA_SHAPE_CAPSULE: places -= 2 * (columns - 1); break;
    case LIBERA_SHAPE_CONE: case LIBERA_SHAPE_SPIKE: case LIBERA_SHAPE_HEMISPHERE: case LIBERA_SHAPE_DISK:
        places -= columns - 1;
        break;
    case LIBERA_SHAPE_LEAF: case LIBERA_SHAPE_SLASH: case LIBERA_SHAPE_SWIRL: places -= 2 * (rows - 1); break;
    default: break;
    }
    const auto capped = (d.flags & LIBERA_PROCEDURAL_CAPPED) != 0;
    switch (d.shape) // the middle of each cap; the tip of a cone is a place already
    {
    case LIBERA_SHAPE_CYLINDER: case LIBERA_SHAPE_FLARE: case LIBERA_SHAPE_COIL: case LIBERA_SHAPE_DOUBLE_HELIX:
        places += capped ? 2 : 0;
        break;
    case LIBERA_SHAPE_CONE: case LIBERA_SHAPE_SPIKE: case LIBERA_SHAPE_HEMISPHERE: places += capped ? 1 : 0; break;
    default: break;
    }
    return d.shape == LIBERA_SHAPE_CROSS || d.shape == LIBERA_SHAPE_DOUBLE_HELIX ? places * 2 : places;
}

static auto reverseGrid(std::uint32_t shape, std::uint32_t patch) -> bool
{
    if (shape == LIBERA_SHAPE_BOX || shape == LIBERA_SHAPE_ROUNDED_BOX)
    {
        return patch == 0 || patch == 2 || patch == 5;
    }
    if (shape == LIBERA_SHAPE_CROSS)
    {
        return patch == 0;
    }
    return shape == LIBERA_SHAPE_RIBBON || shape == LIBERA_SHAPE_SLASH || shape == LIBERA_SHAPE_WAVE ||
        shape == LIBERA_SHAPE_LEAF || shape == LIBERA_SHAPE_CYLINDER || shape == LIBERA_SHAPE_CONE ||
        shape == LIBERA_SHAPE_FLARE || shape == LIBERA_SHAPE_SPHERE || shape == LIBERA_SHAPE_HEMISPHERE ||
        shape == LIBERA_SHAPE_CAPSULE || shape == LIBERA_SHAPE_SPIKE || shape == LIBERA_SHAPE_TORUS;
}

auto buildBase(const LiberaProceduralModelDescriptor& d) -> Base
{
    auto base = Base{};
    auto topology = std::make_shared<Topology>();
    auto welds = std::unordered_map<std::uint64_t, std::uint32_t>{};
    auto normalGroups = std::unordered_map<std::uint64_t, std::uint32_t>{};
    const auto box = boxSegments(d);
    const auto u = box != 0 ? box : d.segmentsU;
    const auto v = box != 0 ? box : d.segmentsV;
    const auto patches = box != 0 ? 6u :
        d.shape == LIBERA_SHAPE_CROSS || d.shape == LIBERA_SHAPE_DOUBLE_HELIX ? 2u : 1u;
    const auto counts = shapeCounts(d);
    topology->indices.reserve(counts.triangles * 3);
    topology->welds.reserve(counts.vertices);
    topology->normalGroups.reserve(counts.vertices);
    base.samples.reserve(counts.vertices);
    welds.reserve(counts.vertices);
    normalGroups.reserve(counts.vertices);
    const auto vertex = [&](SourceSample sample, std::uint64_t rawWeld, std::uint32_t smoothing)
    {
        const auto weld = welds.emplace(rawWeld, static_cast<std::uint32_t>(welds.size())).first->second;
        const auto normalKey = (static_cast<std::uint64_t>(weld) << 32) | smoothing;
        const auto group = normalGroups.emplace(normalKey, static_cast<std::uint32_t>(normalGroups.size())).first->second;
        topology->welds.push_back(weld);
        topology->normalGroups.push_back(group);
        base.samples.push_back(sample);
        return topology->vertexCount++;
    };
    const auto triangle = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c, bool reverse)
    {
        topology->indices.push_back(a);
        topology->indices.push_back(reverse ? c : b);
        topology->indices.push_back(reverse ? b : c);
    };
    const auto even = evenSphere(d.shape);
    if (even) buildEvenSphere(d, vertex, [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) { triangle(a, b, c, false); });
    for (auto patch = 0u; patch < patches && !even; ++patch)
    {
        const auto offset = topology->vertexCount;
        for (auto y = 0u; y <= v; ++y)
        {
            for (auto x = 0u; x <= u; ++x)
            {
                vertex({static_cast<float>(x) / u, static_cast<float>(y) / v, patch},
                    gridWeld(d, patch, x, y, v), d.shape == LIBERA_SHAPE_BOX ? patch + 1 : 0);
            }
        }
        for (auto y = 0u; y < v; ++y)
        {
            for (auto x = 0u; x < u; ++x)
            {
                const auto a = offset + y * (u + 1) + x;
                const auto b = a + 1;
                const auto c = a + u + 1;
                const auto e = c + 1;
                triangle(a, b, e, reverseGrid(d.shape, patch));
                triangle(a, e, c, reverseGrid(d.shape, patch));
            }
        }
    }
    const auto capped = (d.flags & LIBERA_PROCEDURAL_CAPPED) != 0;
    const auto roundCaps = capped && (d.shape == LIBERA_SHAPE_CYLINDER || d.shape == LIBERA_SHAPE_CONE ||
        d.shape == LIBERA_SHAPE_FLARE || d.shape == LIBERA_SHAPE_SPIKE);
    const auto tubeCaps = capped && (d.shape == LIBERA_SHAPE_COIL || d.shape == LIBERA_SHAPE_DOUBLE_HELIX);
    const auto hemisphereCap = capped && d.shape == LIBERA_SHAPE_HEMISPHERE;
    if (roundCaps || tubeCaps || hemisphereCap)
    {
        const auto segments = tubeCaps ? v : u;
        for (auto patch = 0u; patch < patches; ++patch)
        {
            for (auto end = 0u; end < (hemisphereCap ? 1u : 2u); ++end)
            {
                const auto samplePatch = 0x10000000u | (end == 0 ? 0 : 0x20000000u) | patch;
                const auto smoothing = 128 + patch * 2 + end;
                const auto pole = end != 0 && (d.shape == LIBERA_SHAPE_CONE || d.shape == LIBERA_SHAPE_SPIKE);
                const auto centerWeld = pole ? gridWeld(d, patch, 0, v, v) :
                    (1ull << 60) | (static_cast<std::uint64_t>(patch) << 32) | end;
                const auto center = vertex({0, 0, samplePatch}, centerWeld, smoothing);
                const auto ring = topology->vertexCount;
                for (auto x = 0u; x <= segments; ++x)
                {
                    const auto raw = tubeCaps ? gridWeld(d, patch, end == 0 ? 0 : u, x, v) :
                        gridWeld(d, patch, x, end == 0 ? 0 : v, v);
                    vertex({static_cast<float>(x) / segments, 1, samplePatch}, raw, smoothing);
                }
                for (auto x = 0u; x < segments; ++x)
                {
                    // Increasing ring coordinates face the negative path axis;
                    // reverse only the far cap, for both round and tube ends.
                    triangle(center, ring + x, ring + x + 1, end != 0);
                }
            }
        }
    }
    topology->weldCount = static_cast<std::uint32_t>(welds.size());
    topology->normalGroupCount = static_cast<std::uint32_t>(normalGroups.size());
    base.topology = std::move(topology);
    return base;
}

}
