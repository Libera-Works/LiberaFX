#include "LbCpuParticlesInternal.h"
#include "liberafx/math/LbRandomMath.h"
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
    if (capacity > x.size() || capacity > storage.active.size())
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
    const auto slots = std::min({capacity, order.size(), storage.active.size()});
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

namespace
{
// A ribbon field reads another system of the same world, never itself.
bool worldSystemsValid(const System& system, double source) noexcept
{
    return system.worldSystems && source < static_cast<double>(system.worldSystems->size()) &&
        (*system.worldSystems)[static_cast<std::size_t>(source)].get() != &system;
}
}

auto System::captureRibbon() noexcept -> Result
{
    ribbonIndexReady = false;
    ribbonOrder.clear();
    ribbonStrips.clear();
    ribbonPoints.clear();
    const auto slots = std::min<std::size_t>(capacity, particleData.active.size());
    for (auto slot = std::size_t{}; slot < slots; ++slot)
    {
        if (particleData.active[slot]) ribbonOrder.push_back(static_cast<std::uint32_t>(slot));
    }
    // Birth order is the ribbon order; a gap in spawn IDs (a death inside the
    // chain) breaks the polyline instead of reconnecting across it.
    std::sort(ribbonOrder.begin(), ribbonOrder.end(), [this](std::uint32_t left, std::uint32_t right)
    {
        return particleData.id[left] < particleData.id[right];
    });
    std::array<double, 3> minimum{}, maximum{};
    for (auto index = std::size_t{}; index < ribbonOrder.size(); ++index)
    {
        const auto slot = ribbonOrder[index];
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto value = particleData.position[axis][slot];
            if (!std::isfinite(value)) return Result::NonFinite;
            ribbonPoints.push_back(value);
            minimum[axis] = index == 0 ? value : std::min(minimum[axis], value);
            maximum[axis] = index == 0 ? value : std::max(maximum[axis], value);
        }
        if (index > 0 && particleData.id[slot] == particleData.id[ribbonOrder[index - 1]] + 1) ++ribbonStrips.back();
        else ribbonStrips.push_back(1);
    }
    auto extent = 0.0;
    for (auto axis = 0u; axis < 3; ++axis) extent = std::max(extent, maximum[axis] - minimum[axis]);
    // At most 33 cells per axis keeps the grid small whatever the ribbon size.
    const auto cellSize = std::max(extent / 32.0, 1.e-6);
    const auto built = ribbonIndex.build(ribbonPoints.data(), ribbonOrder.size(), ribbonStrips.data(),
        ribbonStrips.size(), cellSize);
    if (built != Result::Ok) return built;
    ribbonIndexReady = true;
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
auto System::invoke(CustomNodeInvocation& call) noexcept -> Result
{
    auto& context = *static_cast<Callback*>(call.context);
    auto& system = *context.system;
    if (context.operation == 0x37)
    {
        if (std::isfinite(call.inputs[0]) && call.inputs[0] > 0.0)
        {
            const auto count = static_cast<std::uint64_t>(std::floor(call.inputs[0]));
            system.triggeredBurst = static_cast<std::uint32_t>(
                system.triggeredBurst + std::min<std::uint64_t>(UINT32_MAX - system.triggeredBurst, count));
        }
        call.selectedBranch = 0;
        return Result::Ok;
    }
    if (context.operation == 0x36)
    {
        if (system.incomingCount == system.incoming.size())
        {
            return Result::QueueRejected;
        }
        system.incoming[system.incomingCount++] = {context.node, context.stage};
        call.selectedBranch = 0;
        return Result::Ok;
    }
    if (system.current == UINT32_MAX)
    {
        return Result::NotReady;
    }
    const auto particle = system.current;
    auto& particleData = system.particleData;
    auto operation = context.operation;
    if (operation == 0x6B || operation == 0x6C)
    {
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
        const auto path = system.pathIndex.query(particle, particleData.id[particle]);
        const double values[9] = {path.found ? 1.0 : 0.0, path.index, path.count, path.normalized,
            path.distance, path.length, path.previousId, path.nextId, path.segmentId};
        call.outputs[0] = values[selector];
        return Result::Ok;
    }
    if (operation == 0x6E)
    {
        // Ribbon Field (#82): selector 0 inside (0/1), 1 influence (0-1),
        // 2 distance, 3 position along the ribbon (0-1); source system index; radius.
        call.outputs[0] = 0.0;
        const auto selector = call.inputs[0];
        // Inputs are four lanes apart.
        const auto source = call.inputs[4];
        const auto radius = call.inputs[8];
        if (!std::isfinite(selector) || std::floor(selector) != selector || selector < 0 || selector > 3 ||
            !std::isfinite(source) || std::floor(source) != source || source < 0 || !worldSystemsValid(system, source) ||
            !std::isfinite(radius) || radius <= 0)
        {
            return Result::InvalidArgument;
        }
        const auto& ribbon = *(*system.worldSystems)[static_cast<std::size_t>(source)];
        if (!ribbon.ribbonIndexReady) return Result::NotReady;
        const double position[3] = {particleData.position[0][particle], particleData.position[1][particle],
            particleData.position[2][particle]};
        auto settings = liberafx::field::ProximitySettings{};
        settings.radius = radius;
        auto proximity = liberafx::field::ProximityResult{};
        // Bounded work per particle: a dense ribbon fails loudly instead of stalling the frame.
        constexpr std::size_t kSegmentBudget = 4096;
        const auto queried = ribbon.ribbonIndex.query(position, settings, kSegmentBudget, proximity);
        if (queried != Result::Ok) return queried;
        const double values[4] = {proximity.inside ? 1.0 : 0.0, proximity.influence,
            proximity.inside ? proximity.distance : radius, proximity.parameter};
        call.outputs[0] = values[static_cast<int>(selector)];
        return Result::Ok;
    }
    if (operation == 0x70 || operation == 0x72)
    {
        // World Field (#82 W2): selector, Field index (inputs four lanes apart).
        // 0 influence, 1 inside, 2 distance, 3 count, 4-6 direction xyz,
        // 7-9 nearest point xyz, 10-12 force xyz, all in effect space.
        // 0x72 (Vector3) takes the first of three: 4, 7 or 10.
        const auto width = operation == 0x72 ? 3 : 1;
        for (auto lane = 0; lane < width; ++lane) call.outputs[lane] = 0.0;
        const auto selector = call.inputs[0];
        const auto field = call.inputs[4];
        if (!std::isfinite(selector) || std::floor(selector) != selector || selector < 0 || selector > 12 ||
            !std::isfinite(field) || std::floor(field) != field || field < 0 || !system.worldFields ||
            field >= static_cast<double>(system.worldFields->size()) ||
            (width == 3 && selector != 4 && selector != 7 && selector != 10))
        {
            return Result::InvalidArgument;
        }
        const double position[3] = {particleData.position[0][particle], particleData.position[1][particle],
            particleData.position[2][particle]};
        const auto index = static_cast<std::size_t>(field);
        // Unbound (a host advanced outside an EffectWorld): nothing collected.
        const auto sample = system.worldView ? liberafx::world_field::sample(*system.worldView, index, position)
            : liberafx::world_field::Sample{};
        const double values[13] = {sample.influence, sample.inside,
            system.worldView ? sample.distance : (*system.worldFields)[index].radius, sample.count,
            sample.direction[0], sample.direction[1], sample.direction[2],
            system.worldView ? sample.nearest[0] : position[0], system.worldView ? sample.nearest[1] : position[1],
            system.worldView ? sample.nearest[2] : position[2],
            sample.force[0], sample.force[1], sample.force[2]};
        for (auto lane = 0; lane < width; ++lane) call.outputs[lane] = values[static_cast<int>(selector) + lane];
        return Result::Ok;
    }
    if (operation >= 0x67 && operation <= 0x69)
    {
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
        const auto status = system.neighborIndex.query(position, call.inputs[0], call.inputs[4],
            particleData.id[particle], neighbors);
        if (status != Result::Ok)
        {
            return status;
        }
        if (selector == 5)
        {
            std::copy(neighbors.center.begin(), neighbors.center.end(), call.outputs);
            return Result::Ok;
        }
        const double scalars[5] = {neighbors.count, neighbors.found ? 1.0 : 0.0, neighbors.nearestId,
            neighbors.nearestDistance, neighbors.complete ? 1.0 : 0.0};
        call.outputs[0] = scalars[selector];
        return Result::Ok;
    }
    if (operation == 0x49) {
        if (particleData.life[particle]==0) return Result::DivideByZero;
        const auto ratio=particleData.age[particle]/particleData.life[particle];
        if (!std::isfinite(ratio)) return Result::NonFinite;
        call.outputs[0]=call.inputs[0]; call.outputs[1]=call.inputs[4]; call.outputs[2]=call.inputs[8];
        call.outputs[3]=1-std::max(0.0,std::min(ratio,1.0));
        return Result::Ok;
    }
    if (operation >= 0x45 && operation <= 0x48) {
        auto sample = MeshEmissionSample{};
        const auto index = static_cast<std::uint32_t>(particleData.id[particle]);
        if (!system.emitterSurface)
        {
            return Result::NotReady;
        }
        const auto triangleIndex = call.inputs[0];
        const auto status = (std::isfinite(triangleIndex) && triangleIndex >= 0.0)
            ? system.emitterSurface->sampleTriangle(static_cast<std::size_t>(std::llround(triangleIndex)),
                                                    math::randomUnit(system.seed, index, 12),
                                                    math::randomUnit(system.seed, index, 13), sample)
            : system.emitterSurface->sample(math::randomUnit(system.seed, index, 11),
                                            math::randomUnit(system.seed, index, 12),
                                            math::randomUnit(system.seed, index, 13), sample);
        if (status != Result::Ok) return status;
        if (operation == 0x45) std::copy(sample.position.begin(), sample.position.end(), call.outputs);
        if (operation == 0x46) std::copy(sample.normal.begin(), sample.normal.end(), call.outputs);
        if (operation == 0x47) std::copy(sample.uv.begin(), sample.uv.end(), call.outputs);
        if (operation == 0x48) std::copy(sample.color.begin(), sample.color.end(), call.outputs);
        return Result::Ok;
    }
    if (operation >= 0x4A && operation <= 0x4D) {
        auto sample = MeshEmissionSample{};
        const auto index = static_cast<std::uint32_t>(particleData.id[particle]);
        if (!system.emitterSurface || system.emitterSurface->vertexCount() == 0)
        {
            return Result::NotReady;
        }
        const auto requested = call.inputs[0];
        const auto vertexCount = system.emitterSurface->vertexCount();
        const auto vertexIndex = (std::isfinite(requested) && requested >= 0.0)
            ? static_cast<std::size_t>(std::llround(requested)) % vertexCount
            : static_cast<std::size_t>(math::randomUnit(system.seed, index, 14) * static_cast<double>(vertexCount)) % vertexCount;
        const auto status = system.emitterSurface->sampleVertex(vertexIndex, sample);
        if (status != Result::Ok) return status;
        if (operation == 0x4A) std::copy(sample.position.begin(), sample.position.end(), call.outputs);
        if (operation == 0x4B) std::copy(sample.normal.begin(), sample.normal.end(), call.outputs);
        if (operation == 0x4C) std::copy(sample.uv.begin(), sample.uv.end(), call.outputs);
        if (operation == 0x4D) std::copy(sample.color.begin(), sample.color.end(), call.outputs);
        return Result::Ok;
    }
    if (operation >= 0x5c && operation <= 0x5f) {
        const auto row = static_cast<std::size_t>(operation - 0x5c);
        std::copy_n(&system.deltaEmitterMatrix[row * 4], 4, call.outputs);
        return Result::Ok;
    }
    if (operation == 0x60) {
        std::copy(system.deltaEmitterPosition.begin(), system.deltaEmitterPosition.end(), call.outputs);
        return Result::Ok;
    }
    if (operation == 0x4E || operation == 0x4F) {
        call.outputs[0] = !system.emitterSurface ? 0.0
            : operation == 0x4E ? static_cast<double>(system.emitterSurface->vertexCount())
            : static_cast<double>(system.emitterSurface->triangleCount());
        return Result::Ok;
    }
    if (operation == 5)
    {
        call.selectedBranch = 0;
        return Result::Ok;
    }
    if (operation >= 0x10 && operation <= 0x18)
    {
        switch (operation)
        {
        case 0x10: for (auto lane=0u; lane<3; ++lane) { call.outputs[lane]=particleData.position[lane][particle]; }; break;
        case 0x11: for (auto lane=0u; lane<3; ++lane) { call.outputs[lane]=particleData.velocity[lane][particle]; }; break;
        case 0x12: for (auto lane=0u; lane<4; ++lane) { call.outputs[lane]=particleData.color[lane][particle]; }; break;
        case 0x13: for (auto lane=0u; lane<2; ++lane) { call.outputs[lane]=particleData.size[lane][particle]; }; break;
        case 0x14: call.outputs[0] = particleData.life[particle]; break;
        case 0x15: call.outputs[0] = particleData.age[particle]; break;
        case 0x16: call.outputs[0] = static_cast<double>(particleData.id[particle]); break;
        case 0x17: call.outputs[0] = system.seed; break;
        case 0x18: call.outputs[0] = system.stepDelta; break;
        default: return Result::InvalidArgument;
        }
        return Result::Ok;
    }
    if (operation == 0x19)
    {
        if (!std::isfinite(call.inputs[0])) return Result::InvalidArgument;
        const auto slotIndex = static_cast<long long>(std::llround(call.inputs[0]));
        if (slotIndex < 0 || static_cast<std::size_t>(slotIndex) >= particleData.custom.size()) return Result::InvalidArgument;
        call.outputs[0] = particleData.custom[static_cast<std::size_t>(slotIndex)][particle];
        return Result::Ok;
    }
    if (operation == 0x6A)
    {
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
        const auto entry = system.readSnapshot.idToSlot.find(static_cast<std::uint64_t>(rawId));
        if (entry != system.readSnapshot.idToSlot.end())
        {
            call.outputs[0] = 1.0;
        }
        return Result::Ok;
    }
    if (operation >= 0x1A && operation <= 0x1D)
    {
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
        const auto found = system.readSnapshot.idToSlot.find(static_cast<std::uint64_t>(rawId));
        if (found == system.readSnapshot.idToSlot.end())
        {
            return Result::Ok;
        }
        const auto targetSlot = found->second;
        switch (attrKind)
        {
        case 0: call.outputs[0] = 1.0; break;
        case 1: for (auto lane = 0u; lane < 3; ++lane) { call.outputs[lane] = system.readSnapshot.position[lane][targetSlot]; } break;
        case 2: for (auto lane = 0u; lane < 3; ++lane) { call.outputs[lane] = system.readSnapshot.velocity[lane][targetSlot]; } break;
        case 3: for (auto lane = 0u; lane < 4; ++lane) { call.outputs[lane] = system.readSnapshot.color[lane][targetSlot]; } break;
        case 4: for (auto lane = 0u; lane < 2; ++lane) { call.outputs[lane] = system.readSnapshot.size[lane][targetSlot]; } break;
        case 5: call.outputs[0] = system.readSnapshot.life[targetSlot]; break;
        case 6: call.outputs[0] = system.readSnapshot.age[targetSlot]; break;
        case 7:
            if (customSlot >= 0 && static_cast<std::size_t>(customSlot) < system.readSnapshot.custom.size())
            {
                call.outputs[0] = system.readSnapshot.custom[static_cast<std::size_t>(customSlot)][targetSlot];
            }
            break;
        default: break;
        }
        return Result::Ok;
    }
    if (operation == 0x27)
    {
        if (!std::isfinite(call.inputs[0]) || !std::isfinite(call.inputs[4])) return Result::InvalidArgument;
        const auto slotIndex = static_cast<long long>(std::llround(call.inputs[0]));
        if (slotIndex < 0 || static_cast<std::size_t>(slotIndex) >= particleData.custom.size()) return Result::InvalidArgument;
        particleData.custom[static_cast<std::size_t>(slotIndex)][particle] = call.inputs[4];
        call.selectedBranch = 0;
        return Result::Ok;
    }
    if (operation >= 0x20 && operation <= 0x26)
    {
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
            for (auto lane = 0u; lane < 3; ++lane)
            {
                particleData.velocity[lane][particle] += call.inputs[lane] * system.stepDelta;
                particleData.position[lane][particle] += particleData.velocity[lane][particle] * system.stepDelta;
                if (!std::isfinite(particleData.velocity[lane][particle]) || !std::isfinite(particleData.position[lane][particle]))
                {
                    return Result::InvalidArgument;
                }
            }
        }
        call.selectedBranch = 0;
        return Result::Ok;
    }
    if (operation >= 0x42 && operation <= 0x44)
    {
        auto index = static_cast<std::uint32_t>(particleData.id[particle]);
        if (operation == 0x42)
        {
            for (auto lane = 0u; lane < 3; ++lane)
            {
                if (call.inputs[4 + lane] < 0)
                {
                    return Result::InvalidArgument;
                }
                call.outputs[lane] = call.inputs[lane] +
                    (math::randomUnit(system.seed, index, lane) * 2 - 1) * call.inputs[4 + lane];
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
                auto point = math::randomSpherePoint(system.seed, index);
                for (auto lane = 0u; lane < 3; ++lane)
                {
                    call.outputs[lane] = call.inputs[lane] + point[lane] * radius;
                }
            }
            else
            {
                auto angle = math::randomUnit(system.seed, index, 0) * 6.2831853071795864769;
                call.outputs[0] = call.inputs[0] + std::cos(angle) * radius;
                call.outputs[1] = call.inputs[1] + std::sin(angle) * radius;
                call.outputs[2] = call.inputs[2];
            }
        }
        return Result::Ok;
    }
    return Result::InvalidArgument;
}

