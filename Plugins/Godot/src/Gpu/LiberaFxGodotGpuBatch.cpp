// #274 / #278: GPU systems of one pool in one dispatch per kernel (LiberaFxGodotGpuBatch.h, docs/design/gpu-children.md).
#include "LiberaFxGodotGpuBatch.h"
#include "LiberaFxGodotGpuPool.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <limits>

namespace liberafx::godot_adapter::gpu_runtime_detail {

namespace
{
std::atomic<bool> batchingEnabled{true};
std::uint64_t prepareTag = 0;

constexpr auto kLbInstanceRowBytes = liberafx::gpu_batch::kLbInstanceRows * 16u;
constexpr auto kLbMappingRowBytes = liberafx::gpu_batch::kLbFieldMappingRows * 16u;
static_assert(liberafx::gpu_batch::kLbFieldMappingRows * 16u == kLbFieldMappingBytes,
    "a pool slot holds one system's field rows");

void freeRid(RenderingDevice& device, RID& rid)
{
    if (rid.is_valid()) device.free_rid(rid);
    rid = RID{};
}

void freeUniforms(RenderingDevice& device, GpuBatchPool& pool)
{
    for (auto& set : pool.uniforms)
    {
        if (set.is_valid() && device.uniform_set_is_valid(set)) device.free_rid(set);
        set = RID{};
    }
}

// Scratch for `slots` slots (grows by doubling, within the chunk).
auto reserveScratch(RenderingDevice& device, GpuBatchPool& pool, std::uint32_t slots, std::uint32_t chunkSlots) -> bool
{
    if (slots <= pool.slots && pool.registers.is_valid()) return true;
    const auto grown = std::min(std::max(slots, pool.slots * 2u), chunkSlots);
    freeUniforms(device, pool);
    freeRid(device, pool.registers);
    freeRid(device, pool.mappings);
    freeRid(device, pool.instances);
    pool.slots = 0;
    pool.registers = device.storage_buffer_create(static_cast<std::uint32_t>(
        std::max<std::uint64_t>(4, std::uint64_t{grown} * pool.capacity * pool.registerCount * 4u)));
    pool.mappings = device.storage_buffer_create(grown * kLbMappingRowBytes);
    pool.instances = device.storage_buffer_create(grown * kLbInstanceRowBytes);
    if (!pool.registers.is_valid() || !pool.mappings.is_valid() || !pool.instances.is_valid())
    {
        releaseGpuBatchScratch(device, pool);
        return false;
    }
    pool.slots = grown;
    return true;
}

// The spawn and update bindings: the shared interpreter's layout (createKernelUniforms) over the chunk and the scratch.
auto bindScratch(RenderingDevice& device, const RID& shader, const RID& fieldSampler, const RID& emptyField,
    const std::array<RID, 3>& standIns, GpuBatchPool& pool, const Emitter& leader) -> bool
{
    const auto& owner = leader.particleResources();
    auto valid = pool.uniforms[0].is_valid() && device.uniform_set_is_valid(pool.uniforms[0]) &&
        pool.uniforms[1].is_valid() && device.uniform_set_is_valid(pool.uniforms[1]);
    // The packets, events and spawn state belong to the leader; the pool's members hold equal packets. A freed leader
    // buffer invalidates the sets (Godot frees dependent uniform sets), a new leader rebinds them.
    valid = valid && pool.boundPackets[0] == owner.kernelResources[0].storage &&
        pool.boundPackets[1] == owner.kernelResources[1].storage && pool.boundFlowMaps == owner.flowMaps &&
        pool.boundEvents == owner.events && pool.boundSpawnState == owner.spawnState;
    if (valid) return true;
    freeUniforms(device, pool);
    for (auto index = 0u; index < 2u; ++index)
    {
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, pool.particles));
        bindings.append(storageUniform(1, pool.custom));
        bindings.append(storageUniform(2, pool.registers));
        bindings.append(storageUniform(3, owner.kernelResources[index].storage));
        bindings.append(storageUniform(4, standIns[0]));
        bindings.append(storageUniform(5, standIns[1]));
        bindings.append(storageUniform(6, owner.events));
        bindings.append(storageUniform(7, standIns[2]));
        bindings.append(storageUniform(8, pool.mappings));
        bindings.append(storageUniform(9, pool.instances));
        for (auto slot = 0u; slot < kLbMaxFlowResources; ++slot)
        {
            bindings.append(samplerUniform(kLbFlowMapBinding + static_cast<std::int32_t>(slot), fieldSampler,
                owner.flowMaps[slot].is_valid() ? owner.flowMaps[slot] : emptyField));
        }
        bindings.append(storageUniform(14, owner.spawnState));
        pool.uniforms[index] = device.uniform_set_create(bindings, shader, 0);
        if (!pool.uniforms[index].is_valid()) return false;
    }
    pool.boundPackets = {owner.kernelResources[0].storage, owner.kernelResources[1].storage};
    pool.boundFlowMaps = owner.flowMaps;
    pool.boundEvents = owner.events;
    pool.boundSpawnState = owner.spawnState;
    return true;
}

