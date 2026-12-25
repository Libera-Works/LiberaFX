#include "LbRibbonTopologyInternal.h"
#include <algorithm>
#include <new>

// #479 rule 9, Surface Edges: the points are joined like the corners of a surface.
namespace ribbon_topology_edges_detail {
// Who a point is: the place it has on the surface, and the round in which it was born.
struct Seat final {
    std::uint64_t round = 0;
    std::uint32_t place = 0, particle = 0;
    bool operator<(const Seat& other) const noexcept
    {
        return round != other.round ? round < other.round : place < other.place;
    }
};
}

void liberafx::ribbon_topology::rebuildSurface(LiberaRibbonTopology& topology, const LiberaCpuParticleSnapshot* particles,
    std::uint32_t count)
{
    using ribbon_topology_edges_detail::Seat;
    const auto& starts = topology.surfaceStarts;
    if (starts.size() < 2) return;
    const auto points = static_cast<std::uint32_t>(starts.size() - 1);
    auto seats = std::vector<Seat>{};
    seats.reserve(count);
    for (auto index = 0u; index < count; ++index)
    {
        const auto id = particles[index].id;
        if (topology.surfaceOwn)
        {
            const auto place = static_cast<std::uint32_t>(id & 0xffffffffu);
            if (place >= 1 && place <= points) seats.push_back({0, place - 1, index});
        }
        // The place that Point Set Sample gives a Particle ID (they count from 1, and the last of a round wraps to the first point).
        else if (id >= 1) seats.push_back({(id - 1) / points, static_cast<std::uint32_t>(id % points), index});
    }
    std::sort(seats.begin(), seats.end());
    auto strip = std::vector<LiberaRibbonStripPoint>(2);
    const auto end = [&topology](const LiberaCpuParticleSnapshot& particle) {
        return stripPoint(topology, {particle.position[0], particle.position[1], particle.position[2],
            static_cast<float>(particle.size[0]), static_cast<float>(particle.color[0]), static_cast<float>(particle.color[1]),
            static_cast<float>(particle.color[2]), static_cast<float>(particle.color[3])}, particle.id);
    };
    for (auto seat = std::size_t{}; seat < seats.size(); ++seat)
    {
        const auto& from = seats[seat];
        // The higher places a corner is joined to rise, so one walk finds all that live.
        auto next = seats.cbegin() + static_cast<std::ptrdiff_t>(seat);
        for (auto row = starts[from.place]; row < starts[from.place + 1]; ++row)
        {
            const auto wanted = Seat{from.round, topology.surfaceTargets[row], 0};
            next = std::lower_bound(next, seats.cend(), wanted);
            if (next == seats.cend()) break;
            if (next->round != wanted.round || next->place != wanted.place) continue;
            const auto &a = particles[from.particle], &b = particles[next->particle];
            addLink(topology, a.id, b.id);
            strip[0] = end(a);
            strip[1] = end(b);
            ownRandom(topology, strip.data());
            const std::uint64_t ids[2] = {a.id, b.id};
            addStyledStrip(topology, strip, 0, 0, ids);
        }
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_surface(LiberaRibbonTopologyHandle topology, const uint32_t* edges,
    uint32_t count, uint32_t points, uint32_t own)
{
    if (!topology) return LIBERA_INVALID_HANDLE;
    if (topology->desc.rule != LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES || (count && !edges) || own > 1) return LIBERA_INVALID_ARGUMENT;
    for (auto index = std::size_t{}; index < count; ++index)
        if (edges[index * 2] >= edges[index * 2 + 1] || edges[index * 2 + 1] >= points) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto starts = std::vector<std::uint32_t>(std::size_t{points} + 1);
        for (auto index = std::size_t{}; index < count; ++index) ++starts[std::size_t{edges[index * 2]} + 1];
        for (auto place = std::size_t{1}; place < starts.size(); ++place) starts[place] += starts[place - 1];
        auto targets = std::vector<std::uint32_t>(count);
        auto next = std::vector<std::uint32_t>(starts.begin(), starts.end() - 1);
        for (auto index = std::size_t{}; index < count; ++index) targets[next[edges[index * 2]]++] = edges[index * 2 + 1];
        for (auto place = std::size_t{}; place < points; ++place)
            std::sort(targets.begin() + starts[place], targets.begin() + starts[place + 1]);
        topology->surfaceStarts = std::move(starts);
        topology->surfaceTargets = std::move(targets);
        topology->surfaceOwn = own != 0;
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
}
