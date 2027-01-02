#include "liberafx/LiberaFX.h"
#include "LbRibbonInterpolate.h"
#include "LbRibbonTopologyInternal.h"
#include "LbRibbonTrail.h"
#include "liberafx/engine/Math/LbRandom.generated.h"
#include "liberafx/engine/Renderer/LbRibbonUv.h"
#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <map>
#include <new>
#include <unordered_map>
#include <vector>

namespace ribbon_topology_detail {

auto finiteValue(double value) -> bool
{
    return std::isfinite(value) && std::abs(value) <= FLT_MAX;
}

auto point(const LiberaCpuParticleSnapshot& particle) -> LiberaRibbonPoint
{
    return {static_cast<float>(particle.position[0]), static_cast<float>(particle.position[1]),
        static_cast<float>(particle.position[2]), static_cast<float>(particle.size[0]),
        static_cast<float>(particle.color[0]), static_cast<float>(particle.color[1]),
        static_cast<float>(particle.color[2]), static_cast<float>(particle.color[3])};
}

auto sourced(const LiberaRibbonTopology& topology, const LiberaCpuParticleSnapshot& particle) -> LiberaRibbonStripPoint
{
    return liberafx::ribbon_topology::stripPoint(topology, point(particle), particle.id);
}

auto validParticle(const LiberaCpuParticleSnapshot& particle) -> bool
{
    return finiteValue(particle.position[0]) && finiteValue(particle.position[1]) && finiteValue(particle.position[2]) &&
        finiteValue(particle.size[0]) && particle.size[0] >= 0 && finiteValue(particle.color[0]) &&
        finiteValue(particle.color[1]) && finiteValue(particle.color[2]) && finiteValue(particle.color[3]);
}

auto distance(const LiberaRibbonPoint& a, const LiberaRibbonPoint& b) -> double
{
    const auto x = static_cast<double>(a.x) - b.x, y = static_cast<double>(a.y) - b.y, z = static_cast<double>(a.z) - b.z;
    return std::sqrt(x * x + y * y + z * z);
}

// Strips longer than the generator's limit continue in a new strip that repeats the joint (its U origin moves on by
// the length before the joint).
// #186: only a ring that fits one strip stays closed.
void addStrip(LiberaRibbonTopology& topology, const LiberaRibbonStripPoint* points, std::size_t count, double origin,
    std::uint32_t flags = 0)
{
    if (count < 2) return;
    topology.origins.resize(topology.starts.size());
    topology.flags.resize(topology.starts.size());
    if (count > LIBERA_RIBBON_MAX_POINTS) flags &= ~static_cast<std::uint32_t>(LIBERA_RIBBON_STRIP_CLOSED);
    for (auto first = std::size_t{}; first + 1 < count; first += LIBERA_RIBBON_MAX_POINTS - 1)
    {
        const auto length = std::min<std::size_t>(LIBERA_RIBBON_MAX_POINTS, count - first);
        topology.starts.push_back(static_cast<std::uint32_t>(topology.points.size()));
        topology.origins.push_back(origin);
        topology.flags.push_back(flags);
        topology.points.insert(topology.points.end(), points + first, points + first + length);
        if (!topology.values.empty())
            for (auto index = first; index < first + length; ++index) topology.sources.push_back(points[index].source);
        for (auto index = first + 1; index < first + length; ++index) origin += distance(points[index - 1], points[index]);
    }
}

auto lerp(double a, double b, double t) -> double { return a + (b - a) * t; }

void addStyledRun(LiberaRibbonTopology& topology, const std::vector<LiberaRibbonStripPoint>& input, double origin,
    std::uint32_t flags = 0);

} // namespace ribbon_topology_detail
using namespace ribbon_topology_detail;

namespace ribbon_topology_detail {
void addFilteredStrip(LiberaRibbonTopology& topology, const std::vector<LiberaRibbonStripPoint>& input, double origin,
    std::uint32_t flags);
auto isBroken(const LiberaRibbonTopology& topology, std::uint64_t a, std::uint64_t b) -> bool
{
    const auto pair = std::array<std::uint64_t, 2>{std::min(a, b), std::max(a, b)};
    return std::binary_search(topology.broken.begin(), topology.broken.end(), pair);
}
} // namespace ribbon_topology_detail

void liberafx::ribbon_topology::addStyledStrip(LiberaRibbonTopology& topology, const std::vector<LiberaRibbonStripPoint>& input,
    double origin, std::uint32_t flags, const std::uint64_t* ids)
{
    const auto count = input.size();
    if (topology.broken.empty() || !ids || count < 2)
    {
        addFilteredStrip(topology, input, origin, flags);
        return;
    }
    const auto closed = (flags & LIBERA_RIBBON_STRIP_CLOSED) != 0 && count >= 3;
    const auto cutAfter = [&](std::size_t index) { return isBroken(topology, ids[index % count], ids[(index + 1) % count]); };
    auto cut = std::size_t{};
    while (cut < count && !cutAfter(cut)) ++cut; // the last pair joins the last point to the first (a ring, or Loop)
    if (cut == count)
    {
        addFilteredStrip(topology, input, origin, flags);
        return;
    }
    // A ring starts after its first cut, so the runs go over its seam.
    const auto first = closed ? cut + 1 : 0;
    flags = LIBERA_RIBBON_STRIP_TORN;
    auto& run = topology.scratch.torn;
    run.clear();
    auto runOrigin = origin;
    for (auto step = std::size_t{}; step < count; ++step)
    {
        const auto index = (first + step) % count;
        if (!run.empty()) origin += distance(run.back(), input[index]);
        run.push_back(input[index]);
        if (step + 1 < count && !cutAfter(index)) continue;
        addFilteredStrip(topology, run, runOrigin, flags);
        // Tile (World) U goes on over the gap as if the link were there.
        if (step + 1 < count) origin += distance(input[index], input[(index + 1) % count]);
        runOrigin = origin;
        run.clear();
    }
}

// The filter length splits a strip where a segment is longer; each run is styled on its own.
void ribbon_topology_detail::addFilteredStrip(LiberaRibbonTopology& topology, const std::vector<LiberaRibbonStripPoint>& input,
    double origin, std::uint32_t flags)
{
    if (input.size() < 2) return;
    const auto closed = (flags & LIBERA_RIBBON_STRIP_CLOSED) != 0 && input.size() >= 3;
    if (!closed) flags &= ~static_cast<std::uint32_t>(LIBERA_RIBBON_STRIP_CLOSED);
    auto longest = 0.0;
    for (auto index = std::size_t{1}; index <= input.size(); ++index)
        if (index < input.size() || closed) longest = std::max(longest, distance(input[index - 1], input[index % input.size()]));
    if (!(topology.desc.filterLength > 0) || longest <= topology.desc.filterLength)
    {
        // #451: the renderer's Loop would add a link from the last point to the first; the Filter drops that one too.
        if (!closed && topology.desc.filterLength > 0 && input.size() >= 3 &&
            distance(input.back(), input.front()) > topology.desc.filterLength)
            flags |= LIBERA_RIBBON_STRIP_TORN;
        addStyledRun(topology, input, origin, flags);
        return;
    }
    // A strip the Filter cuts is drawn as its open runs, a ring (#186) and with the renderer's Loop (#451) too.
    flags = LIBERA_RIBBON_STRIP_TORN;
    auto& run = topology.scratch.filtered;
    run.clear();
    auto runOrigin = origin; // a run's U origin is the length along the strip to its first point
    for (const auto& next : input)
    {
        if (!run.empty())
        {
            const auto step = distance(run.back(), next);
            origin += step;
            if (step > topology.desc.filterLength)
            {
                addStyledRun(topology, run, runOrigin, flags);
                run.clear();
                runOrigin = origin;
            }
        }
        run.push_back(next);
    }
    addStyledRun(topology, run, runOrigin, flags);
}