// A scratch of the chunk not taken by this prepare call, one already bound to these flow maps first.
auto takeScratch(GpuPoolChunk& chunk, const Emitter& leader) -> GpuBatchPool&
{
    GpuBatchPool* free = nullptr;
    for (auto& scratch : chunk.scratch)
    {
        if (scratch.tag == prepareTag) continue;
        if (scratch.boundFlowMaps == leader.particleResources().flowMaps) { free = &scratch; break; }
        if (!free) free = &scratch;
    }
    if (!free)
    {
        chunk.scratch.emplace_back();
        free = &chunk.scratch.back();
        free->capacity = chunk.pool->capacity;
        free->customStride = chunk.pool->customStride;
        free->registerCount = chunk.pool->registerCount;
    }
    free->particles = chunk.particles;
    free->custom = chunk.custom;
    free->tag = prepareTag;
    return *free;
}

void putRow(std::uint8_t* row, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t w)
{
    putWord(row, x);
    putWord(row + 4, y);
    putWord(row + 8, z);
    putWord(row + 12, w);
}

// Rows 0-7 of one slot of the range (GpuParticle.lsl, Instances mode).
void writeInstanceRows(std::uint8_t* rows, std::uint32_t slot, const Emitter& emitter, const GpuParticleStep& step)
{
    auto* row = rows + std::size_t{slot} * kLbInstanceRowBytes;
    std::fill_n(row, kLbInstanceRowBytes, std::uint8_t{0});
    putRow(row, step.count ? step.spawnStart % emitter.capacity : 0u, step.count, step.spawnTotal, emitter.seed);
    putFloat(row + 16, step.delta);
    putFloat(row + 20, step.time);
    putWord(row + 24, emitter.qualityTier);
    putFloat(row + 28, 1.0f); // #278: in this step (a zero row leaves its slot alone)
    // Row 2: EmitterPosition stays zero (simulation is emitter-local, as on the single path).
    for (auto i = 0u; i < 16u; ++i) putFloat(row + 48 + i * 4u, emitter.emitterTransform[i]);
    putWord(row + 112, slot * liberafx::gpu_batch::kLbFieldMappingRows);
}

auto sameGroup(const Emitter& a, const Emitter& b) -> bool
{
    return a.particleResources().poolPlace.chunk == b.particleResources().poolPlace.chunk &&
        a.particleResources().flowMaps == b.particleResources().flowMaps;
}
} // namespace

void setGpuBatching(bool enabled) noexcept
{
    batchingEnabled = enabled;
}

auto gpuBatching() noexcept -> bool
{
    return batchingEnabled.load();
}

