#include "LbCpuParticlesInternal.h"
#include "../Math/LbDeterministicMath.h"
#include "../Math/LbRandomMath.h"
#include <algorithm>
#include <cmath>

namespace liberafx::cpu_particle_detail {
constexpr auto neighborCellBound = 1125899906842624.0;

auto neighborCell(double value, double inverseCell) noexcept -> std::int64_t
{
    const auto scaled = std::floor(value * inverseCell);
    if (scaled > neighborCellBound)
    {
        return static_cast<std::int64_t>(neighborCellBound);
    }
    if (scaled < -neighborCellBound)
    {
        return -static_cast<std::int64_t>(neighborCellBound);
    }
    return static_cast<std::int64_t>(scaled);
}

auto neighborHash(std::int64_t cellX, std::int64_t cellY, std::int64_t cellZ) noexcept -> std::uint64_t
{
    auto value = static_cast<std::uint64_t>(cellX) * 0x9E3779B97F4A7C15ull;
    value ^= static_cast<std::uint64_t>(cellY) * 0xC2B2AE3D27D4EB4Full + (value << 6) + (value >> 2);
    value ^= static_cast<std::uint64_t>(cellZ) * 0x165667B19E3779F9ull + (value << 6) + (value >> 2);
    value ^= value >> 33;
    value *= 0xFF51AFD7ED558CCDull;
    value ^= value >> 33;
    return value;
}

// Smallest power-of-two cell not below radius, so one cell ring covers it.
auto neighborExponent(double radius) noexcept -> int
{
    auto exponent = 0;
    const auto mantissa = std::frexp(radius, &exponent);
    if (mantissa == 0.5)
    {
        --exponent;
    }
    return std::max(exponent, -60);
}

void NeighborIndex::reserve(std::size_t capacity)
{
    x.assign(capacity, 0);
    y.assign(capacity, 0);
    z.assign(capacity, 0);
    ids.assign(capacity, 0);
    auto tableSize = std::size_t{16};
    while (tableSize < capacity * 2)
    {
        tableSize *= 2;
    }
    tableMask = tableSize - 1;
    cursor.assign(tableSize, 0);
    for (auto& level : levels)
    {
        level.bucketStart.assign(tableSize + 1, 0);
        level.order.assign(capacity, 0);
    }
    count = 0;
    levelCount = 0;
    cacheValid = false;
}

auto NeighborIndex::capture(const ParticleStorage& storage, std::size_t capacity) noexcept -> Result
{
    ++serial;
    cacheValid = false;
    levelCount = 0;
    count = 0;
    if (capacity > x.size() || capacity > storage.slots)
    {
        return Result::InvalidArgument;
    }
    for (auto slot = std::size_t{}; slot < capacity; ++slot)
    {
        if (!storage.active[slot])
        {
            continue;
        }
        const auto px = storage.position[0][slot];
        const auto py = storage.position[1][slot];
        const auto pz = storage.position[2][slot];
        if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz))
        {
            count = 0;
            return Result::NonFinite;
        }
        x[count] = px;
        y[count] = py;
        z[count] = pz;
        ids[count] = storage.id[slot];
        ++count;
    }
    return Result::Ok;
}

void NeighborIndex::build(NeighborGridLevel& level, int exponent) noexcept
{
    level.exponent = exponent;
    const auto inverseCell = std::ldexp(1.0, -exponent);
    const auto tableSize = tableMask + 1;
    std::fill(level.bucketStart.begin(), level.bucketStart.end(), 0u);
    for (auto entry = std::size_t{}; entry < count; ++entry)
    {
        const auto bucket = neighborHash(neighborCell(x[entry], inverseCell), neighborCell(y[entry], inverseCell),
            neighborCell(z[entry], inverseCell)) & tableMask;
        ++level.bucketStart[bucket + 1];
    }
    for (auto bucket = std::size_t{}; bucket < tableSize; ++bucket)
    {
        level.bucketStart[bucket + 1] += level.bucketStart[bucket];
    }
    std::copy_n(level.bucketStart.begin(), tableSize, cursor.begin());
    // Entries stay in ascending snapshot (slot) order within each bucket.
    for (auto entry = std::size_t{}; entry < count; ++entry)
    {
        const auto bucket = neighborHash(neighborCell(x[entry], inverseCell), neighborCell(y[entry], inverseCell),
            neighborCell(z[entry], inverseCell)) & tableMask;
        level.order[cursor[bucket]++] = static_cast<std::uint32_t>(entry);
    }
}