auto System::observe(void* context, const std::uint8_t nodeId[16]) noexcept -> Result
{
    auto& system = *static_cast<System*>(context);
    if (system.current == UINT32_MAX)
    {
        return Result::NotReady;
    }
    for (auto& stage : system.stages)
    {
        for (auto& io : stage.io)
        {
            if (io.kind == 3 && std::memcmp(io.node.data(), nodeId, 16) == 0)
            {
                return system.publish(io, nullptr, system.lastTime);
            }
        }
    }
    return Result::Ok;
}

struct EmitterState final {
    double total = 0, previousTime = -1, previousTrigger = 0;
};
auto rate(CustomNodeInvocation& call) noexcept -> Result
{
    auto& state = *static_cast<EmitterState*>(call.state);
    if (call.inputs[0] < 0 || call.time < state.previousTime)
    {
        return Result::InvalidArgument;
    }
    auto delta = state.previousTime < 0 ? 0 : call.time - state.previousTime;
    auto total = state.total + call.inputs[0] * delta;
    if (!std::isfinite(total) || total > 4294967295.0)
    {
        return Result::InsufficientWork;
    }
    state.total = total;
    state.previousTime = call.time;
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
            descriptor.inputWidths[0] = 1;
            descriptor.inputWidths[1] = index == 1 ? 1 : 0;
            descriptor.outputWidth = 1;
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