auto canJoinGpuBatch(const Emitter& emitter) noexcept -> bool
{
    const auto& owner = emitter.particleResources();
    return gpuBatching() && owner.pooled() &&
        emitter.batchFallback == static_cast<std::uint8_t>(liberafx::gpu_batch::Fallback::None) &&
        !emitter.qualityStopped && !owner.writeSealed && !owner.executionTrace.is_valid() && !owner.volumeFields.is_valid() &&
        owner.worldFieldWords == 0 && !emitter.constraints.enabled && emitter.eventSpawnPerEvent == 0 &&
        emitter.capacity > 0 && owner.kernelResources[0].storage.is_valid() && owner.kernelResources[1].storage.is_valid();
}

auto prepareGpuBatches(RenderingDevice& device, const RID& shader, const RID& fieldSampler, const RID& emptyField,
    const std::array<RID, 3>& standIns, std::vector<Emitter>& emitters, double elapsed, double delta, double spawnPerSecond,
    std::vector<GpuBatchRound>& rounds, std::vector<bool>& batched) -> bool
{
    rounds.clear();
    batched.assign(emitters.size(), false);
    if (!gpuBatching()) return true;
    auto candidates = std::vector<GpuBatchCandidate>{};
    candidates.reserve(emitters.size());
    for (auto& emitter : emitters) candidates.push_back({&emitter, elapsed, delta, spawnPerSecond});
    auto joined = std::vector<bool>{};
    if (!prepareGpuBatchCandidates(device, shader, fieldSampler, emptyField, standIns, candidates, 2, rounds, joined))
        return false;
    for (auto index = std::size_t{}; index < emitters.size(); ++index) batched[index] = joined[index];
    return true;
}

auto prepareGpuBatchCandidates(RenderingDevice& device, const RID& shader, const RID& fieldSampler, const RID& emptyField,
    const std::array<RID, 3>& standIns, const std::vector<GpuBatchCandidate>& candidates, std::size_t minimum,
    std::vector<GpuBatchRound>& rounds, std::vector<bool>& batched) -> bool
{
    ++prepareTag;
    batched.assign(candidates.size(), false);
    // Groups: emitters of one chunk and flow maps, in candidate order.
    auto groups = std::vector<std::vector<std::size_t>>{};
    for (auto index = std::size_t{}; index < candidates.size(); ++index)
    {
        if (!canJoinGpuBatch(*candidates[index].emitter)) continue;
        auto found = std::find_if(groups.begin(), groups.end(),
            [&](const auto& group) { return sameGroup(*candidates[group.front()].emitter, *candidates[index].emitter); });
        if (found == groups.end()) groups.push_back({index});
        else found->push_back(index);
    }
    for (const auto& group : groups)
    {
        if (group.size() < minimum) continue;
        auto& chunk = *candidates[group.front()].emitter->particleResources().poolPlace.chunk;
        auto round = GpuBatchRound{};
        auto first = std::numeric_limits<std::uint32_t>::max(), last = std::uint32_t{};
        for (const auto index : group)
        {
            const auto& candidate = candidates[index];
            auto& emitter = *candidate.emitter;
            auto step = GpuParticleStep{};
            batched[index] = true; // stepped here, or nothing to step this frame
            if (!prepareParticleStep(emitter, candidate.elapsed, candidate.delta, candidate.spawnPerSecond, false, step)) continue;
            const auto slot = emitter.particleResources().poolPlace.slot;
            first = std::min(first, slot);
            last = std::max(last, slot);
            round.members.push_back({&emitter, step});
        }
        if (round.members.empty()) continue;
        round.first = first;
        round.count = last - first + 1u;
        auto& scratch = takeScratch(chunk, *round.members.front().emitter);
        round.pool = &scratch;
        if (!reserveScratch(device, scratch, round.count, chunk.slots)) return false;
        if (!bindScratch(device, shader, fieldSampler, emptyField, standIns, scratch, *round.members.front().emitter))
            return false;
        const auto rowBytes = static_cast<std::int64_t>(round.count) * kLbInstanceRowBytes;
        const auto mappingBytes = static_cast<std::int64_t>(round.count) * kLbMappingRowBytes;
        if (scratch.instanceRows.size() < rowBytes && scratch.instanceRows.resize(rowBytes) != OK) return false;
        if (scratch.mappingRows.size() < mappingBytes && scratch.mappingRows.resize(mappingBytes) != OK) return false;
        auto* rows = scratch.instanceRows.ptrw();
        auto* mappings = scratch.mappingRows.ptrw();
        std::fill_n(rows, rowBytes, std::uint8_t{0});
        for (const auto& member : round.members)
        {
            const auto slot = member.emitter->particleResources().poolPlace.slot - first;
            writeInstanceRows(rows, slot, *member.emitter, member.step);
            std::memcpy(mappings + std::size_t{slot} * kLbMappingRowBytes,
                member.emitter->particleResources().fieldMappingData.ptr(), kLbMappingRowBytes);
        }
        round.spawnThreads = liberafx::gpu_batch::assignSpawnThreads(rows, round.count, scratch.capacity);
        if (device.buffer_update(scratch.instances, 0, static_cast<std::uint32_t>(rowBytes), scratch.instanceRows) != OK ||
            device.buffer_update(scratch.mappings, 0, static_cast<std::uint32_t>(mappingBytes), scratch.mappingRows) != OK)
            return false;
        countGpuDispatch(0, 0, 2);
        rounds.push_back(std::move(round));
    }
    return true;
}