auto NeighborIndex::query(const double position[3], double radius, double limit,
    std::uint64_t selfId, NeighborResult& result) noexcept -> Result
{
    if (!std::isfinite(radius) || radius <= 0 || radius > maximumRadius)
    {
        return Result::InvalidArgument;
    }
    if (!std::isfinite(limit) || limit < 1 || limit > maximumSearchLimit || std::floor(limit) != limit)
    {
        return Result::InvalidArgument;
    }
    for (auto axis = 0u; axis < 3; ++axis)
    {
        if (!std::isfinite(position[axis]))
        {
            return Result::NonFinite;
        }
    }
    if (cacheValid && cacheSerial == serial && cacheSelf == selfId && cacheRadius == radius &&
        cacheLimit == limit && cachePosition[0] == position[0] && cachePosition[1] == position[1] &&
        cachePosition[2] == position[2])
    {
        result = cacheResult;
        return Result::Ok;
    }
    auto output = NeighborResult{};
    output.nearestDistance = radius;
    output.center = {position[0], position[1], position[2]};
    if (count != 0)
    {
        const auto wanted = neighborExponent(radius);
        auto* level = static_cast<NeighborGridLevel*>(nullptr);
        for (auto index = std::size_t{}; index < levelCount; ++index)
        {
            if (levels[index].exponent == wanted)
            {
                level = &levels[index];
            }
        }
        if (!level && levelCount < maximumLevels)
        {
            level = &levels[levelCount++];
            build(*level, wanted);
        }
        if (!level)
        {
            // Every level is in use this step: reuse the finest coarser grid,
            // otherwise the coarsest finer grid with a wider exact cell ring.
            for (auto index = std::size_t{}; index < levelCount; ++index)
            {
                auto& candidate = levels[index];
                if (candidate.exponent > wanted && (!level || level->exponent < wanted ||
                    candidate.exponent < level->exponent))
                {
                    level = &candidate;
                }
                else if (candidate.exponent < wanted && (!level ||
                    (level->exponent < wanted && candidate.exponent > level->exponent)))
                {
                    level = &candidate;
                }
            }
        }
        const auto inverseCell = std::ldexp(1.0, -level->exponent);
        const auto reach = level->exponent >= wanted ? 1.0 : std::min(std::ceil(radius * inverseCell), maximumSearchLimit);
        const auto steps = static_cast<std::int64_t>(reach);
        const auto queryX = neighborCell(position[0], inverseCell);
        const auto queryY = neighborCell(position[1], inverseCell);
        const auto queryZ = neighborCell(position[2], inverseCell);
        const auto budget = static_cast<std::uint32_t>(limit);
        const auto radiusSquared = radius * radius;
        auto units = std::uint32_t{};
        auto neighbors = std::uint32_t{};
        auto bestSquared = 0.0;
        auto bestId = std::uint64_t{};
        auto sum = std::array<double, 3>{};
        auto exhausted = false;
        for (auto offsetZ = -steps; offsetZ <= steps && !exhausted; ++offsetZ)
        {
            for (auto offsetY = -steps; offsetY <= steps && !exhausted; ++offsetY)
            {
                for (auto offsetX = -steps; offsetX <= steps && !exhausted; ++offsetX)
                {
                    if (units == budget)
                    {
                        exhausted = true;
                        break;
                    }
                    ++units;
                    const auto cellX = queryX + offsetX;
                    const auto cellY = queryY + offsetY;
                    const auto cellZ = queryZ + offsetZ;
                    const auto bucket = neighborHash(cellX, cellY, cellZ) & tableMask;
                    const auto end = level->bucketStart[bucket + 1];
                    for (auto cursorIndex = level->bucketStart[bucket]; cursorIndex < end; ++cursorIndex)
                    {
                        if (units == budget)
                        {
                            exhausted = true;
                            break;
                        }
                        ++units;
                        const auto entry = level->order[cursorIndex];
                        if (neighborCell(x[entry], inverseCell) != cellX || neighborCell(y[entry], inverseCell) != cellY ||
                            neighborCell(z[entry], inverseCell) != cellZ || ids[entry] == selfId)
                        {
                            continue;
                        }
                        const auto deltaX = x[entry] - position[0];
                        const auto deltaY = y[entry] - position[1];
                        const auto deltaZ = z[entry] - position[2];
                        const auto squared = deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ;
                        if (!(squared < radiusSquared))
                        {
                            continue;
                        }
                        ++neighbors;
                        sum[0] += x[entry];
                        sum[1] += y[entry];
                        sum[2] += z[entry];
                        if (neighbors == 1 || squared < bestSquared || (squared == bestSquared && ids[entry] < bestId))
                        {
                            bestSquared = squared;
                            bestId = ids[entry];
                        }
                    }
                }
            }
        }
        output.complete = !exhausted;
        output.count = neighbors;
        output.found = neighbors != 0;
        if (output.found)
        {
            output.nearestId = static_cast<double>(bestId);
            output.nearestDistance = std::sqrt(bestSquared);
            for (auto axis = 0u; axis < 3; ++axis)
            {
                output.center[axis] = sum[axis] / neighbors;
                if (!std::isfinite(output.center[axis]))
                {
                    return Result::NonFinite;
                }
            }
        }
    }
    cacheValid = true;
    cacheSerial = serial;
    cacheSelf = selfId;
    cacheRadius = radius;
    cacheLimit = limit;
    cachePosition = {position[0], position[1], position[2]};
    cacheResult = output;
    result = output;
    return Result::Ok;
}

void PathIndex::reserve(std::size_t capacity)
{
    order.resize(capacity);
    rank.assign(capacity, absent);
    ids.assign(capacity, 0);
    predecessor.assign(capacity, 0);
    distance.resize(capacity);
    segmentBegin.resize(capacity);
    segmentEnd.resize(capacity);
    lastBorn = 0;
    count = 0;
}

void PathIndex::resetLineage() noexcept
{
    std::fill(predecessor.begin(), predecessor.end(), std::uint64_t{});
    std::fill(rank.begin(), rank.end(), absent);
    lastBorn = 0;
    count = 0;
}

auto PathIndex::capture(const ParticleStorage& storage, std::size_t capacity) noexcept -> Result
{
    count = 0;
    const auto slots = std::min({capacity, order.size(), storage.slots});
    for (auto slot = std::size_t{}; slot < slots; ++slot)
    {
        rank[slot] = absent;
        ids[slot] = storage.id[slot];
        if (storage.active[slot])
        {
            order[count++] = static_cast<std::uint32_t>(slot);
        }
    }
    // Spawn IDs are unique within one system lifetime, so this order is total
    // and independent of slot reuse.
    std::sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(count),
        [this](std::uint32_t left, std::uint32_t right)
        {
            return ids[left] < ids[right];
        });
    auto begin = std::size_t{};
    auto total = 0.0;
    const auto closeSegment = [this](std::size_t first, std::size_t end) noexcept
    {
        for (auto index = first; index < end; ++index)
        {
            segmentBegin[index] = static_cast<std::uint32_t>(first);
            segmentEnd[index] = static_cast<std::uint32_t>(end);
        }
    };
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto slot = order[index];
        const auto x = storage.position[0][slot];
        const auto y = storage.position[1][slot];
        const auto z = storage.position[2][slot];
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
        {
            count = 0;
            return Result::NonFinite;
        }
        // Linked only to the particle born immediately before this one; a
        // death or a dead tail between them is a Break, never a reconnection.
        const auto linked = index > 0 && predecessor[slot] != 0 && predecessor[slot] == ids[order[index - 1]];
        if (index > 0 && !linked)
        {
            closeSegment(begin, index);
            begin = index;
            total = 0.0;
        }
        if (linked)
        {
            const auto previous = order[index - 1];
            const auto dx = x - storage.position[0][previous];
            const auto dy = y - storage.position[1][previous];
            const auto dz = z - storage.position[2][previous];
            total += std::sqrt(dx * dx + dy * dy + dz * dz);
            if (!std::isfinite(total))
            {
                count = 0;
                return Result::NonFinite;
            }
        }
        distance[index] = total;
    }
    closeSegment(begin, count);
    // Ranks are published only after the whole path validated, so a failed
    // capture leaves every slot off the path.
    for (auto index = std::size_t{}; index < count; ++index)
    {
        rank[order[index]] = static_cast<std::uint32_t>(index);
    }
    return Result::Ok;
}