namespace ribbon_topology_detail {

using liberafx::ribbon_topology::addStyledStrip;

// The points between the points (#409), then the taper along the strip (head = last point).
void addStyledRun(LiberaRibbonTopology& topology, const std::vector<LiberaRibbonStripPoint>& input, double origin,
    std::uint32_t flags)
{
    if (input.size() < 2) return;
    const auto& desc = topology.desc;
    const auto closed = (flags & LIBERA_RIBBON_STRIP_CLOSED) != 0;
    const auto pieces = desc.subdivisions;
    // The renderer's Loop closes this strip when it draws it, so its closing link gets pieces too. A strip too long for one
    // piece of the generator is cut and never becomes a ring.
    const auto looped = !closed && desc.loop != 0 && (flags & LIBERA_RIBBON_STRIP_TORN) == 0 && pieces > 1 &&
        input.size() * pieces <= LIBERA_RIBBON_MAX_POINTS && liberafx::ribbon_interpolate::canClose(input);
    auto& points = topology.scratch.smooth;
    if (pieces > 1) liberafx::ribbon_interpolate::interpolate(input, desc.curve, pieces, closed || looped, points);
    else points = input;
    if (desc.tailWidth != 1 || desc.tailAlpha != 1)
    {
        // Loop: the tail runs along the strip itself; the closing link goes back from the head's value to the tail's.
        const auto count = looped ? std::min(points.size(), (input.size() - 1) * pieces + 1) : points.size();
        auto& lengths = topology.scratch.lengths;
        lengths.assign(count, 0.0);
        for (auto index = count - 1; index-- > 0;)
            lengths[index] = lengths[index + 1] + distance(points[index], points[index + 1]);
        const auto total = lengths.front();
        for (auto index = std::size_t{}; index < count; ++index)
        {
            // along: head (last point) 0 -> tail (first point) 1; without length, by index.
            const auto along = total > 0 ? lengths[index] / total
                : 1.0 - static_cast<double>(index) / static_cast<double>(count - 1);
            points[index].width = static_cast<float>(points[index].width * lerp(1, desc.tailWidth, along));
            points[index].a = static_cast<float>(points[index].a * lerp(1, desc.tailAlpha, along));
        }
        for (auto index = count; index < points.size(); ++index)
        {
            const auto t = static_cast<double>(index - (count - 1)) / pieces;
            points[index].width = static_cast<float>(lerp(points[count - 1].width, points[0].width, t));
            points[index].a = static_cast<float>(lerp(points[count - 1].a, points[0].a, t));
        }
    }
    addStrip(topology, points.data(), points.size(), origin, flags);
}

void rebuildChain(LiberaRibbonTopology& topology, const std::vector<LiberaCpuParticleSnapshot>& ordered)
{
    auto& strip = topology.scratch.strip;
    auto& ids = topology.scratch.ids;
    strip.clear();
    ids.clear();
    auto flags = std::uint32_t{}; // #451: the strips of a chain that maxSegment cut stay open with the renderer's Loop
    // Lines of trailPoints births each: who is not alive leaves a gap and moves nobody into another line. A line that is not
    // full (still growing, or cut) stays open with Loop.
    const auto line = topology.desc.trailPoints;
    const auto lineOf = [&](std::uint64_t id) { return (static_cast<std::uint32_t>(id) - 1u) / line; };
    const auto add = [&] {
        addStyledStrip(topology, strip, 0, line == 0 ? flags : strip.size() == line ? 0u : std::uint32_t{LIBERA_RIBBON_STRIP_TORN}, ids.data());
    };
    for (auto index = std::size_t{}; index < ordered.size(); ++index)
    {
        const auto next = sourced(topology, ordered[index]);
        const auto far = !strip.empty() && topology.desc.maxSegment > 0 && distance(strip.back(), next) > topology.desc.maxSegment;
        if (far || (!strip.empty() && line != 0 && lineOf(ids.back()) != lineOf(ordered[index].id)))
        {
            flags = LIBERA_RIBBON_STRIP_TORN;
            add();
            strip.clear();
            ids.clear();
        }
        if (!strip.empty()) liberafx::ribbon_topology::addLink(topology, ordered[index - 1].id, ordered[index].id);
        strip.push_back(next);
        ids.push_back(ordered[index].id);
    }
    add();
}

// #183: two points closer than float rounding of their coordinates (a ring's seam is computed twice, at 0 and 2 pi).
auto samePlace(const LiberaRibbonPoint& a, const LiberaRibbonPoint& b) -> bool
{
    const auto scale = std::max({1.0, std::fabs(static_cast<double>(a.x)), std::fabs(static_cast<double>(a.y)),
        std::fabs(static_cast<double>(a.z))});
    return distance(a, b) <= 1e-5 * scale;
}

// #183 Point Order: the points in id order (a Point Set's own order, Sort Points); a new strip starts where the id's
// high word (the strip Sort Points gave the point) changes. A point at the same place as the one before it (samePlace,
// a seam) is joined once. Particles have no strips (ids below 2^32): they make one strip in birth order.
// Closed: the strip is a ring (#186's strip flag). A last point at the first one's place (a circle's seam point) is
// that seam, so it is dropped before the strip is added.
// ids: the strip's point ids (#193 links: consecutive points, and the last to the first of a closed strip).
void addPointOrderStrip(LiberaRibbonTopology& topology, std::vector<LiberaRibbonStripPoint>& strip, std::vector<std::uint64_t>& ids)
{
    if (topology.desc.closed != 0 && strip.size() > 2 && samePlace(strip.back(), strip.front()))
    {
        strip.pop_back();
        ids.pop_back();
    }
    for (auto index = std::size_t{1}; index < ids.size(); ++index)
        liberafx::ribbon_topology::addLink(topology, ids[index - 1], ids[index]);
    if (topology.desc.closed == 0)
    {
        addStyledStrip(topology, strip, 0, 0, ids.data());
        return;
    }
    if (ids.size() > 2) liberafx::ribbon_topology::addLink(topology, ids.back(), ids.front());
    addStyledStrip(topology, strip, 0, LIBERA_RIBBON_STRIP_CLOSED, ids.data());
}

void rebuildPointOrder(LiberaRibbonTopology& topology, const std::vector<LiberaCpuParticleSnapshot>& ordered)
{
    auto& strip = topology.scratch.strip;
    auto& ids = topology.scratch.ids;
    strip.clear();
    ids.clear();
    auto current = std::uint64_t{};
    for (const auto& particle : ordered)
    {
        const auto key = particle.id >> 32;
        if (!strip.empty() && key != current)
        {
            addPointOrderStrip(topology, strip, ids);
            strip.clear();
            ids.clear();
        }
        current = key;
        const auto next = sourced(topology, particle);
        if (!strip.empty() && samePlace(strip.back(), next)) continue;
        strip.push_back(next);
        ids.push_back(particle.id);
    }
    addPointOrderStrip(topology, strip, ids);
}

void rebuildRadial(LiberaRibbonTopology& topology, const std::vector<LiberaCpuParticleSnapshot>& ordered)
{
    auto& strip = topology.scratch.strip;
    strip.assign(2, {});
    for (const auto& particle : ordered)
    {
        strip[1] = sourced(topology, particle);
        strip[0] = strip[1];
        strip[0].x = topology.desc.centerX;
        strip[0].y = topology.desc.centerY;
        strip[0].z = topology.desc.centerZ;
        addStyledStrip(topology, strip);
    }
}

// Neighbours (rules 3-5): of the particles within radius that may join it (mayJoin), each particle's maxNeighbors nearest, made symmetric.
// A uniform grid of radius-sized cells keeps the search local. Particles are in spawn order.
// Distances are binary32, as the topology kernels compute them (GpuTopology.lsl: distance() on float positions), so
// the radius test and the nearest-first ties (lower spawn index first) pick the same lists on the CPU and on compute.
// Two searches come of this: a topology that asks nothing but the radius has no other test in its inner loop (#524).
template <typename MayJoin>
auto searchNeighbours(LiberaRibbonTopology& topology, const std::vector<LiberaCpuParticleSnapshot>& particles, const MayJoin& mayJoin)
    -> const liberafx::ribbon_topology::Neighbours&
{
    using Link = liberafx::ribbon_topology::Neighbours::Link;
    const auto radius = static_cast<float>(topology.desc.radius);
    auto& grid = topology.scratch.grid;
    auto& candidates = topology.scratch.candidates;
    auto& chosen = topology.scratch.chosen;
    auto& links = topology.scratch.neighbours.links;
    auto& starts = topology.scratch.neighbours.starts;
    grid.build(particles, topology.desc.radius);
    chosen.clear();
    starts.assign(particles.size() + 2, 0);
    for (auto index = 0u; index < particles.size(); ++index)
    {
        const auto& p = particles[index].position;
        candidates.clear();
        grid.visitNear(particles[index], [&](std::uint32_t other) {
            if (other == index) return;
            const auto& q = particles[other].position;
            const float dx = p[0] - q[0], dy = p[1] - q[1], dz = p[2] - q[2];
            const float squared = dx * dx + dy * dy + dz * dz;
            const float d = std::sqrt(squared);
            if (d <= radius && mayJoin(index, other, d)) candidates.push_back({d, other});
        });
        const auto keep = std::min<std::size_t>(topology.desc.maxNeighbors, candidates.size());
        std::partial_sort(candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(keep), candidates.end());
        for (auto n = std::size_t{}; n < keep; ++n)
        {
            const auto [d, other] = candidates[n];
            chosen.push_back({index, other, d});
            ++starts[std::size_t{index} + 2];
            ++starts[std::size_t{other} + 2];
        }
    }
    // Both ends of a link get it. starts[i + 1] is where particle i's next one goes, and its end when all are there.
    for (auto index = std::size_t{2}; index < starts.size(); ++index) starts[index] += starts[index - 1];
    links.resize(chosen.size() * 2);
    for (const auto& [from, to, d] : chosen)
    {
        links[starts[std::size_t{from} + 1]++] = {from, to, d};
        links[starts[std::size_t{to} + 1]++] = {to, from, d};
    }
    // Two that chose each other have it twice, with the same distance.
    auto end = std::size_t{};
    for (auto index = std::size_t{}, first = std::size_t{}; index < particles.size(); ++index)
    {
        const auto last = std::size_t{starts[index + 1]};
        std::sort(links.begin() + static_cast<std::ptrdiff_t>(first), links.begin() + static_cast<std::ptrdiff_t>(last),
            [](const Link& a, const Link& b) { return a.to < b.to; });
        starts[index] = static_cast<std::uint32_t>(end);
        for (; first < last; ++first)
            if (end == starts[index] || links[end - 1].to != links[first].to) links[end++] = links[first];
    }
    starts[particles.size()] = static_cast<std::uint32_t>(end);
    links.resize(end);
    return topology.scratch.neighbours;
}

auto neighbourEdges(LiberaRibbonTopology& topology, const std::vector<LiberaCpuParticleSnapshot>& particles)
    -> const liberafx::ribbon_topology::Neighbours&
{
    if (topology.desc.joinGroup == 0 && !(topology.desc.minDistance > 0))
        return searchNeighbours(topology, particles, [](std::uint32_t, std::uint32_t, float) { return true; });
    return searchNeighbours(topology, particles,
        [&](std::uint32_t index, std::uint32_t other, float d) { return liberafx::ribbon_topology::mayJoin(topology, index, other, d); });
}

// The particles by id, in the scratch of the update.
auto byId(LiberaRibbonTopology& topology, const LiberaCpuParticleSnapshot* particles, std::uint32_t count)
    -> const std::vector<LiberaCpuParticleSnapshot>&
{
    auto& ordered = topology.scratch.ordered;
    ordered.assign(particles, particles + count);
    std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    return ordered;
}

// Each neighbour pair once, older particle at the tail; colours from `colors` when given.
void addPairs(LiberaRibbonTopology& topology, const std::vector<LiberaCpuParticleSnapshot>& particles,
    const liberafx::ribbon_topology::Neighbours& edges, const std::vector<std::array<double, 4>>* colors)
{
    auto& strip = topology.scratch.strip;
    strip.assign(2, {});
    for (auto index = 0u; index < particles.size(); ++index)
        for (const auto& [from, other, d] : edges[index])
        {
            if (other <= index) continue;
            liberafx::ribbon_topology::addLink(topology, particles[index].id, particles[other].id);
            strip[0] = sourced(topology, particles[index]);
            strip[1] = sourced(topology, particles[other]);
            if (colors)
                for (auto end = 0; end < 2; ++end)
                {
                    const auto& c = (*colors)[end ? other : index];
                    strip[end].r = static_cast<float>(c[0]); strip[end].g = static_cast<float>(c[1]);
                    strip[end].b = static_cast<float>(c[2]); strip[end].a = static_cast<float>(c[3]);
                }
            liberafx::ribbon_topology::ownRandom(topology, strip.data());
            const std::uint64_t ids[2] = {particles[index].id, particles[other].id};
            addStyledStrip(topology, strip, 0, 0, ids);
        }
}

void rebuildSpatial(LiberaRibbonTopology& topology, const std::vector<LiberaCpuParticleSnapshot>& particles)
{
    addPairs(topology, particles, neighbourEdges(topology, particles), nullptr);
}

void rebuildShortestPath(LiberaRibbonTopology& topology, const std::vector<LiberaCpuParticleSnapshot>& particles)
{
    if (particles.empty()) return;
    const auto& desc = topology.desc;
    const auto& edges = neighbourEdges(topology, particles);
    // binary32 path sums, as the compute relaxation (GpuTopology.lsl RelaxMain/BuildPairs): float addition is
    // monotonic, so Dijkstra here and the relaxation there reach the same sums and, with the lower index on ties, the
    // same previous particle.
    constexpr auto unreached = std::numeric_limits<float>::infinity();
    auto& distances = topology.scratch.distances;
    distances.assign(particles.size(), unreached);
    auto& previous = topology.scratch.previous;
    previous.assign(particles.size(), UINT32_MAX);
    using Item = std::pair<float, std::uint32_t>;
    auto& queue = topology.scratch.queue; // a heap, the nearest on top
    queue.clear();
    distances[0] = 0;
    queue.push_back({0.0f, 0u});
    while (!queue.empty())
    {
        const auto [d, index] = queue.front();
        std::pop_heap(queue.begin(), queue.end(), std::greater<Item>{});
        queue.pop_back();
        if (d > distances[index]) continue;
        for (const auto& [from, other, length] : edges[index])
        {
            const float next = d + (desc.metric == 1 ? 1.0f : static_cast<float>(length));
            if (desc.maxDistance > 0 && next > static_cast<float>(desc.maxDistance)) continue;
            if (next < distances[other] || (next == distances[other] && index < previous[other]))
            {
                distances[other] = next;
                previous[other] = index;
                queue.push_back({next, other});
                std::push_heap(queue.begin(), queue.end(), std::greater<Item>{});
            }
        }
    }
    auto range = static_cast<double>(desc.maxDistance);
    if (!(range > 0))
        for (const auto d : distances) if (d != unreached) range = std::max(range, static_cast<double>(d));
    auto influence = [&](double d) {
        if (desc.falloff == 0 || !(range > 0)) return 1.0;
        const auto t = std::clamp(1.0 - d / range, 0.0, 1.0);
        return desc.falloff == 1 ? t : t * t * (3 - 2 * t);
    };
    auto& strip = topology.scratch.strip;
    strip.assign(2, {});
    for (auto index = 1u; index < particles.size(); ++index)
    {
        if (previous[index] == UINT32_MAX) continue;
        liberafx::ribbon_topology::addLink(topology, particles[previous[index]].id, particles[index].id);
        strip[0] = sourced(topology, particles[previous[index]]);
        strip[1] = sourced(topology, particles[index]);
        strip[0].a = static_cast<float>(strip[0].a * influence(distances[previous[index]]));
        strip[1].a = static_cast<float>(strip[1].a * influence(distances[index]));
        liberafx::ribbon_topology::ownRandom(topology, strip.data());
        const std::uint64_t ids[2] = {particles[previous[index]].id, particles[index].id};
        addStyledStrip(topology, strip, 0, 0, ids);
    }
}

void rebuildPropagation(LiberaRibbonTopology& topology, const std::vector<LiberaCpuParticleSnapshot>& particles)
{
    const auto& desc = topology.desc;
    const auto& edges = neighbourEdges(topology, particles);
    auto& values = topology.scratch.values;
    values.resize(particles.size());
    for (auto index = std::size_t{}; index < particles.size(); ++index)
        for (auto c = 0; c < 4; ++c) values[index][c] = particles[index].color[c];
    auto& next = topology.scratch.nextValues;
    next = values;
    for (auto pass = 0u; pass < desc.passes; ++pass)
    {
        for (auto index = std::size_t{}; index < particles.size(); ++index)
        {
            auto count = 0u;
            auto aggregate = std::array<double, 4>{};
            auto add = [&](const std::array<double, 4>& value) {
                for (auto c = 0; c < 4; ++c)
                    aggregate[c] = count == 0 ? value[c]
                        : desc.aggregate == 1 ? std::max(aggregate[c], value[c])
                        : desc.aggregate == 2 ? std::min(aggregate[c], value[c]) : aggregate[c] + value[c];
                ++count;
            };
            if (desc.includeSelf) add(values[index]);
            for (const auto& edge : edges[index]) add(values[edge.to]);
            if (count == 0) { next[index] = values[index]; continue; }
            if (desc.aggregate == 0) for (auto& value : aggregate) value /= count;
            for (auto c = 0; c < 4; ++c)
            {
                const auto mixed = lerp(values[index][c], aggregate[c], desc.blendWeight);
                next[index][c] = std::clamp(mixed, -static_cast<double>(FLT_MAX), static_cast<double>(FLT_MAX));
            }
        }
        values.swap(next);
    }
    addPairs(topology, particles, edges, &values);
}

void rebuildSequential(LiberaRibbonTopology& topology, const std::vector<LiberaCpuParticleSnapshot>& particles)
{
    auto& strip = topology.scratch.strip;
    auto& ids = topology.scratch.ids;
    strip.clear();
    ids.clear();
    for (auto index = std::size_t{}; index < particles.size(); ++index)
    {
        auto p = sourced(topology, particles[index]);
        // red (oldest) -> green -> blue (newest)
        const auto t = particles.size() > 1 ? static_cast<double>(index) / static_cast<double>(particles.size() - 1) : 0.0;
        p.r = static_cast<float>(std::max(0.0, 1 - 2 * t));
        p.g = static_cast<float>(1 - std::abs(2 * t - 1));
        p.b = static_cast<float>(std::max(0.0, 2 * t - 1));
        if (index > 0) liberafx::ribbon_topology::addLink(topology, particles[index - 1].id, particles[index].id);
        strip.push_back(p);
        ids.push_back(particles[index].id);
    }
    addStyledStrip(topology, strip, 0, 0, ids.data());
}

// #98: the age and life of the particles by rising id, or null when the rule graph reads neither.
auto orderedTiming(LiberaRibbonTopology& topology, const LiberaCpuParticleSnapshot* particles, std::uint32_t count)
    -> const LiberaCpuParticleTiming*
{
    if (!liberafx::ribbon_custom::readsTiming(*topology.custom)) return nullptr;
    auto& rows = topology.scratch.timingRows;
    auto& timing = topology.scratch.timing;
    rows.clear();
    timing.clear();
    for (auto index = 0u; index < count; ++index) rows.emplace_back(particles[index].id, index);
    std::sort(rows.begin(), rows.end());
    for (const auto& row : rows) timing.push_back(topology.timing[row.second]);
    return timing.data();
}

auto rebuildCustom(LiberaRibbonTopology& topology, const std::vector<LiberaCpuParticleSnapshot>& ordered,
    const LiberaCpuParticleTiming* timing, double time) -> bool
{
    auto& segments = topology.scratch.segments;
    if (!liberafx::ribbon_custom::build(*topology.custom, ordered, timing, time, segments)) return false;
    auto& strip = topology.scratch.strip;
    strip.assign(2, {});
    for (const auto& segment : segments)
    {
        liberafx::ribbon_topology::addLink(topology, segment.fromId, segment.toId);
        strip[0] = liberafx::ribbon_topology::stripPoint(topology, segment.from, segment.fromId);
        strip[1] = liberafx::ribbon_topology::stripPoint(topology, segment.to, segment.toId);
        const std::uint64_t ids[2] = {segment.fromId, segment.toId};
        addStyledStrip(topology, strip, 0, 0, ids);
    }
    return true;
}

void rebuildTrails(LiberaRibbonTopology& topology)
{
    auto& strip = topology.scratch.strip;
    for (const auto& pair : topology.trails)
    {
        strip.clear();
        const auto& trail = pair.second;
        auto row = topology.valueStride ? static_cast<std::uint32_t>(topology.values.size() / topology.valueStride) : 0u;
        const auto add = [&](const LiberaRibbonPoint& point) {
            strip.push_back({point, {row, row, 0}});
            if (topology.valueStride) ++row;
        };
        for (const auto& timed : trail.points) add(timed.point);
        if (trail.hasHead) add(trail.head.point);
        topology.values.insert(topology.values.end(), trail.values.begin(), trail.values.end());
        if (trail.hasHead) topology.values.insert(topology.values.end(), trail.headValues.begin(), trail.headValues.end());
        addStyledStrip(topology, strip, pair.second.emitted);
    }
}

// #341: the recorded particle values of a trail's oldest points.
void dropValues(LiberaRibbonTopology::Trail& trail, std::size_t count, std::uint32_t stride)
{
    const auto floats = std::min(count * stride, trail.values.size());
    trail.values.erase(trail.values.begin(), trail.values.begin() + static_cast<std::ptrdiff_t>(floats));
}

// Drops a trail's oldest points, adding the length between them to its emitted length (#149 Tile (World)).
void dropTail(LiberaRibbonTopology::Trail& trail, std::size_t count, std::uint32_t stride)
{
    if (!count) return;
    for (auto index = std::size_t{}; index < count && index + 1 < trail.points.size(); ++index)
        trail.emitted += distance(trail.points[index].point, trail.points[index + 1].point);
    if (count == trail.points.size())
    {
        trail.dropped = trail.points.back().point;
        trail.hasDropped = true;
    }
    trail.points.erase(trail.points.begin(), trail.points.begin() + static_cast<std::ptrdiff_t>(count));
    dropValues(trail, count, stride);
}

// Commits a trail point; after an emptied trail the emitted length runs on from the last point dropped.
void commit(LiberaRibbonTopology::Trail& trail, const LiberaRibbonTimedPoint& next)
{
    if (trail.points.empty() && trail.hasDropped) trail.emitted += distance(trail.dropped, next.point);
    trail.hasDropped = false;
    trail.points.push_back(next);
}

void updateTrails(LiberaRibbonTopology& topology, double time, const LiberaCpuParticleSnapshot* particles, std::uint32_t count)
{
    if (topology.started && time < topology.lastTime) topology.trails.clear();
    for (auto& pair : topology.trails) pair.second.alive = false;
    const auto cutoff = time - topology.desc.maxAge;
    const auto stride = topology.valueStride;
    for (auto index = 0u; index < count; ++index)
    {
        auto& trail = topology.trails[particles[index].id];
        trail.alive = true;
        // #341: the particle's values now (validated rows in particle order); a point keeps those of its moment.
        const auto* now = stride ? topology.nextValues.data() + static_cast<std::size_t>(index) * stride : nullptr;
        const auto next = LiberaRibbonTimedPoint{time, point(particles[index])};
        // The head follows the particle until it is minDistance from the last committed point.
        trail.hasHead = false;
        if (!trail.points.empty() && trail.points.back().time == time)
        {
            trail.points.back() = next;
            if (now) std::copy_n(now, stride, trail.values.end() - static_cast<std::ptrdiff_t>(stride));
        }
        else if (!trail.points.empty() && topology.desc.minDistance > 0 &&
                 distance(trail.points.back().point, next.point) < topology.desc.minDistance)
        {
            trail.head = next;
            trail.hasHead = true;
            if (now) trail.headValues.assign(now, now + stride);
        }
        else
        {
            if (trail.points.size() == topology.desc.trailPoints) dropTail(trail, 1, stride);
            commit(trail, next);
            if (now) trail.values.insert(trail.values.end(), now, now + stride);
        }
    }
    for (auto it = topology.trails.begin(); it != topology.trails.end();)
    {
        auto& trail = it->second;
        auto& points = trail.points;
        dropTail(trail, static_cast<std::size_t>(std::find_if(points.begin(), points.end(),
            [cutoff](const LiberaRibbonTimedPoint& timed) { return timed.time >= cutoff; }) - points.begin()), stride);
        if (!trail.alive) trail.hasHead = false;
        // #149 Max Length: the tail is cut (interpolated) to the length, the head included.
        auto moved = 0.0;
        const auto cut = liberafx::ribbon_trail::cutToLength(points.data(), static_cast<std::uint32_t>(points.size()),
            trail.hasHead ? &trail.head : nullptr, topology.desc.maxLength, trail.emitted, &moved);
        points.erase(points.begin(), points.begin() + cut);
        dropValues(trail, cut, stride);
        if (stride && moved > 0) // the oldest point moved along its segment: its values too
            liberafx::ribbon_topology::mixValues(trail.values.data(),
                points.size() > 1 ? trail.values.data() + stride : trail.headValues.data(), static_cast<float>(moved), stride,
                trail.values.data());
        // A dead particle's trail shrinks from its tail until it is gone.
        it = points.empty() && !it->second.alive ? topology.trails.erase(it) : std::next(it);
    }
}

// #149: a strip's options with its Tile (World) U origin.
auto optionsOf(const LiberaRibbonTopology& topology, const LiberaRibbonOptions& options, std::size_t strip) -> LiberaRibbonOptions
{
    auto result = options;
    result.uvOrigin = liberafx::ribbon::uvOriginOf(options, strip < topology.origins.size() ? topology.origins[strip] : 0.0);
    return result;
}

auto neighbourRule(std::uint32_t rule) -> bool
{
    return rule == LIBERA_RIBBON_TOPOLOGY_SPATIAL || rule == LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH ||
        rule == LIBERA_RIBBON_TOPOLOGY_PROPAGATION;
}

auto validNeighbourSettings(const LiberaRibbonTopologyDesc& desc) -> bool
{
    const auto neighbours = neighbourRule(desc.rule);
    if (!std::isfinite(desc.filterLength) || desc.filterLength < 0 || desc.filterLength > 1e15) return false;
    if (!neighbours)
        return desc.radius == 0 && desc.maxNeighbors == 0 && desc.joinGroup == 0 && desc.maxDistance == 0 && desc.metric == 0 &&
            desc.falloff == 0 && desc.aggregate == 0 && desc.passes == 0 && desc.blendWeight == 0 && desc.includeSelf == 0;
    if (!std::isfinite(desc.radius) || !(desc.radius > 0) || desc.radius > 1e15 ||
        desc.maxNeighbors < 1 || desc.maxNeighbors > LIBERA_RIBBON_TOPOLOGY_MAX_NEIGHBORS ||
        desc.trailPoints != 0 || desc.maxAge != 0 || desc.maxSegment != 0 || desc.joinGroup > LIBERA_RIBBON_JOIN_SAME_GROUP ||
        !std::isfinite(desc.minDistance) || desc.minDistance < 0 || desc.minDistance > 1e6 ||
        desc.centerX != 0 || desc.centerY != 0 || desc.centerZ != 0)
        return false;
    const auto path = desc.rule == LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH;
    const auto spread = desc.rule == LIBERA_RIBBON_TOPOLOGY_PROPAGATION;
    if (path ? !std::isfinite(desc.maxDistance) || desc.maxDistance < 0 || desc.maxDistance > 1e15 || desc.metric > 1 || desc.falloff > 2
             : desc.maxDistance != 0 || desc.metric != 0 || desc.falloff != 0)
        return false;
    return spread ? desc.aggregate <= 3 && desc.passes >= 1 && desc.passes <= 4 && std::isfinite(desc.blendWeight) &&
            desc.blendWeight >= 0 && desc.blendWeight <= 1 && desc.includeSelf <= 1
        : desc.aggregate == 0 && desc.passes == 0 && desc.blendWeight == 0 && desc.includeSelf == 0;
}

auto validInterpolation(const LiberaRibbonTopologyDesc& desc) -> bool
{
    return desc.subdivisions >= 1 && desc.subdivisions <= LIBERA_RIBBON_TOPOLOGY_MAX_SUBDIVISIONS &&
        desc.curve <= LIBERA_RIBBON_CURVE_LINEAR && (desc.subdivisions > 1 || desc.curve == 0) && desc.loop <= 1;
}

auto validDesc(const LiberaRibbonTopologyDesc& desc) -> bool
{
    if (desc.maxLength != 0 && desc.rule != LIBERA_RIBBON_TOPOLOGY_TRAIL) return false;
    if (desc.closed > 1 || (desc.closed != 0 && desc.rule != LIBERA_RIBBON_TOPOLOGY_POINT_ORDER)) return false;
    if (!validNeighbourSettings(desc)) return false;
    if (neighbourRule(desc.rule)) return desc.maxParticles >= 1 && desc.maxParticles <= LIBERA_RIBBON_TOPOLOGY_MAX_PARTICLES &&
        std::isfinite(desc.tailWidth) && desc.tailWidth >= 0 && desc.tailWidth <= 1e6 &&
        std::isfinite(desc.tailAlpha) && desc.tailAlpha >= 0 && desc.tailAlpha <= 1 &&
        validInterpolation(desc);
    if (desc.maxParticles < 1 || desc.maxParticles > LIBERA_RIBBON_TOPOLOGY_MAX_PARTICLES ||
        !std::isfinite(desc.tailWidth) || desc.tailWidth < 0 || desc.tailWidth > 1e6 ||
        !std::isfinite(desc.tailAlpha) || desc.tailAlpha < 0 || desc.tailAlpha > 1 ||
        !std::isfinite(desc.minDistance) || desc.minDistance < 0 || desc.minDistance > 1e6 ||
        !validInterpolation(desc))
        return false;
    if (desc.rule == LIBERA_RIBBON_TOPOLOGY_RADIAL)
        return desc.trailPoints == 0 && desc.maxAge == 0 && desc.minDistance == 0 && desc.maxSegment == 0 &&
            finiteValue(desc.centerX) && finiteValue(desc.centerY) && finiteValue(desc.centerZ);
    if (desc.centerX != 0 || desc.centerY != 0 || desc.centerZ != 0) return false;
    if (desc.rule == LIBERA_RIBBON_TOPOLOGY_CUSTOM)
        return desc.trailPoints == 0 && desc.maxAge == 0 && desc.minDistance == 0 && desc.maxSegment == 0;
    if (desc.rule == LIBERA_RIBBON_TOPOLOGY_CHAIN || desc.rule == LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL ||
        desc.rule == LIBERA_RIBBON_TOPOLOGY_POINT_ORDER || desc.rule == LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES)
        return (desc.rule == LIBERA_RIBBON_TOPOLOGY_CHAIN ? desc.trailPoints != 1 && desc.trailPoints <= LIBERA_RIBBON_TOPOLOGY_MAX_PARTICLES
                : desc.maxSegment == 0 && desc.trailPoints == 0) && desc.maxAge == 0 && desc.minDistance == 0 &&
            std::isfinite(desc.maxSegment) && desc.maxSegment >= 0;
    return desc.rule == LIBERA_RIBBON_TOPOLOGY_TRAIL && desc.trailPoints >= 2 &&
        desc.trailPoints <= LIBERA_RIBBON_MAX_POINTS && std::isfinite(desc.maxAge) && desc.maxAge > 0 &&
        desc.maxAge <= 1e6 && desc.maxSegment == 0 && std::isfinite(desc.maxLength) && desc.maxLength >= 0 &&
        desc.maxLength <= 1e15;
}

} // namespace ribbon_topology_detail
using namespace ribbon_topology_detail;

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_create(
    const LiberaRibbonTopologyDesc* desc, LiberaRibbonTopologyHandle* output)
{
    if (!output) return LIBERA_INVALID_ARGUMENT;
    *output = nullptr;
    if (!desc || !validDesc(*desc)) return LIBERA_INVALID_ARGUMENT;
    auto* topology = new (std::nothrow) LiberaRibbonTopology{};
    if (!topology) return LIBERA_OUT_OF_MEMORY;
    topology->desc = *desc;
    *output = topology;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_program(
    LiberaRibbonTopologyHandle topology, const void* bytes, uint32_t size)
{
    if (!topology) return LIBERA_INVALID_HANDLE;
    if (topology->desc.rule != LIBERA_RIBBON_TOPOLOGY_CUSTOM || !bytes || size == 0) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto rule = liberafx::ribbon_custom::load(bytes, size);
        if (!rule) return LIBERA_INVALID_ARGUMENT;
        topology->custom = std::move(rule);
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_broken_links(
    LiberaRibbonTopologyHandle topology, const uint64_t* pairs, uint32_t count)
{
    if (!topology) return LIBERA_INVALID_HANDLE;
    if (count && !pairs) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto& broken = topology->broken;
        broken.reserve(count); // without memory the pairs stay as they were
        broken.resize(count);
        for (auto index = 0u; index < count; ++index)
            broken[index] = {std::min(pairs[index * 2], pairs[index * 2 + 1]), std::max(pairs[index * 2], pairs[index * 2 + 1])};
        std::sort(broken.begin(), broken.end());
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}

void LIBERA_INTEROP_CALL libera_ribbon_topology_destroy(LiberaRibbonTopologyHandle topology)
{
    delete topology;
}

void liberafx::ribbon_topology::mixValues(const float* a, const float* b, float t, std::uint32_t stride, float* out)
{
    for (auto lane = 0u; lane < stride; ++lane) out[lane] = lane == 3u ? a[lane] : a[lane] + (b[lane] - a[lane]) * t;
}

void liberafx::ribbon_topology::ownRandom(LiberaRibbonTopology& topology, LiberaRibbonStripPoint* pair)
{
    const auto stride = std::size_t{topology.valueStride};
    if (stride == 0 || topology.values.empty()) return;
    const std::size_t from[2] = {pair[0].source.a * stride, pair[1].source.a * stride};
    if (topology.values[from[0] + 3] == 0 && topology.values[from[1] + 3] == 0) return; // the lane is not in use (a Line Velocity's rows)
    const auto random = liberafx::math::random_rule::LiberaLinkRandom(topology.values[from[0] + 3], topology.values[from[1] + 3]);
    for (auto end = 0u; end < 2; ++end)
    {
        const auto row = topology.values.size();
        topology.values.resize(row + stride);
        std::copy_n(topology.values.begin() + static_cast<std::ptrdiff_t>(from[end]), stride,
            topology.values.begin() + static_cast<std::ptrdiff_t>(row));
        topology.values[row + 3] = random;
        const auto place = static_cast<std::uint32_t>(row / stride);
        pair[end].source = {place, place, 0};
    }
}

void liberafx::ribbon_topology::mapValues(LiberaRibbonTopology& topology, const LiberaCpuParticleSnapshot* particles,
    std::uint32_t count)
{
    topology.valueRows.clear();
    if (topology.nextValues.empty()) return;
    topology.valueRows.reserve(count);
    for (auto index = 0u; index < count; ++index) topology.valueRows.emplace_back(particles[index].id, index);
    std::sort(topology.valueRows.begin(), topology.valueRows.end());
}

void liberafx::ribbon_topology::mapGroups(LiberaRibbonTopology& topology, const LiberaCpuParticleSnapshot* particles,
    std::uint32_t count)
{
    auto& groups = topology.scratch.groups;
    groups.clear();
    if (topology.desc.joinGroup == 0) return;
    groups.reserve(count);
    for (auto index = 0u; index < count; ++index) groups.emplace_back(particles[index].id, topology.groups[index]);
    std::sort(groups.begin(), groups.end());
}

auto liberafx::ribbon_topology::validateParticles(LiberaRibbonTopology& topology,
    const LiberaCpuParticleSnapshot* particles, std::uint32_t count) -> LiberaResult
{
    if (count && !particles) return LIBERA_INVALID_ARGUMENT;
    if (count > topology.desc.maxParticles) return LIBERA_INSUFFICIENT_WORK;
    // Ids that only rise are all different; any other order asks the table.
    auto rising = true;
    for (auto index = 0u; index < count; ++index)
    {
        if (!validParticle(particles[index])) return LIBERA_INVALID_ARGUMENT;
        rising = rising && (index == 0 || particles[index - 1].id < particles[index].id);
    }
    if (!rising)
    {
        topology.uniqueIds.begin(count);
        for (auto index = 0u; index < count; ++index)
            if (!topology.uniqueIds.insert(particles[index].id)) return LIBERA_INVALID_ARGUMENT;
    }
    if (topology.nextValues.size() != static_cast<std::size_t>(count) * topology.valueStride) return LIBERA_INVALID_ARGUMENT;
    if (topology.desc.joinGroup != 0 && topology.groups.size() != count) return LIBERA_INVALID_ARGUMENT;
    if (topology.custom && ribbon_custom::readsTiming(*topology.custom) && topology.timing.size() != count) return LIBERA_INVALID_ARGUMENT;
    return LIBERA_OK;
}

void LIBERA_INTEROP_CALL libera_ribbon_topology_reset(LiberaRibbonTopologyHandle topology)
{
    if (!topology) return;
    liberafx::ribbon_topology::resetCompute(*topology);
    topology->trails.clear();
    topology->broken.clear();
    topology->points.clear();
    topology->starts.clear();
    topology->flags.clear();
    topology->links.clear();
    topology->sources.clear();
    topology->values.clear();
    topology->started = false;
    topology->lastTime = 0;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_update(
    LiberaRibbonTopologyHandle topology, double time, const LiberaCpuParticleSnapshot* particles, uint32_t count)
{
    if (!topology) return LIBERA_INVALID_HANDLE;
    if (!std::isfinite(time)) return LIBERA_INVALID_ARGUMENT;
    try
    {
        const auto valid = liberafx::ribbon_topology::validateParticles(*topology, particles, count);
        if (valid != LIBERA_OK) return valid;
        topology->compute.pending = false;
        topology->scratch.reuse();
        topology->points.clear();
        topology->starts.clear();
        topology->flags.clear();
        topology->links.clear();
        topology->sources.clear();
        liberafx::ribbon_topology::mapValues(*topology, particles, count);
        liberafx::ribbon_topology::mapGroups(*topology, particles, count);
        // A Trail records the particles' values in its points; every other rule's points name the particles' rows.
        if (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_TRAIL) topology->values.clear();
        else topology->values = topology->nextValues;
        if (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_CHAIN)
            rebuildChain(*topology, byId(*topology, particles, count));
        else if (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_POINT_ORDER)
            rebuildPointOrder(*topology, byId(*topology, particles, count));
        else if (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES)
            liberafx::ribbon_topology::rebuildSurface(*topology, particles, count);
        else if (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_RADIAL)
            rebuildRadial(*topology, byId(*topology, particles, count));
        else if (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_SPATIAL)
            rebuildSpatial(*topology, byId(*topology, particles, count));
        else if (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH)
            rebuildShortestPath(*topology, byId(*topology, particles, count));
        else if (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_PROPAGATION)
            rebuildPropagation(*topology, byId(*topology, particles, count));
        else if (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL)
            rebuildSequential(*topology, byId(*topology, particles, count));
        else if (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_CUSTOM)
        {
            if (!topology->custom) return LIBERA_NOT_READY;
            if (!rebuildCustom(*topology, byId(*topology, particles, count), orderedTiming(*topology, particles, count), time))
            {
                topology->points.clear();
                topology->starts.clear();
                return LIBERA_INVALID_ARGUMENT;
            }
        }
        else
        {
            updateTrails(*topology, time, particles, count);
            rebuildTrails(*topology);
        }
        topology->lastTime = time;
        topology->started = true;
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        libera_ribbon_topology_reset(topology);
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_values(
    LiberaRibbonTopologyHandle topology, const float* values, uint32_t count, uint32_t stride)
{
    if (!topology) return LIBERA_INVALID_HANDLE;
    if ((count && stride && !values) || (stride && stride < 4) || stride > LIBERA_RIBBON_TOPOLOGY_MAX_VALUE_FLOATS)
        return LIBERA_INVALID_ARGUMENT;
    const auto floats = static_cast<std::size_t>(count) * stride;
    for (auto index = std::size_t{}; index < floats; ++index)
        if (!std::isfinite(values[index])) return LIBERA_INVALID_ARGUMENT;
    try
    {
        // Recorded rows of another size mean nothing: those trails start again.
        if (topology->valueStride != stride) topology->trails.clear();
        topology->valueStride = stride;
        topology->nextValues.assign(values, values + floats);
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        topology->valueStride = 0;
        topology->nextValues.clear();
        topology->trails.clear();
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_groups(
    LiberaRibbonTopologyHandle topology, const float* groups, uint32_t count)
{
    if (!topology) return LIBERA_INVALID_HANDLE;
    if (topology->desc.joinGroup == 0 || (count && !groups)) return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < count; ++index)
        if (!std::isfinite(groups[index])) return LIBERA_INVALID_ARGUMENT;
    try
    {
        topology->groups.assign(groups, groups + count);
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}

uint32_t LIBERA_INTEROP_CALL libera_ribbon_topology_reads_timing(LiberaRibbonTopologyHandle topology)
{
    return topology && topology->custom && liberafx::ribbon_custom::readsTiming(*topology->custom) ? 1u : 0u;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_timing(
    LiberaRibbonTopologyHandle topology, const LiberaCpuParticleTiming* timing, uint32_t count)
{
    if (!topology) return LIBERA_INVALID_HANDLE;
    if (!libera_ribbon_topology_reads_timing(topology) || (count && !timing)) return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < count; ++index)
        if (!std::isfinite(timing[index].age) || !std::isfinite(timing[index].life)) return LIBERA_INVALID_ARGUMENT;
    try
    {
        topology->timing.assign(timing, timing + count);
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_point_values(
    LiberaRibbonTopologyHandle topology, float* values, uint32_t capacity, uint32_t* floats)
{
    if (!floats) return LIBERA_INVALID_ARGUMENT;
    *floats = 0;
    if (!topology) return LIBERA_INVALID_HANDLE;
    const auto stride = topology->valueStride;
    if (!stride || topology->sources.size() != topology->points.size()) return LIBERA_OK; // no values
    const auto total = static_cast<std::uint64_t>(topology->sources.size()) * stride;
    if (total > UINT32_MAX) return LIBERA_ARITHMETIC_OVERFLOW;
    *floats = static_cast<std::uint32_t>(total);
    if (capacity < total || (total && !values)) return LIBERA_INSUFFICIENT_WORK;
    const auto* rows = topology->values.data();
    for (auto index = std::size_t{}; index < topology->sources.size(); ++index)
    {
        const auto& source = topology->sources[index];
        liberafx::ribbon_topology::mixValues(rows + static_cast<std::size_t>(source.a) * stride,
            rows + static_cast<std::size_t>(source.b) * stride, source.t, stride, values + index * stride);
    }
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_strips(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonPoint** points, uint32_t* pointCount,
    const uint32_t** starts, uint32_t* stripCount)
{
    if (!points || !pointCount || !starts || !stripCount) return LIBERA_INVALID_ARGUMENT;
    *points = nullptr;
    *starts = nullptr;
    *pointCount = *stripCount = 0;
    if (!topology) return LIBERA_INVALID_HANDLE;
    *points = topology->points.data();
    *pointCount = static_cast<uint32_t>(topology->points.size());
    *starts = topology->starts.data();
    *stripCount = static_cast<uint32_t>(topology->starts.size());
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_strip_flags(
    LiberaRibbonTopologyHandle topology, const uint32_t** flags, uint32_t* stripCount)
{
    if (!flags || !stripCount) return LIBERA_INVALID_ARGUMENT;
    *flags = nullptr;
    *stripCount = 0;
    if (!topology) return LIBERA_INVALID_HANDLE;
    try
    {
        topology->flags.resize(topology->starts.size());
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
    *flags = topology->flags.data();
    *stripCount = static_cast<uint32_t>(topology->flags.size());
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_generate(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonOptions* options, uint32_t ribbonMode,
    float widthScale, const float tint[4], LiberaSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LiberaRibbonCounts* counts)
{
    return libera_ribbon_topology_generate_points(topology, nullptr, 0, nullptr, options, ribbonMode, widthScale, tint,
        vertices, vertexCapacity, indices, indexCapacity, counts);
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_generate_points(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals,
    const LiberaRibbonOptions* options, uint32_t ribbonMode, float widthScale, const float tint[4],
    LiberaSpriteVertex* vertices, uint32_t vertexCapacity, uint32_t* indices, uint32_t indexCapacity,
    LiberaRibbonCounts* counts)
{
    return libera_ribbon_topology_generate_strips(topology, points, pointCount, normals, nullptr, options, ribbonMode, 0,
        widthScale, tint, vertices, vertexCapacity, indices, indexCapacity, nullptr, counts);
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_generate_strips(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals,
    const float* widthDirections, const LiberaRibbonOptions* options, uint32_t ribbonMode, uint32_t stripFlags, float widthScale, const float tint[4],
    LiberaSpriteVertex* vertices, uint32_t vertexCapacity, uint32_t* indices, uint32_t indexCapacity,
    float* surfaceNormals, LiberaRibbonCounts* counts)
{
    if (!counts) return LIBERA_INVALID_ARGUMENT;
    *counts = {};
    if (!topology) return LIBERA_INVALID_HANDLE;
    if (points && pointCount != topology->points.size()) return LIBERA_INVALID_ARGUMENT;
    if ((stripFlags & ~static_cast<uint32_t>(LIBERA_RIBBON_STRIP_FLAGS)) != 0) return LIBERA_INVALID_ARGUMENT;
    if (!options || !tint || !finiteValue(widthScale) || widthScale < 0 || ribbonMode > 1 ||
        !finiteValue(tint[0]) || !finiteValue(tint[1]) || !finiteValue(tint[2]) || !finiteValue(tint[3]))
        return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto& scaled = topology->scaled;
        scaled.resize(topology->points.size());
        for (auto index = std::size_t{}; index < scaled.size(); ++index)
        {
            const auto& p = points ? points[index] : topology->points[index];
            const double values[5] = {static_cast<double>(p.width) * widthScale, static_cast<double>(p.r) * tint[0],
                static_cast<double>(p.g) * tint[1], static_cast<double>(p.b) * tint[2], static_cast<double>(p.a) * tint[3]};
            for (const auto value : values) if (!finiteValue(value)) return LIBERA_ARITHMETIC_OVERFLOW;
            scaled[index] = {p.x, p.y, p.z, static_cast<float>(values[0]), static_cast<float>(values[1]),
                static_cast<float>(values[2]), static_cast<float>(values[3]), static_cast<float>(values[4])};
        }
        // One pass over every strip, into the topology's own storage (#487): the length of a strip bounds what it needs.
        const auto strips = topology->starts.size();
        const auto planes = ribbonMode == 1 ? std::size_t{2} : std::size_t{1};
        const auto most = (scaled.size() + strips) * planes;
        if (topology->meshVertices.size() < most * 2) topology->meshVertices.resize(most * 2);
        if (topology->meshIndices.size() < most * 6) topology->meshIndices.resize(most * 6);
        if (surfaceNormals && topology->meshNormals.size() < most * 6) topology->meshNormals.resize(most * 6);
        auto total = std::size_t{}, totalIndices = std::size_t{};
        for (auto strip = std::size_t{}; strip < strips; ++strip)
        {
            const auto first = topology->starts[strip];
            const auto end = strip + 1 < strips ? topology->starts[strip + 1] : static_cast<std::uint32_t>(scaled.size());
            auto part = LiberaRibbonCounts{};
            auto* made = topology->meshIndices.data() + totalIndices;
            const auto result = liberafx::ribbon::writeStrip(scaled.data() + first, end - first,
                liberafx::ribbon::StripAxes{normals, widthDirections}.from(first), optionsOf(*topology, *options, strip), ribbonMode,
                liberafx::ribbon_topology::drawnFlags(stripFlags, liberafx::ribbon_topology::stripFlags(*topology, strip)),
                topology->meshVertices.data() + total, made,
                surfaceNormals ? topology->meshNormals.data() + total * 3 : nullptr, part);
            if (result != LIBERA_OK) return result;
            const auto offset = static_cast<std::uint32_t>(total);
            for (auto index = 0u; index < part.indices; ++index) made[index] += offset;
            total += part.vertices;
            totalIndices += part.indices;
            if (total > UINT32_MAX || totalIndices > UINT32_MAX) return LIBERA_ARITHMETIC_OVERFLOW;
        }
        counts->vertices = static_cast<std::uint32_t>(total);
        counts->indices = static_cast<std::uint32_t>(totalIndices);
        if (total == 0) return LIBERA_OK;
        if (!vertices || !indices || vertexCapacity < total || indexCapacity < totalIndices) return LIBERA_INSUFFICIENT_WORK;
        std::copy_n(topology->meshVertices.data(), total, vertices);
        std::copy_n(topology->meshIndices.data(), totalIndices, indices);
        if (surfaceNormals) std::copy_n(topology->meshNormals.data(), total * 3, surfaceNormals);
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}