void recordGpuBatches(RenderingDevice& device, std::int64_t list, PackedByteArray& pushConstants,
    const std::vector<GpuBatchRound>& rounds)
{
    for (const auto& round : rounds)
    {
        const auto& pool = *round.pool;
        auto* parameters = pushConstants.ptrw();
        std::fill_n(parameters, kLbPushConstantBytes, std::uint8_t{0});
        putWord(parameters, pool.capacity);
        putWord(parameters + 4, round.count); // batched: the slot count
        putWord(parameters + 8, liberafx::gpu_batch::kLbBatchedSpawnCount);
        putWord(parameters + 44, round.first * pool.capacity); // ParticleBase: the range's first slot
        const auto groups = (round.count * pool.capacity + 63u) / 64u;
        if (round.spawnThreads != 0)
        {
            const auto range = gpuLiveOnly(); // #309
            const auto spawnGroups = range ? (round.spawnThreads + 63u) / 64u : groups;
            device.compute_list_bind_uniform_set(list, pool.uniforms[0], 0);
            if (range) putWord(parameters + 32, liberafx::gpu_batch::kLbSpawnRangePass);
            device.compute_list_set_push_constant(list, pushConstants, kLbPushConstantBytes);
            if (range) putWord(parameters + 32, 0);
            device.compute_list_dispatch(list, spawnGroups, 1, 1);
            countGpuDispatch(0, 1, 0, spawnGroups);
            device.compute_list_add_barrier(list);
        }
        device.compute_list_bind_uniform_set(list, pool.uniforms[1], 0);
        device.compute_list_set_push_constant(list, pushConstants, kLbPushConstantBytes);
        device.compute_list_dispatch(list, groups, 1, 1);
        countGpuDispatch(0, 1, 0, groups);
        device.compute_list_add_barrier(list);
    }
}

auto gpuBatchScratchBytes(const GpuBatchPool& pool) -> std::uint64_t
{
    if (!pool.registers.is_valid()) return 0;
    return std::uint64_t{pool.slots} * (std::uint64_t{pool.capacity} * pool.registerCount * 4u + kLbMappingRowBytes +
        kLbInstanceRowBytes);
}

void releaseGpuBatchScratch(RenderingDevice& device, GpuBatchPool& pool)
{
    freeUniforms(device, pool);
    freeRid(device, pool.registers);
    freeRid(device, pool.mappings);
    freeRid(device, pool.instances);
    pool.slots = 0;
}

} // namespace liberafx::godot_adapter::gpu_runtime_detail