auto PathIndex::query(std::size_t slot, std::uint64_t id) const noexcept -> PathResult
{
    auto result = PathResult{};
    if (slot >= rank.size() || rank[slot] == absent || ids[slot] != id)
    {
        return result;
    }
    const auto index = rank[slot];
    const auto first = segmentBegin[index];
    const auto end = segmentEnd[index];
    const auto local = index - first;
    const auto size = end - first;
    result.found = true;
    result.index = static_cast<double>(local);
    result.count = static_cast<double>(size);
    result.normalized = size > 1 ? static_cast<double>(local) / static_cast<double>(size - 1) : 0.0;
    result.distance = distance[index];
    result.length = distance[end - 1];
    result.segmentId = static_cast<double>(ids[order[first]]);
    if (index > first)
    {
        result.previousId = static_cast<double>(ids[order[index - 1]]);
    }
    if (index + 1 < end)
    {
        result.nextId = static_cast<double>(ids[order[index + 1]]);
    }
    return result;
}
// #270: one function per particle operation (the former branches of System::invoke, unchanged), found once per
// operation by particleOperation(); the batch runs every Call through them the same way.
struct System::ParticleOps final
{
    static auto pathPosition(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto collideSceneDepth(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto worldField(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto neighbors(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto lifetimeColor(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto deltaEmitterMatrixRow(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto deltaEmitterPosition(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto pointSetSample(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto curveLocation(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto pointSetRead(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto readCustom4(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto stageEntry(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto readAttribute(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto spawnIndex(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto readCustom(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto readByIdFound(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto readById(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto writeLocation(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto configureConstraints(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto emitEvent(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto setCustom(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto setAttribute(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
    static auto emitterShape(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result;
};

auto System::ParticleOps::pathPosition(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    // Particle Path Position (Break segments). 0x6C Bool: kind 0 found.
    // 0x6B Float, segment-local: 1 index, 2 count, 3 normalized,
    // 4 distance, 5 length, 6 previous (older) ID, 7 next (newer) ID,
    // 8 segment ID (its oldest particle).
    call.outputs[0] = 0.0;
    const auto selectorValue = call.inputs[0];
    if (!std::isfinite(selectorValue) || std::floor(selectorValue) != selectorValue || selectorValue < 0 ||
        selectorValue > 8)
    {
        return Result::InvalidArgument;
    }
    const auto selector = static_cast<int>(selectorValue);
    if ((operation == 0x6C) != (selector == 0))
    {
        return Result::InvalidArgument;
    }
    const auto path = system.pathIndex->query(particle, particleData.id[particle]);
    const double values[9] = {path.found ? 1.0 : 0.0, path.index, path.count, path.normalized,
        path.distance, path.length, path.previousId, path.nextId, path.segmentId};
    call.outputs[0] = values[selector];
    return Result::Ok;
}

auto System::ParticleOps::collideSceneDepth(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    // #175 Collide Scene Depth {position, velocity, radius, bounce, friction, thickness} -> position, velocity, hit.
    const auto in = [&call](unsigned input, unsigned lane) { return static_cast<double>(call.inputs[input * 4 + lane]); };
    const double position[3] = {in(0, 0), in(0, 1), in(0, 2)}, velocity[3] = {in(1, 0), in(1, 1), in(1, 2)};
    const auto response = scene_depth::collide(system.fieldSpace->sceneDepth, system.fieldSpace->sceneWorld,
        system.fieldSpace->sceneInverse, position, velocity, in(2, 0), in(3, 0), in(4, 0), in(5, 0), system.stepDelta);
    for (auto lane = 0u; lane < 3; ++lane)
    {
        call.outputs[call.outputSlots[0].offset + lane] = static_cast<float>(response.position[lane]);
        call.outputs[call.outputSlots[1].offset + lane] = static_cast<float>(response.velocity[lane]);
    }
    call.outputs[call.outputSlots[2].offset] = static_cast<float>(response.hit);
    return Result::Ok;
}

auto System::ParticleOps::worldField(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    // World Field (#82 W2): selector, Field index (inputs four lanes apart).
    // 0 influence, 1 inside, 2 distance, 3 count, 4-6 direction xyz,
    // 7-9 nearest point xyz, 10-12 force xyz, 13 along (Ribbon shape),
    // 14-16 tangent xyz (Ribbon shape), all in effect space; with memory
    // (W4, Points shape) 17 captured, 18 time since captured, 19 capture order.
    // External shapes (W7a): 20-22 velocity of the nearest shape.
    // 0x72 (Vector3) takes the first of three: 4, 7, 10, 14 or 20.
    // #103: 23-26 the nearest point's carried colour (Points shape); 0x75 (Color) reads 23.
    // #100: 27-30 the nearest external shape's channels; 0x75 reads 27 too. #455: 31 density, 32 temperature.
    const auto width = operation == 0x75 ? 4 : operation == 0x72 ? 3 : 1;
    for (auto lane = 0; lane < width; ++lane) call.outputs[lane] = 0.0;
    const auto selector = call.inputs[0];
    const auto field = call.inputs[4];
    if (!std::isfinite(selector) || std::floor(selector) != selector || selector < 0 || selector > 32 ||
        !std::isfinite(field) || std::floor(field) != field || field < 0 || !system.worldFields ||
        field >= static_cast<double>(system.worldFields->size()) ||
        (width == 3 && selector != 4 && selector != 7 && selector != 10 && selector != 14 && selector != 20) ||
        (width == 4 && selector != 23 && selector != 27) || (width == 1 && selector > 19 && selector < 31))
    {
        return Result::InvalidArgument;
    }
    const double position[3] = {particleData.position[0][particle], particleData.position[1][particle],
        particleData.position[2][particle]};
    const auto index = static_cast<std::size_t>(field);
    // Unbound (a host advanced outside an EffectWorld): nothing collected.
    // #292: only the parts this selector reads are computed.
    namespace wf = liberafx::world_field;
    static constexpr std::uint32_t kNeeds[33] = {wf::NeedInfluence, wf::NeedInside, wf::NeedDistance, wf::NeedCount,
        wf::NeedDirection, wf::NeedDirection, wf::NeedDirection, wf::NeedNearest, wf::NeedNearest, wf::NeedNearest,
        wf::NeedForce, wf::NeedForce, wf::NeedForce, wf::NeedAlong, wf::NeedTangent, wf::NeedTangent, wf::NeedTangent,
        wf::NeedCapture, wf::NeedCapture, wf::NeedCapture, wf::NeedVelocity, wf::NeedVelocity, wf::NeedVelocity,
        wf::NeedColor, wf::NeedColor, wf::NeedColor, wf::NeedColor,
        wf::NeedChannels, wf::NeedChannels, wf::NeedChannels, wf::NeedChannels, wf::NeedDensity,
        wf::NeedTemperature};
    const auto* worldView = system.fieldSpace->worldView;
    const auto sample = worldView
        ? wf::sample(*worldView, index, position, kNeeds[static_cast<int>(selector)])
        : liberafx::world_field::Sample{};
    if (sample.overBudget) return Result::InstructionBudgetExceeded;
    const double values[33] = {sample.influence, sample.inside,
        worldView ? sample.distance : (*system.worldFields)[index].radius, sample.count,
        sample.direction[0], sample.direction[1], sample.direction[2],
        worldView ? sample.nearest[0] : position[0], worldView ? sample.nearest[1] : position[1],
        worldView ? sample.nearest[2] : position[2],
        sample.force[0], sample.force[1], sample.force[2], sample.along,
        sample.tangent[0], sample.tangent[1], sample.tangent[2], sample.captured, sample.sinceCaptured,
        sample.captureOrder, sample.velocity[0], sample.velocity[1], sample.velocity[2],
        sample.color[0], sample.color[1], sample.color[2], sample.color[3],
        sample.channels[0], sample.channels[1], sample.channels[2], sample.channels[3], sample.density, sample.temperature};
    for (auto lane = 0; lane < width; ++lane) call.outputs[lane] = values[static_cast<int>(selector) + lane];
    return Result::Ok;
}

auto System::ParticleOps::neighbors(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    const auto selectorValue = call.inputs[8];
    if (!std::isfinite(selectorValue) || std::floor(selectorValue) != selectorValue || selectorValue < 0 ||
        selectorValue > 5)
    {
        return Result::InvalidArgument;
    }
    const auto selector = static_cast<int>(selectorValue);
    // 0x67 Float: 0 count, 2 nearestId, 3 nearestDistance. 0x69 Bool:
    // 1 found, 4 complete (0/1). 0x68 Vector3: 5 center.
    const auto validScalar = operation == 0x67 && (selector == 0 || selector == 2 || selector == 3);
    const auto validBool = operation == 0x69 && (selector == 1 || selector == 4);
    const auto validVector = operation == 0x68 && selector == 5;
    if (!validScalar && !validBool && !validVector)
    {
        return Result::InvalidArgument;
    }
    const double position[3] = {particleData.position[0][particle], particleData.position[1][particle],
        particleData.position[2][particle]};
    auto neighbors = NeighborResult{};
    const auto status = system.neighborIndex->query(position, call.inputs[0], call.inputs[4],
        particleData.id[particle], neighbors);
    if (status != Result::Ok)
    {
        return status;
    }
    if (selector == 5)
    {
        std::transform(neighbors.center.begin(), neighbors.center.end(), call.outputs, [](double v) { return static_cast<float>(v); });
        return Result::Ok;
    }
    const double scalars[5] = {neighbors.count, neighbors.found ? 1.0 : 0.0, neighbors.nearestId,
        neighbors.nearestDistance, neighbors.complete ? 1.0 : 0.0};
    call.outputs[0] = scalars[selector];
    return Result::Ok;
}

auto System::ParticleOps::lifetimeColor(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    // The same float steps as the graph it replaces (Age / Lifetime, Clamp 0..1, 1 - x), so both agree bit for bit.
    const auto age=static_cast<float>(particleData.age[particle]), life=static_cast<float>(particleData.life[particle]);
    if (life==0) return Result::DivideByZero;
    const auto ratio=age/life;
    if (!std::isfinite(ratio)) return Result::NonFinite;
    call.outputs[0]=call.inputs[0]; call.outputs[1]=call.inputs[4]; call.outputs[2]=call.inputs[8];
    call.outputs[3]=1.0f-std::max(0.0f,std::min(ratio,1.0f));
    return Result::Ok;
}

auto System::ParticleOps::deltaEmitterMatrixRow(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    const auto row = static_cast<std::size_t>(operation - 0x5c);
    if (system.updatesSpreadBirths()) // #437: the emitter has moved on only since the birth
    {
        const auto rest = system.birthSpread->way.rest(system.birthSpread->part(particleData.id[particle]));
        for (auto lane = 0u; lane < 4; ++lane) call.outputs[lane] = static_cast<float>(rest[row * 4 + lane]);
        return Result::Ok;
    }
    if (system.updatesBirths) // #502: born where the emitter is now, which has not moved since
    {
        for (auto lane = 0u; lane < 4; ++lane) call.outputs[lane] = lane == row ? 1.0f : 0.0f;
        return Result::Ok;
    }
    for (auto lane = 0u; lane < 4; ++lane) call.outputs[lane] = static_cast<float>(system.emitterMotion->delta[row * 4 + lane]);
    return Result::Ok;
}

auto System::ParticleOps::deltaEmitterPosition(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)operation;
    if (system.updatesSpreadBirths())
    {
        const auto& way = system.birthSpread->way;
        const auto start = way.at(system.birthSpread->part(particleData.id[particle]));
        for (auto lane = 0u; lane < 3; ++lane) call.outputs[lane] = static_cast<float>(way.end[lane * 4 + 3] - start[lane * 4 + 3]);
        return Result::Ok;
    }
    if (system.updatesBirths)
    {
        std::fill_n(call.outputs, 3, 0.0f);
        return Result::Ok;
    }
    std::transform(system.emitterMotion->deltaPosition.begin(), system.emitterMotion->deltaPosition.end(), call.outputs, [](double v) { return static_cast<float>(v); });
    return Result::Ok;
}

// Point Sets (docs/design/point-sets-attributes.md). Inputs are four-lane slots.
auto System::ParticleOps::pointSetSample(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    const auto setIndex = call.inputs[0], domainIndex = call.inputs[4];
    if (!std::isfinite(setIndex) || !std::isfinite(domainIndex) || setIndex < 0 ||
        !system.pointSets || setIndex >= static_cast<double>(system.pointSets->sources.size()) || domainIndex < 0 || domainIndex >= point_set::kLbDomainCount)
        return Result::InvalidArgument;
    const auto& source = *system.pointSets->sources[static_cast<std::size_t>(setIndex)];
    if (!source.set) return Result::NotReady;
    const auto domain = static_cast<point_set::Domain>(static_cast<std::uint32_t>(domainIndex));
    if (operation == 0x96) {
        call.outputs[0] = source.set->pickCount(domain); // #101: a weighted set counts its selected part
        return Result::Ok;
    }
    // The same stream gives a particle the same location in every stage.
    const auto stream = call.inputs[12];
    if (!std::isfinite(stream) || stream < 0 || stream > 1000) return Result::InvalidArgument;
    // #213: the particle's Seed with the reserved Point Set sample, as the GPU's LiberaPointSetSample.
    const auto channel = static_cast<std::uint32_t>(stream) * 3u;
    const auto seed = particleSeed(system.seed, particleData.id[particle]);
    auto location = point_set::Location{};
    const auto status = source.set->sample(static_cast<std::uint32_t>(setIndex), domain, call.inputs[8],
        math::randomUnit(seed, math::kLbRandomPointSetSample, channel),
        math::randomUnit(seed, math::kLbRandomPointSetSample, channel + 1),
        math::randomUnit(seed, math::kLbRandomPointSetSample, channel + 2), location);
    if (status != Result::Ok) return status;
    point_set::encode(location, call.outputs);
    return Result::Ok;
}

// Curve Location (#105): a curve set, a value, a mode (0 u as given, 1 Sweep: effect time / duration,
// 2 Uniform: spread over the particles spawned in this step) and the Sweep duration. 0x9b (#116) also names the curve of a
// set of several; numbers past the last one begin again.
auto System::ParticleOps::curveLocation(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    const auto setIndex = call.inputs[0], mode = call.inputs[8];
    if (!std::isfinite(setIndex) || setIndex < 0 || !system.pointSets || setIndex >= static_cast<double>(system.pointSets->sources.size()) ||
        !(mode == 0 || mode == 1 || mode == 2))
        return Result::InvalidArgument;
    const auto& source = *system.pointSets->sources[static_cast<std::size_t>(setIndex)];
    if (!source.set) return Result::NotReady;
    if (!source.set->curve()) {
        // An Engine Spline the host has not sent yet is empty: an empty Location (reads give zeros).
        if (source.set->count(point_set::Domain::Primitive) != 0) return Result::InvalidValueType;
        auto empty = point_set::Location{};
        empty.set = static_cast<std::uint32_t>(setIndex);
        empty.domain = point_set::Domain::Primitive;
        point_set::encode(empty, call.outputs);
        return Result::Ok;
    }
    auto strip = 0u;
    if (operation == 0x9b) {
        if (!std::isfinite(call.inputs[16])) return Result::InvalidArgument;
        const auto number = std::floor(call.inputs[16]);
        const auto strips = static_cast<double>(source.set->stripCount());
        strip = static_cast<std::uint32_t>(std::clamp(number - std::floor(number / strips) * strips, 0.0, strips - 1));
    }
    auto u = call.inputs[4];
    if (mode == 1) {
        const auto duration = call.inputs[12];
        if (!std::isfinite(duration) || duration <= 0) return Result::InvalidArgument;
        u = (call.hasTimeContext ? call.effectTime : call.time) / duration;
    } else if (mode == 2) {
        const auto index = static_cast<double>(particleData.id[particle]) - static_cast<double>(system.spawnFirstId);
        const auto count = static_cast<double>(system.spawnCount);
        const auto spans = source.set->curveClosed(strip) ? count : count - 1;
        u = spans > 0 && index >= 0 && index < count ? index / spans : 0;
    }
    auto location = point_set::Location{};
    const auto status = source.set->curveLocation(static_cast<std::uint32_t>(setIndex), u, location, strip);
    if (status != Result::Ok) return status;
    point_set::encode(location, call.outputs);
    return Result::Ok;
}

auto System::ParticleOps::pointSetRead(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    auto location = point_set::Location{};
    auto status = point_set::decode(call.inputs, location);
    if (status != Result::Ok) return status;
    const auto attribute = call.inputs[4];
    if (!system.pointSets || location.set >= system.pointSets->sources.size() || !std::isfinite(attribute) || attribute < 0) return Result::InvalidArgument;
    const auto& source = *system.pointSets->sources[location.set];
    if (!source.set) return Result::NotReady;
    const auto column = static_cast<std::uint32_t>(attribute);
    const auto expected = operation == 0x95 ? 4u : operation == 0x9a ? 1u : static_cast<std::uint32_t>(operation - 0x90);
    if (point_set::isUserColumn(column) || column == point_set::kLbBoneIndicesAttribute || column == point_set::kLbBoneWeightsAttribute) {
        // #107 user columns hold 4 lanes; a reader takes the lanes of its declared type.
        double lanes[4] = {};
        if (const auto readStatus = source.set->read(location, column, lanes); readStatus != Result::Ok) return readStatus;
        for (auto lane = 0u; lane < expected; ++lane) call.outputs[lane] = static_cast<float>(lanes[lane]);
        return Result::Ok;
    }
    if (source.set->width(column) != expected) return Result::InvalidValueType;
    double lanes[4] = {};
    if (const auto readStatus = source.set->read(location, column, lanes); readStatus != Result::Ok) return readStatus;
    for (auto lane = 0u; lane < expected; ++lane) call.outputs[lane] = static_cast<float>(lanes[lane]);
    return Result::Ok;
}

auto System::ParticleOps::readCustom4(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    if (!std::isfinite(call.inputs[0])) return Result::InvalidArgument;
    const auto first = static_cast<long long>(std::llround(call.inputs[0]));
    if (first < 0 || static_cast<std::size_t>(first) + 4 > particleData.custom.size()) return Result::InvalidArgument;
    for (auto lane = 0u; lane < 4; ++lane) call.outputs[lane] = particleData.custom[static_cast<std::size_t>(first) + lane][particle];
    return Result::Ok;
}

auto System::ParticleOps::stageEntry(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    call.selectedBranch = 0;
    return Result::Ok;
}

auto System::ParticleOps::readAttribute(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    switch (operation)
    {
    case 0x10: for (auto lane=0u; lane<3; ++lane) { call.outputs[lane]=particleData.position[lane][particle]; }; break;
    case 0x11: for (auto lane=0u; lane<3; ++lane) { call.outputs[lane]=particleData.velocity[lane][particle]; }; break;
    case 0x12: for (auto lane=0u; lane<4; ++lane) { call.outputs[lane]=particleData.color[lane][particle]; }; break;
    case 0x13: for (auto lane=0u; lane<2; ++lane) { call.outputs[lane]=particleData.size[lane][particle]; }; break;
    case 0x14: call.outputs[0] = particleData.life[particle]; break;
    case 0x15: call.outputs[0] = particleData.age[particle]; break;
    case 0x16: call.outputs[0] = static_cast<double>(particleData.id[particle]); break;
    case 0x17: call.outputs[0] = particleSeed(system.seed, particleData.id[particle]); break;
    case 0x18: call.outputs[0] = system.deltaOf(particle); break;
    default: return Result::InvalidArgument;
    }
    return Result::Ok;
}

// #152 Spawn Index: the particle's place among the particles spawned in this step (0, 1, ...); -1 for an older one.
auto System::ParticleOps::spawnIndex(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    const auto index = static_cast<double>(particleData.id[particle]) - static_cast<double>(system.spawnFirstId);
    call.outputs[0] = index >= 0 && index < static_cast<double>(system.spawnCount) ? index : -1.0;
    return Result::Ok;
}

auto System::ParticleOps::readCustom(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    if (!std::isfinite(call.inputs[0])) return Result::InvalidArgument;
    const auto slotIndex = static_cast<long long>(std::llround(call.inputs[0]));
    if (slotIndex < 0 || static_cast<std::size_t>(slotIndex) >= particleData.custom.size()) return Result::InvalidArgument;
    call.outputs[0] = particleData.custom[static_cast<std::size_t>(slotIndex)][particle];
    return Result::Ok;
}

auto System::ParticleOps::readByIdFound(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    // Typed Bool form of Read Particle By ID "found" (attr 0 only). Same
    // lookup and fallbacks as op 0x1A attr 0: an invalid, non-positive or
    // absent ID reads false, never an error. Other attributes are rejected
    // because they are not Bool.
    call.outputs[0] = 0.0;
    // Inputs are 4-lane records: id = inputs[0], attr = inputs[4].
    if (!std::isfinite(call.inputs[4]) || call.inputs[4] != 0.0)
    {
        return Result::InvalidArgument;
    }
    if (!std::isfinite(call.inputs[0]))
    {
        return Result::Ok;
    }
    const auto rawId = std::llround(call.inputs[0]);
    if (rawId <= 0)
    {
        return Result::Ok;
    }
    const auto entry = system.readSnapshot->idToSlot.find(static_cast<std::uint64_t>(rawId));
    if (entry != system.readSnapshot->idToSlot.end())
    {
        call.outputs[0] = 1.0;
    }
    return Result::Ok;
}

auto System::ParticleOps::readById(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    const auto width = operation == 0x1A ? 1u : operation == 0x1B ? 2u : operation == 0x1C ? 3u : 4u;
    for (auto lane = 0u; lane < width; ++lane) { call.outputs[lane] = 0.0; }
    // Inputs are 4-lane records: id = inputs[0], attr = inputs[4], slot = inputs[8].
    if (!std::isfinite(call.inputs[0]) || !std::isfinite(call.inputs[4]) || !std::isfinite(call.inputs[8]))
    {
        return Result::Ok;
    }
    const auto rawId = std::llround(call.inputs[0]);
    const auto attrKind = static_cast<int>(std::llround(call.inputs[4]));
    const auto customSlot = static_cast<long long>(std::llround(call.inputs[8]));
    if (rawId <= 0)
    {
        return Result::Ok;
    }
    const auto found = system.readSnapshot->idToSlot.find(static_cast<std::uint64_t>(rawId));
    if (found == system.readSnapshot->idToSlot.end())
    {
        return Result::Ok;
    }
    const auto targetSlot = found->second;
    switch (attrKind)
    {
    case 0: call.outputs[0] = 1.0; break;
    case 1: for (auto lane = 0u; lane < 3; ++lane) { call.outputs[lane] = system.readSnapshot->position[lane][targetSlot]; } break;
    case 2: for (auto lane = 0u; lane < 3; ++lane) { call.outputs[lane] = system.readSnapshot->velocity[lane][targetSlot]; } break;
    case 3: for (auto lane = 0u; lane < 4; ++lane) { call.outputs[lane] = system.readSnapshot->color[lane][targetSlot]; } break;
    case 4: for (auto lane = 0u; lane < 2; ++lane) { call.outputs[lane] = system.readSnapshot->size[lane][targetSlot]; } break;
    case 5: call.outputs[0] = system.readSnapshot->life[targetSlot]; break;
    case 6: call.outputs[0] = system.readSnapshot->age[targetSlot]; break;
    case 7:
        if (customSlot >= 0 && static_cast<std::size_t>(customSlot) < system.readSnapshot->custom.size())
        {
            call.outputs[0] = system.readSnapshot->custom[static_cast<std::size_t>(customSlot)][targetSlot];
        }
        break;
    default: break;
    }
    return Result::Ok;
}

auto System::ParticleOps::writeLocation(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    if (!std::isfinite(call.inputs[0])) return Result::InvalidArgument;
    const auto first = static_cast<long long>(std::llround(call.inputs[0]));
    if (first < 0 || static_cast<std::size_t>(first) + 4 > particleData.custom.size()) return Result::InvalidArgument;
    auto location = point_set::Location{};
    if (const auto status = point_set::decode(call.inputs + 4, location); status != Result::Ok) return status;
    for (auto lane = 0u; lane < 4; ++lane) particleData.custom[static_cast<std::size_t>(first) + lane][particle] = call.inputs[4 + lane];
    call.selectedBranch = 0;
    return Result::Ok;
}

auto System::ParticleOps::configureConstraints(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    double records[16];
    std::copy_n(call.inputs, 16, records);
    if (const auto status = system.constraints->configure(records); status != Result::Ok) return status;
    call.selectedBranch = 0;
    return Result::Ok;
}

// #152 Emit Event: the particle as it is now becomes an event point (Event Points with Emitted events read it).
auto System::ParticleOps::emitEvent(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    system.recordEventPoint(kLbEventEmitted, particle);
    call.selectedBranch = 0;
    return Result::Ok;
}

auto System::ParticleOps::setCustom(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    if (!std::isfinite(call.inputs[0]) || !std::isfinite(call.inputs[4])) return Result::InvalidArgument;
    const auto slotIndex = static_cast<long long>(std::llround(call.inputs[0]));
    if (slotIndex < 0 || static_cast<std::size_t>(slotIndex) >= particleData.custom.size()) return Result::InvalidArgument;
    particleData.custom[static_cast<std::size_t>(slotIndex)][particle] = call.inputs[4];
    call.selectedBranch = 0;
    return Result::Ok;
}

auto System::ParticleOps::setAttribute(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    if (operation == 0x20)
    {
        for (auto lane=0u; lane<3; ++lane) { particleData.position[lane][particle]=call.inputs[lane]; };
    }
    else if (operation == 0x21)
    {
        for (auto lane=0u; lane<3; ++lane) { particleData.velocity[lane][particle]=call.inputs[lane]; };
    }
    else if (operation == 0x22)
    {
        for (auto lane=0u; lane<4; ++lane) { particleData.color[lane][particle]=call.inputs[lane]; };
    }
    else if (operation == 0x23)
    {
        if (call.inputs[0] < 0 || call.inputs[1] < 0)
        {
            return Result::InvalidArgument;
        }
        for (auto lane=0u; lane<2; ++lane) { particleData.size[lane][particle]=call.inputs[lane]; };
    }
    else if (operation == 0x24)
    {
        if (call.inputs[0] < 0)
        {
            return Result::InvalidArgument;
        }
        particleData.life[particle] = call.inputs[0];
    }
    else if (operation == 0x26)
    {
        if (!std::isfinite(call.inputs[0]) || call.inputs[0] < 0)
        {
            return Result::InvalidArgument;
        }
        particleData.age[particle] = call.inputs[0];
    }
    else
    {
        const auto moved = moveParticle(particleData, particle, call.inputs, static_cast<float>(system.deltaOf(particle)));
        if (moved != Result::Ok) return moved;
    }
    call.selectedBranch = 0;
    return Result::Ok;
}

auto System::ParticleOps::emitterShape(System& system, const Callback& context, std::uint32_t particle, CustomNodeInvocation& call) noexcept -> Result
{
    auto& particleData = system.particleData;
    const auto operation = context.operation;
    (void)particleData; (void)operation; (void)particle;
    // #213: the particle's Seed with the reserved shape sample, as the GPU's emitter shape lowering.
    const auto seed = particleSeed(system.seed, particleData.id[particle]);
    const auto index = math::kLbRandomShapeSample;
    if (operation == 0x42)
    {
        for (auto lane = 0u; lane < 3; ++lane)
        {
            if (call.inputs[4 + lane] < 0)
            {
                return Result::InvalidArgument;
            }
            call.outputs[lane] = call.inputs[lane] +
                (math::randomUnit(seed, index, lane) * 2 - 1) * call.inputs[4 + lane];
        }
    }
    else
    {
        auto radius = call.inputs[4];
        if (radius < 0)
        {
            return Result::InvalidArgument;
        }
        if (operation == 0x43)
        {
            auto point = math::randomSpherePoint(seed, index);
            for (auto lane = 0u; lane < 3; ++lane)
            {
                call.outputs[lane] = call.inputs[lane] + point[lane] * radius;
            }
        }
        else
        {
            auto angle = math::randomUnit(seed, index, 0) * 6.2831853071795864769;
            call.outputs[0] = call.inputs[0] + liberafx::math::deterministic::cos(angle) * radius;
            call.outputs[1] = call.inputs[1] + liberafx::math::deterministic::sin(angle) * radius;
            call.outputs[2] = call.inputs[2];
        }
    }
    return Result::Ok;
}

auto System::particleOperation(std::uint32_t operation) noexcept -> ParticleOperation
{
    if (operation == 0x6B || operation == 0x6C) return &ParticleOps::pathPosition;
    if (operation == 0x76) return &ParticleOps::collideSceneDepth;
    if (operation == 0x70 || operation == 0x72 || operation == 0x75) return &ParticleOps::worldField;
    if (operation >= 0x67 && operation <= 0x69) return &ParticleOps::neighbors;
    if (operation == 0x49) return &ParticleOps::lifetimeColor;
    if (operation >= 0x5c && operation <= 0x5f) return &ParticleOps::deltaEmitterMatrixRow;
    if (operation == 0x60) return &ParticleOps::deltaEmitterPosition;
    if (operation == 0x90 || operation == 0x96) return &ParticleOps::pointSetSample;
    if (operation == 0x99 || operation == 0x9b) return &ParticleOps::curveLocation;
    if ((operation >= 0x92 && operation <= 0x95) || operation == 0x9a) return &ParticleOps::pointSetRead;
    if (operation == 0x97) return &ParticleOps::readCustom4;
    if (operation == 5) return &ParticleOps::stageEntry;
    if (operation >= 0x10 && operation <= 0x18) return &ParticleOps::readAttribute;
    if (operation == 0x29) return &ParticleOps::spawnIndex;
    if (operation == 0x19) return &ParticleOps::readCustom;
    if (operation == 0x6A) return &ParticleOps::readByIdFound;
    if (operation >= 0x1A && operation <= 0x1D) return &ParticleOps::readById;
    if (operation == 0x98) return &ParticleOps::writeLocation;
    if (operation == 0xC1) return &ParticleOps::configureConstraints;
    if (operation == 0x28) return &ParticleOps::emitEvent;
    if (operation == 0x27) return &ParticleOps::setCustom;
    if (operation >= 0x20 && operation <= 0x26) return &ParticleOps::setAttribute;
    if (operation >= 0x42 && operation <= 0x44) return &ParticleOps::emitterShape;
    return nullptr;
}

auto System::invoke(CustomNodeInvocation& call) noexcept -> Result
{
    const auto& context = *static_cast<const Callback*>(call.context);
    if (context.operation == 0x36)
    {
        auto& system = *context.owner;
        auto& incoming = system.queues->incoming;
        if (system.incomingCount == incoming.size())
        {
            ++system.droppedSignals; // #109: a full signal queue drops and counts the signal.
            call.selectedBranch = 0;
            return Result::Ok;
        }
        incoming[system.incomingCount++] = {context.node, context.stage};
        call.selectedBranch = 0;
        return Result::Ok;
    }
    // The tables are shared by the instances of a group: this thread's particle tells which one runs.
    const auto [system, slot] = currentParticle;
    if (slot == UINT32_MAX)
    {
        return Result::NotReady;
    }
    const auto run = particleOperation(context.operation);
    return run ? run(*system, context, slot, call) : Result::InvalidArgument;
}

auto System::observe(void*, const std::uint8_t nodeId[16]) noexcept -> Result
{
    // As in invoke: the VM of a stage with a plan is shared by the instances of a group.
    const auto [system, slot] = currentParticle;
    if (slot == UINT32_MAX)
    {
        return Result::NotReady;
    }
    const auto* io = system->signalOutput(nodeId);
    if (io) system->sendToGraph(*io, nullptr, system->particleData.id[slot]);
    return Result::Ok;
}

using birth_spread::EmitterState;
auto rate(CustomNodeInvocation& call) noexcept -> Result
{
    auto& state = *static_cast<EmitterState*>(call.state);
    const auto now = call.evaluationTime; // in a stage the particle's age: it starts at 0 and never goes back
    if (call.inputs[0] < 0 || now < state.previousTime)
    {
        return Result::InvalidArgument;
    }
    auto delta = state.previousTime < 0 ? 0 : now - state.previousTime;
    auto total = state.total + call.inputs[0] * delta;
    if (!std::isfinite(total) || total > 4294967295.0)
    {
        return Result::InsufficientWork;
    }
    state.total = total;
    state.previousTime = now;
    call.outputs[0] = std::floor(total);
    return Result::Ok;
}
auto burst(CustomNodeInvocation& call) noexcept -> Result
{
    auto& state = *static_cast<EmitterState*>(call.state);
    auto count = call.inputs[0];
    auto trigger = call.inputs[4];
    if (count < 0 || std::floor(count) != count || trigger < 0)
    {
        return Result::InvalidArgument;
    }
    if (trigger > state.previousTrigger)
    {
        state.total += count;
    }
    if (!std::isfinite(state.total) || state.total > 4294967295.0)
    {
        return Result::InsufficientWork;
    }
    state.previousTrigger = trigger;
    call.outputs[0] = state.total;
    return Result::Ok;
}
auto initializeEmitter(void* memory, std::size_t, void*) noexcept -> Result
{
    *static_cast<EmitterState*>(memory) = {};
    return Result::Ok;
}
auto emitterDescriptors() noexcept -> const std::array<CustomNodeDescriptor, 2>&
{
    static const auto descriptors = []()
    {
        auto result = std::array<CustomNodeDescriptor, 2>{};
        for (auto index = 0u; index < result.size(); ++index)
        {
            auto& descriptor = result[index];
            auto id = typeId(static_cast<std::uint8_t>(0x40 + index));
            std::copy(id.begin(), id.end(), descriptor.typeId);
            descriptor.abiVersion = 1;
            descriptor.execution = CustomExecution::Parameter;
            descriptor.inputCount = static_cast<std::uint8_t>(index + 1);
            descriptor.inputTypes[0] = 1;
            descriptor.inputTypes[1] = index == 1 ? 1 : 0;
            descriptor.outputCount = 1;
            descriptor.outputTypes[0] = static_cast<std::uint8_t>(1);
            descriptor.stateBytes = sizeof(EmitterState);
            descriptor.initialize = initializeEmitter;
            descriptor.function = index == 0 ? rate : burst;
        }
        return result;
    }();
    return descriptors;
}
}
namespace liberafx {
auto cpuEmitterNodes(std::size_t& count) noexcept -> const CustomNodeDescriptor*
{
    const auto& descriptors = cpu_particle_detail::emitterDescriptors();
    count = descriptors.size();
    return descriptors.data();
}
}
