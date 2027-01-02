// #88 Topology backend (docs/design/topology-backend.md): a CPU particle topology built by the gpu-topology kernels.
// Core packs the particles and picks the constants and dispatches; the engine runs them and reads the points back;
// Core sorts the strips into the CPU's order and styles them with the CPU's code, so the result is Parent's.
#include "LbRibbonTopologyInternal.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Renderer/LbRibbonAdapterDefinition.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <new>

namespace ribbon_topology_compute_detail {

constexpr std::uint32_t kIdentify = 1u << 15;          // Build writes each point's source slot (lane y of row 2)
constexpr std::uint32_t kMaxOrdinal = 1u << 24;        // update ordinals stay exact in float
constexpr std::size_t kMaxClock = std::size_t{1} << 20; // updates within Max Age

auto neighbourRule(std::uint32_t rule) -> bool
{
    return rule == LIBERA_RIBBON_TOPOLOGY_SPATIAL || rule == LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH ||
        rule == LIBERA_RIBBON_TOPOLOGY_PROPAGATION;
}

auto bitsOf(float value) -> std::uint32_t
{
    auto bits = std::uint32_t{};
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

// What the kernels read of a CPU particle.
constexpr auto kParticleLayout = liberafx::gpu::gpuParticleLayout(1u << liberafx::gpu::kLbGpuParticleColorSlot);
static_assert(sizeof(LiberaTopologyComputeParticle) == liberafx::gpu::gpuParticleBytes(kParticleLayout), "the C struct is the GPU particle record");

auto record(const LiberaCpuParticleSnapshot& particle, float age, std::uint32_t seed) -> LiberaTopologyComputeParticle
{
    auto values = liberafx::gpu::LbGpuParticleValues{};
    for (auto axis = 0; axis < 3; ++axis) values.position[axis] = static_cast<float>(particle.position[axis]);
    for (auto c = 0; c < 4; ++c) values.color[c] = static_cast<float>(particle.color[c]);
    values.size[0] = static_cast<float>(particle.size[0]);
    values.size[1] = static_cast<float>(particle.size[1]);
    values.age = age;
    values.lifetime = 1; // alive
    values.alive = true;
    values.seed = seed;
    auto r = LiberaTopologyComputeParticle{};
    liberafx::gpu::writeGpuParticle(&r, 0, values, kParticleLayout);
    return r;
}

// Neutral styling: the kernels give the raw particle width and colour; Core styles like the CPU path.
auto baseConstants(std::uint32_t capacity, std::uint32_t rule) -> LiberaTopologyComputeConstants
{
    auto c = LiberaTopologyComputeConstants{};
    c.capacity = capacity;
    c.rule = rule | kIdentify;
    c.particleLayout = kParticleLayout;
    c.planes = 1;
    c.tailWidth = c.tailAlpha = c.widthScale = 1;
    for (auto lane = 0; lane < 4; ++lane) c.tint[lane] = 1;
    return c;
}

void finishFrame(LiberaRibbonTopologyCompute& state, const LiberaTopologyComputeConstants& constants,
    std::uint32_t historyCount, std::uint32_t pointCapacity, bool keepState)
{
    auto& frame = state.frame;
    frame = {};
    frame.structSize = sizeof(LiberaTopologyComputeFrame);
    frame.version = LIBERA_TOPOLOGY_COMPUTE_VERSION;
    frame.constants = constants;
    frame.constants.pointCapacity = pointCapacity;
    frame.constants.segmentCapacity = pointCapacity;
    frame.pointRows[0] = frame.pointRows[5] = frame.pointRows[10] = 1;
    frame.particles = state.particles.data();
    frame.particleCount = constants.capacity;
    frame.historyCount = std::max<std::uint32_t>(historyCount, 1);
    frame.metaCount = std::max<std::uint32_t>(constants.capacity, 1);
    frame.pointCount = std::max<std::uint32_t>(pointCapacity * 3u, 3);
    frame.segmentCount = std::max<std::uint32_t>(pointCapacity, 1);
    frame.counterCount = 16 + 2 * constants.capacity;
    frame.keepState = keepState ? 1u : 0u;
    frame.dispatchCount = constants.capacity ? static_cast<std::uint32_t>(state.dispatches.size()) : 0u;
    frame.dispatches = state.dispatches.data();
    state.pending = true;
}

void dispatch(LiberaRibbonTopologyCompute& state, std::uint32_t kernel, std::uint32_t rule, std::uint32_t repeat = 1)
{
    if (repeat) state.dispatches.push_back({kernel, rule | kIdentify, repeat, 0});
}

void build(LiberaRibbonTopologyCompute& state, std::uint32_t rule)
{
    dispatch(state, LIBERA_TOPOLOGY_KERNEL_COUNT, rule);
    dispatch(state, LIBERA_TOPOLOGY_KERNEL_BUILD, rule);
}

// Rules without history: the live particles in id (spawn) order in slots 0..n-1, slot k with age n-1-k.
auto prepareStateless(LiberaRibbonTopology& topology, const LiberaCpuParticleSnapshot* particles, std::uint32_t count)
    -> std::uint32_t
{
    const auto& desc = topology.desc;
    auto& state = topology.compute;
    if (neighbourRule(desc.rule) && count > LIBERA_TOPOLOGY_COMPUTE_MAX_NEIGHBOUR_PARTICLES)
        return LIBERA_TOPOLOGY_FALLBACK_TOO_MANY_PARTICLES;
    auto order = std::vector<const LiberaCpuParticleSnapshot*>(count);
    for (auto index = 0u; index < count; ++index) order[index] = particles + index;
    std::sort(order.begin(), order.end(), [](const auto* a, const auto* b) { return a->id < b->id; });
    state.particles.resize(count);
    state.slotIds.resize(count);
    for (auto slot = 0u; slot < count; ++slot)
    {
        // #524: these rules do not read the Seed, so it carries the group (-0 is the group 0).
        const auto seed = desc.joinGroup == 0 ? slot + 1 : bitsOf(topology.scratch.groups[slot].second + 0.0f);
        state.particles[slot] = record(*order[slot], static_cast<float>(count - 1 - slot), seed);
        state.slotIds[slot] = order[slot]->id;
    }
    state.dispatches.clear();
    auto constants = baseConstants(count, desc.rule);
    auto pointCapacity = count;
    auto history = 1u;
    switch (desc.rule)
    {
    case LIBERA_RIBBON_TOPOLOGY_CHAIN:
    case LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL:
        constants.maxSegment = desc.rule == LIBERA_RIBBON_TOPOLOGY_CHAIN ? desc.maxSegment : 0.0f;
        break;
    case LIBERA_RIBBON_TOPOLOGY_RADIAL:
        constants.center[0] = desc.centerX;
        constants.center[1] = desc.centerY;
        constants.center[2] = desc.centerZ;
        pointCapacity = 2 * count;
        break;
    default: // the neighbour rules
    {
        constants.trailPoints = desc.maxNeighbors;
        constants.neighbors[0] = desc.radius;
        constants.minDistance = desc.minDistance;
        constants.reset = liberafx::gpu::gpuJoinGroup(desc.joinGroup, liberafx::gpu::kLbGpuParticleSeedSlot, 2);
        history = 18 * count;
        // Each particle keeps at most maxNeighbors; the symmetric union has at most count x maxNeighbors pairs.
        pointCapacity = desc.rule == LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH ? 2 * count : 2 * count * desc.maxNeighbors;
        if (desc.rule == LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH)
        {
            // n-1 passes reach every path, and a pass after the last change does nothing (#650).
            constants.neighbors[1] = desc.maxDistance;
            const auto rule = desc.rule | (desc.metric << 8) | (desc.falloff << 10);
            constants.rule = rule | kIdentify;
            dispatch(state, LIBERA_TOPOLOGY_KERNEL_NEIGHBORS, rule);
            dispatch(state, LIBERA_TOPOLOGY_KERNEL_SEED, rule);
            for (auto pass = 0u; pass + 1 < count; ++pass) dispatch(state, LIBERA_TOPOLOGY_KERNEL_RELAX, rule | (pass << 16));
            build(state, rule);
        }
        else if (desc.rule == LIBERA_RIBBON_TOPOLOGY_PROPAGATION)
        {
            constants.neighbors[2] = desc.blendWeight;
            const auto rule = desc.rule | (desc.aggregate << 12) | (desc.includeSelf << 14);
            constants.rule = rule | kIdentify;
            dispatch(state, LIBERA_TOPOLOGY_KERNEL_NEIGHBORS, rule);
            for (auto pass = 0u; pass < desc.passes; ++pass)
                dispatch(state, LIBERA_TOPOLOGY_KERNEL_RELAX, rule | (pass << 16));
            build(state, rule | (desc.passes << 16)); // the colours of the last pass
        }
        else
        {
            dispatch(state, LIBERA_TOPOLOGY_KERNEL_NEIGHBORS, desc.rule);
            build(state, desc.rule);
        }
        finishFrame(state, constants, history, pointCapacity, false);
        return LIBERA_TOPOLOGY_FALLBACK_NONE;
    }
    }
    build(state, desc.rule);
    finishFrame(state, constants, history, pointCapacity, false);
    return LIBERA_TOPOLOGY_FALLBACK_NONE;
}

auto failTrail(LiberaRibbonTopologyCompute& state, std::uint32_t reason) -> std::uint32_t
{
    state = {};
    state.failed = true;
    state.failure = reason;
    return reason;
}

// Trail: each particle keeps its slot while its trail is drawn; time is the update ordinal (exact).
auto prepareTrail(LiberaRibbonTopology& topology, double time, const LiberaCpuParticleSnapshot* particles,
    std::uint32_t count) -> std::uint32_t
{
    const auto& desc = topology.desc;
    auto& state = topology.compute;
    const auto budget = static_cast<std::uint64_t>(LIBERA_TOPOLOGY_COMPUTE_MAX_TRAIL_POINTS);
    if (static_cast<std::uint64_t>(desc.maxParticles) * desc.trailPoints > budget)
        return LIBERA_TOPOLOGY_FALLBACK_TRAIL_TOO_LARGE;
    if (state.slots.empty())
    {
        const auto slots = std::min<std::uint64_t>(2ull * desc.maxParticles, budget / desc.trailPoints);
        state.slots.resize(static_cast<std::size_t>(slots));
        state.freeSlots.clear();
        for (auto slot = static_cast<std::uint32_t>(slots); slot-- > 0;) state.freeSlots.push_back(slot);
    }
    // Going back in time forgets every trail (as the CPU does).
    if (state.started && time < state.lastTime)
    {
        auto slots = state.slots.size();
        state.slots.assign(slots, {});
        state.freeSlots.clear();
        for (auto slot = static_cast<std::uint32_t>(slots); slot-- > 0;) state.freeSlots.push_back(slot);
        state.slotOf.clear();
        state.clock.clear();
        state.ordinal = 0;
        state.historyValid = false;
    }
    if (state.clock.empty() || state.clock.back().second != time)
    {
        if (state.ordinal + 1 >= kMaxOrdinal) return failTrail(state, LIBERA_TOPOLOGY_FALLBACK_TRAIL_SLOTS_FULL);
        state.clock.push_back({++state.ordinal, time});
    }
    const auto now = state.clock.back().first;
    // The oldest update the CPU keeps: time >= now - Max Age, compared in double.
    const auto cutoff = time - desc.maxAge;
    while (state.clock.front().second < cutoff) state.clock.pop_front();
    if (state.clock.size() > kMaxClock) return failTrail(state, LIBERA_TOPOLOGY_FALLBACK_TRAIL_SLOTS_FULL);
    const auto oldest = state.clock.front().first;
    for (auto& slot : state.slots) slot.alive = false;
    auto fresh = std::vector<std::uint32_t>{};
    for (auto index = 0u; index < count; ++index)
    {
        const auto found = state.slotOf.find(particles[index].id);
        if (found == state.slotOf.end()) { fresh.push_back(index); continue; }
        auto& slot = state.slots[found->second];
        slot.alive = true;
        slot.lastSeen = now;
    }
    // A dead particle's slot is free once every point of its trail is older than Max Age.
    for (auto index = 0u; index < state.slots.size(); ++index)
    {
        auto& slot = state.slots[index];
        if (!slot.used || slot.alive || slot.lastSeen >= oldest) continue;
        state.slotOf.erase(slot.id);
        slot = {};
        state.freeSlots.push_back(index);
    }
    for (const auto index : fresh)
    {
        if (state.freeSlots.empty()) return failTrail(state, LIBERA_TOPOLOGY_FALLBACK_TRAIL_SLOTS_FULL);
        const auto at = state.freeSlots.back();
        state.freeSlots.pop_back();
        auto& slot = state.slots[at];
        slot.used = slot.alive = true;
        slot.id = particles[index].id;
        slot.lastSeen = now;
        slot.seed = ++state.seeds == 0 ? ++state.seeds : state.seeds;
        state.slotOf[slot.id] = at;
    }
    const auto capacity = static_cast<std::uint32_t>(state.slots.size());
    state.particles.assign(capacity, LiberaTopologyComputeParticle{});
    state.slotIds.assign(capacity, 0);
    for (auto index = 0u; index < count; ++index)
    {
        const auto at = state.slotOf[particles[index].id];
        state.particles[at] = record(particles[index], 0.0f, state.slots[at].seed);
    }
    for (auto index = 0u; index < capacity; ++index)
    {
        state.slotIds[index] = state.slots[index].id;
        if (state.slots[index].used && !state.slots[index].alive) state.particles[index].seed = state.slots[index].seed;
    }
    auto constants = baseConstants(capacity, LIBERA_RIBBON_TOPOLOGY_TRAIL);
    constants.trailPoints = desc.trailPoints;
    constants.time = static_cast<float>(now);
    constants.maxAge = static_cast<float>(now - oldest);
    constants.minDistance = desc.minDistance;
    constants.center[3] = desc.maxLength; // #149 Max Length (the Trail rule has no center)
    // #149: U as the raw emitted length (Tile (World), repeat 1, Uv.y 1: unwrapped), so the first point of each strip
    // carries its U origin back to the CPU, which wraps it with the draw's own repeat length.
    constants.uvMode = LIBERA_RIBBON_UV_TILE_WORLD;
    constants.uv[0] = constants.uv[1] = 1.0f;
    constants.reset = state.historyValid ? 0u : 1u;
    state.dispatches.clear();
    dispatch(state, LIBERA_TOPOLOGY_KERNEL_TRAIL, LIBERA_RIBBON_TOPOLOGY_TRAIL);
    build(state, LIBERA_RIBBON_TOPOLOGY_TRAIL);
    finishFrame(state, constants, capacity * desc.trailPoints * 3u, capacity * (desc.trailPoints + 1u), true);
    state.lastTime = time;
    state.started = true;
    return LIBERA_TOPOLOGY_FALLBACK_NONE;
}

struct Strip final {
    std::uint64_t key[2]{};
    std::vector<LiberaRibbonStripPoint> points;
    std::vector<std::uint64_t> ids;
    double origin = 0;
};

auto wordAt(const float* row, int lane) -> std::uint32_t { return bitsOf(row[lane]); }

} // namespace ribbon_topology_compute_detail
using namespace ribbon_topology_compute_detail;

void liberafx::ribbon_topology::resetCompute(LiberaRibbonTopology& topology)
{
    topology.compute = {};
}

const char* LIBERA_INTEROP_CALL libera_topology_fallback_name(uint32_t fallback)
{
    switch (fallback)
    {
    case LIBERA_TOPOLOGY_FALLBACK_NONE: return "None";
    case LIBERA_TOPOLOGY_FALLBACK_NO_COMPUTE: return "NoCompute";
    case LIBERA_TOPOLOGY_FALLBACK_RULE_NOT_ON_COMPUTE: return "RuleNotOnCompute";
    case LIBERA_TOPOLOGY_FALLBACK_TOO_MANY_PARTICLES: return "TooManyParticles";
    case LIBERA_TOPOLOGY_FALLBACK_TRAIL_TOO_LARGE: return "TrailTooLarge";
    case LIBERA_TOPOLOGY_FALLBACK_TRAIL_SLOTS_FULL: return "TrailSlotsFull";
    case LIBERA_TOPOLOGY_FALLBACK_COMPUTE_FAILED: return "ComputeFailed";
    case LIBERA_TOPOLOGY_FALLBACK_PARTICLE_VALUES: return "ParticleValues";
    default: return "Unknown";
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_compute_prepare(LiberaRibbonTopologyHandle topology,
    double time, const LiberaCpuParticleSnapshot* particles, uint32_t count, const LiberaTopologyComputeFrame** outFrame,
    uint32_t* outFallback)
{
    if (!outFrame || !outFallback) return LIBERA_INVALID_ARGUMENT;
    *outFrame = nullptr;
    *outFallback = LIBERA_TOPOLOGY_FALLBACK_NONE;
    if (!topology) return LIBERA_INVALID_HANDLE;
    if (!std::isfinite(time)) return LIBERA_INVALID_ARGUMENT;
    try
    {
        const auto valid = liberafx::ribbon_topology::validateParticles(*topology, particles, count);
        if (valid != LIBERA_OK) return valid;
        auto& state = topology->compute;
        state.pending = false;
        if (state.failed) { *outFallback = state.failure; return LIBERA_OK; }
        // Custom Topology, and the rules that a Point Set decides (#183 Point Order, #479 Surface Edges), have no kernels.
        // The lines of a Chain count births, and here the slots hold only who is alive.
        if (topology->desc.rule >= LIBERA_RIBBON_TOPOLOGY_CUSTOM ||
            (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_CHAIN && topology->desc.trailPoints != 0))
        {
            *outFallback = LIBERA_TOPOLOGY_FALLBACK_RULE_NOT_ON_COMPUTE;
            return LIBERA_OK;
        }
        // #341: the readback of a Trail has no values its points recorded.
        if (topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_TRAIL && topology->valueStride)
        {
            *outFallback = LIBERA_TOPOLOGY_FALLBACK_PARTICLE_VALUES;
            return LIBERA_OK;
        }
        liberafx::ribbon_topology::mapValues(*topology, particles, count);
        liberafx::ribbon_topology::mapGroups(*topology, particles, count);
        const auto reason = topology->desc.rule == LIBERA_RIBBON_TOPOLOGY_TRAIL
            ? prepareTrail(*topology, time, particles, count) : prepareStateless(*topology, particles, count);
        *outFallback = reason;
        if (reason == LIBERA_TOPOLOGY_FALLBACK_NONE) *outFrame = &state.frame;
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        topology->compute = {};
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_compute_complete(LiberaRibbonTopologyHandle topology,
    const LiberaTopologyComputeReadback* readback)
{
    if (!topology) return LIBERA_INVALID_HANDLE;
    auto& state = topology->compute;
    if (!state.pending) return LIBERA_NOT_READY;
    state.pending = false;
    topology->points.clear();
    topology->starts.clear();
    topology->flags.clear();
    topology->sources.clear();
    topology->values.clear();
    const auto& frame = state.frame;
    const auto rule = topology->desc.rule;
    if (frame.dispatchCount == 0) return LIBERA_OK; // no live particles: no strips
    if (!readback || readback->structSize < sizeof(LiberaTopologyComputeReadback) || !readback->counters ||
        readback->counterCount < 1)
        return LIBERA_INVALID_ARGUMENT;
    const auto used = readback->counters[0];
    if (used > frame.constants.pointCapacity || (used && !readback->points) ||
        readback->pointFloats < static_cast<std::uint64_t>(used) * 12u)
        return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto strips = std::vector<Strip>{};
        const auto slots = static_cast<std::uint32_t>(state.slotIds.size());
        for (auto index = 0u; index < used;)
        {
            const auto* row = readback->points + static_cast<std::size_t>(index) * 12u;
            const auto first = wordAt(row + 8, 2), last = wordAt(row + 8, 3);
            if (first != index || last < first || last >= used) return LIBERA_INVALID_ARGUMENT;
            auto strip = Strip{};
            // #149: a trail strip's first U is its emitted length (see prepareTrail).
            if (rule == LIBERA_RIBBON_TOPOLOGY_TRAIL)
            {
                if (!std::isfinite(row[8]) || row[8] < 0) return LIBERA_INVALID_ARGUMENT;
                strip.origin = row[8];
            }
            for (auto point = first; point <= last; ++point)
            {
                const auto* p = readback->points + static_cast<std::size_t>(point) * 12u;
                // The source slot is a float value (exact below 2^24; its bits would be a denormal).
                const auto value = p[9];
                if (!(value >= 0.0f) || !(value < static_cast<float>(slots)) || value != std::floor(value))
                    return LIBERA_INVALID_ARGUMENT;
                const auto slot = static_cast<std::uint32_t>(value);
                strip.points.push_back(liberafx::ribbon_topology::stripPoint(*topology,
                    {p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]}, state.slotIds[slot]));
                strip.ids.push_back(state.slotIds[slot]);
                if (point == first) strip.key[0] = rule == LIBERA_RIBBON_TOPOLOGY_TRAIL ? state.slotIds[slot] : slot;
                if (point == first + 1) strip.key[1] = slot;
            }
            // Shortest Path strips come out by their head (the reached particle).
            if (rule == LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH) strip.key[0] = strip.key[1];
            strips.push_back(std::move(strip));
            index = last + 1;
        }
        std::sort(strips.begin(), strips.end(), [](const Strip& a, const Strip& b) {
            return a.key[0] != b.key[0] ? a.key[0] < b.key[0] : a.key[1] < b.key[1];
        });
        topology->values = topology->nextValues; // #341: each point names its particle's row
        // #451: a chain that does not hold every particle was cut by maxSegment.
        const auto flags = rule == LIBERA_RIBBON_TOPOLOGY_CHAIN && (strips.size() > 1 || used < slots)
            ? static_cast<std::uint32_t>(LIBERA_RIBBON_STRIP_TORN) : 0u;
        if (liberafx::ribbon_adapter::joinsPairs(rule))
            for (auto& strip : strips) liberafx::ribbon_topology::ownRandom(*topology, strip.points.data());
        for (const auto& strip : strips) liberafx::ribbon_topology::
            addStyledStrip(*topology, strip.points, strip.origin, flags, rule == LIBERA_RIBBON_TOPOLOGY_TRAIL ? nullptr : strip.ids.data());
        if (rule == LIBERA_RIBBON_TOPOLOGY_TRAIL) state.historyValid = true;
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        topology->points.clear();
        topology->starts.clear();
        topology->flags.clear();
        return LIBERA_OUT_OF_MEMORY;
    }
}

void LIBERA_INTEROP_CALL libera_ribbon_topology_compute_abandon(LiberaRibbonTopologyHandle topology)
{
    if (!topology) return;
    topology->compute = {};
    topology->compute.failed = true;
    topology->compute.failure = LIBERA_TOPOLOGY_FALLBACK_COMPUTE_FAILED;
    topology->trails.clear();
    topology->started = false;
    topology->lastTime = 0;
}
