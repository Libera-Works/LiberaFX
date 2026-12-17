// #274: GPU children of one template in one dispatch per kernel (LiberaFxGodotGpuBatch.h, docs/design/gpu-children.md).
#include "LiberaFxGodotGpuBatch.h"
#include "liberafx/gpu/LbGpuBatch.h"

#include <algorithm>
#include <atomic>
#include <cstring>

namespace liberafx::godot_adapter::gpu_runtime_detail {

namespace
{
std::atomic<bool> batchingEnabled{true};

// One dispatch covers at most 65535 x 64 threads; a pool stays below this many bytes of particles and custom data.
constexpr std::uint64_t kLbBatchMaximumThreads = 65535ull * 64ull;
constexpr std::uint64_t kLbBatchMaximumPoolBytes = 256ull * 1024ull * 1024ull;
constexpr auto kLbInstanceRowBytes = liberafx::gpu_batch::kLbInstanceRows * 16u;
constexpr auto kLbMappingRowBytes = liberafx::gpu_batch::kLbFieldMappingRows * 16u;
static_assert(liberafx::gpu_batch::kLbFieldMappingRows * 16u == kLbFieldMappingBytes,
    "a pool slot holds one system's field rows");

auto registerCount(const Emitter& emitter) -> std::uint32_t
{
    return emitter.particleResources().registerCount;
}

auto customWords(const Emitter& emitter) -> std::uint64_t
{
    return std::uint64_t{emitter.capacity} * emitter.customFloatStride;
}

auto sameShape(const Emitter& a, const Emitter& b) -> bool
{
    const auto& ra = a.particleResources();
    const auto& rb = b.particleResources();
    return a.containerId == b.containerId && a.nodeId == b.nodeId && a.capacity == b.capacity &&
        a.customFloatStride == b.customFloatStride && ra.registerCount == rb.registerCount &&
        ra.kernelResources[0].packetBytes == rb.kernelResources[0].packetBytes &&
        ra.kernelResources[1].packetBytes == rb.kernelResources[1].packetBytes && ra.flowMaps == rb.flowMaps;
}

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

void freePool(RenderingDevice& device, GpuBatchPool& pool)
{
    freeUniforms(device, pool);
    freeRid(device, pool.particles);
    freeRid(device, pool.custom);
    freeRid(device, pool.registers);
    freeRid(device, pool.mappings);
    freeRid(device, pool.instances);
    pool.slots = 0;
}

// Storage for `slots` members (grows by doubling, never shrinks while the template plays).
auto reservePool(RenderingDevice& device, GpuBatchPool& pool, std::uint32_t slots) -> bool
{
    if (slots <= pool.slots && pool.particles.is_valid()) return true;
    auto grown = std::max(slots, pool.slots * 2u);
    const auto perSlotThreads = std::max<std::uint64_t>(1, pool.capacity);
    grown = static_cast<std::uint32_t>(std::min<std::uint64_t>(grown, kLbBatchMaximumThreads / perSlotThreads));
    freePool(device, pool);
    const auto capacity = std::uint64_t{pool.capacity};
    const auto custom = std::max<std::uint64_t>(1, capacity * pool.customStride);
    pool.particles = device.storage_buffer_create(static_cast<std::uint32_t>(grown * capacity * kLbParticleStride));
    pool.custom = device.storage_buffer_create(static_cast<std::uint32_t>(grown * custom * 4u));
    pool.registers = device.storage_buffer_create(static_cast<std::uint32_t>(
        std::max<std::uint64_t>(4, grown * capacity * pool.registerCount * 4u)));
    pool.mappings = device.storage_buffer_create(grown * kLbMappingRowBytes);
    pool.instances = device.storage_buffer_create(grown * kLbInstanceRowBytes);
    if (!pool.particles.is_valid() || !pool.custom.is_valid() || !pool.registers.is_valid() ||
        !pool.mappings.is_valid() || !pool.instances.is_valid())
    {
        freePool(device, pool);
        return false;
    }
    pool.slots = grown;
    return true;
}

// The spawn and update bindings of the pool: the shared interpreter's layout (createKernelUniforms) over pool buffers.
auto bindPool(RenderingDevice& device, const RID& shader, const RID& fieldSampler, const RID& emptyField,
    const std::array<RID, 3>& standIns, GpuBatchPool& pool, const Emitter& leader) -> bool
{
    const auto& owner = leader.particleResources();
    auto valid = pool.uniforms[0].is_valid() && device.uniform_set_is_valid(pool.uniforms[0]) &&
        pool.uniforms[1].is_valid() && device.uniform_set_is_valid(pool.uniforms[1]);
    // The packets, events and spawn state belong to the leader; the template's members hold equal packets. A freed
    // leader buffer invalidates the sets (Godot frees dependent uniform sets), a new leader rebinds them.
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

void putRow(std::uint8_t* row, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t w)
{
    putWord(row, x);
    putWord(row + 4, y);
    putWord(row + 8, z);
    putWord(row + 12, w);
}

// Rows 0-7 of one slot (GpuParticle.lsl, Instances mode).
void writeInstanceRows(std::uint8_t* rows, std::uint32_t slot, const Emitter& emitter, const GpuParticleStep& step)
{
    auto* row = rows + std::size_t{slot} * kLbInstanceRowBytes;
    std::fill_n(row, kLbInstanceRowBytes, std::uint8_t{0});
    putRow(row, step.count ? step.spawnStart % emitter.capacity : 0u, step.count, step.spawnTotal, emitter.seed);
    putFloat(row + 16, step.delta);
    putFloat(row + 20, step.time);
    putWord(row + 24, emitter.qualityTier);
    putFloat(row + 28, 1.0f); // #278: active
    // Row 2: EmitterPosition stays zero (simulation is emitter-local, as on the single path).
    for (auto i = 0u; i < 16u; ++i) putFloat(row + 48 + i * 4u, emitter.emitterTransform[i]);
    putWord(row + 112, slot * liberafx::gpu_batch::kLbFieldMappingRows);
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
    return emitter.batchFallback == static_cast<std::uint8_t>(liberafx::gpu_batch::Fallback::None) &&
        !emitter.qualityStopped && !owner.writeSealed && !owner.executionTrace.is_valid() && !owner.volumeFields.is_valid() &&
        owner.worldFieldWords == 0 && !emitter.constraints.enabled && emitter.eventSpawnPerEvent == 0 &&
        emitter.capacity > 0 && owner.particles.is_valid() && owner.customStorage.is_valid() &&
        owner.kernelResources[0].storage.is_valid() && owner.kernelResources[1].storage.is_valid();
}

auto fitsGpuBatch(const Emitter& emitter) noexcept -> bool
{
    return canJoinGpuBatch(emitter) && kLbBatchMaximumThreads / std::max<std::uint64_t>(1, emitter.capacity) >= 2;
}

auto prepareGpuBatches(RenderingDevice& device, const RID& shader, const RID& fieldSampler, const RID& emptyField,
    const std::array<RID, 3>& standIns, std::vector<Emitter>& emitters, std::deque<GpuBatchPool>& pools,
    double elapsed, double delta, double spawnPerSecond, std::vector<GpuBatchRound>& rounds,
    std::vector<bool>& batched) -> bool
{
    rounds.clear();
    batched.assign(emitters.size(), false);
    for (auto& pool : pools) pool.used = false;
    if (!gpuBatching()) return true;
    auto candidates = std::vector<GpuBatchCandidate>{};
    candidates.reserve(emitters.size());
    for (auto& emitter : emitters) candidates.push_back({&emitter, elapsed, delta, spawnPerSecond});
    auto joined = std::vector<bool>{};
    if (!prepareGpuBatchCandidates(device, shader, fieldSampler, emptyField, standIns, candidates, 2, pools, rounds, joined))
        return false;
    for (auto index = std::size_t{}; index < emitters.size(); ++index) batched[index] = joined[index];
    return true;
}

auto prepareGpuBatchCandidates(RenderingDevice& device, const RID& shader, const RID& fieldSampler, const RID& emptyField,
    const std::array<RID, 3>& standIns, const std::vector<GpuBatchCandidate>& candidates, std::size_t minimum,
    std::deque<GpuBatchPool>& pools, std::vector<GpuBatchRound>& rounds, std::vector<bool>& batched) -> bool
{
    batched.assign(candidates.size(), false);
    // Candidate groups: emitters of one template and shape, in candidate order.
    auto groups = std::vector<std::vector<std::size_t>>{};
    for (auto index = std::size_t{}; index < candidates.size(); ++index)
    {
        if (!canJoinGpuBatch(*candidates[index].emitter)) continue;
        auto found = std::find_if(groups.begin(), groups.end(),
            [&](const auto& group) { return sameShape(*candidates[group.front()].emitter, *candidates[index].emitter); });
        if (found == groups.end()) groups.push_back({index});
        else found->push_back(index);
    }
    for (const auto& group : groups)
    {
        if (group.size() < minimum) continue;
        const auto& leader = *candidates[group.front()].emitter;
        const auto capacity = std::uint64_t{leader.capacity};
        const auto bytesPerSlot = capacity * kLbParticleStride + std::max<std::uint64_t>(1, customWords(leader)) * 4u +
            capacity * registerCount(leader) * 4u;
        const auto perPool = static_cast<std::size_t>(std::max<std::uint64_t>(2, std::min(
            kLbBatchMaximumThreads / std::max<std::uint64_t>(1, capacity), kLbBatchMaximumPoolBytes / std::max<std::uint64_t>(1, bytesPerSlot))));
        if (kLbBatchMaximumThreads / std::max<std::uint64_t>(1, capacity) < 2) continue; // one system fills a dispatch
        for (auto first = std::size_t{}; first < group.size(); first += perPool)
        {
            const auto last = std::min(group.size(), first + perPool);
            if (last - first < minimum) break; // a lone remainder keeps its own dispatches
            // The pool of this chunk: one per (template, node, chunk) in pool order.
            auto pool = std::find_if(pools.begin(), pools.end(), [&](const GpuBatchPool& candidate) {
                return !candidate.used && candidate.container == leader.containerId && candidate.node == leader.nodeId &&
                    candidate.capacity == leader.capacity && candidate.customStride == leader.customFloatStride &&
                    candidate.registerCount == registerCount(leader);
            });
            if (pool == pools.end())
            {
                pools.push_back({});
                pool = std::prev(pools.end());
                pool->container = leader.containerId;
                pool->node = leader.nodeId;
                pool->capacity = leader.capacity;
                pool->customStride = leader.customFloatStride;
                pool->registerCount = registerCount(leader);
            }
            pool->used = true;
            auto round = GpuBatchRound{&*pool, {}};
            for (auto at = first; at < last; ++at)
            {
                const auto& candidate = candidates[group[at]];
                auto& emitter = *candidate.emitter;
                auto step = GpuParticleStep{};
                batched[group[at]] = true; // stepped here, or nothing to step this frame
                if (!prepareParticleStep(emitter, candidate.elapsed, candidate.delta, candidate.spawnPerSecond, false, step)) continue;
                round.members.push_back({&emitter, step});
            }
            if (round.members.empty()) continue;
            const auto slots = static_cast<std::uint32_t>(round.members.size());
            if (!reservePool(device, *pool, slots)) return false;
            if (!bindPool(device, shader, fieldSampler, emptyField, standIns, *pool, *round.members.front().emitter))
                return false;
            if (pool->instanceRows.size() < slots * kLbInstanceRowBytes &&
                pool->instanceRows.resize(slots * kLbInstanceRowBytes) != OK) return false;
            if (pool->mappingRows.size() < slots * kLbMappingRowBytes &&
                pool->mappingRows.resize(slots * kLbMappingRowBytes) != OK) return false;
            auto* rows = pool->instanceRows.ptrw();
            auto* mappings = pool->mappingRows.ptrw();
            const auto particleBytes = capacity * kLbParticleStride;
            const auto customBytes = customWords(leader) * 4u;
            for (auto slot = 0u; slot < slots; ++slot)
            {
                const auto& member = round.members[slot];
                auto& owner = member.emitter->particleResources();
                writeInstanceRows(rows, slot, *member.emitter, member.step);
                std::memcpy(mappings + std::size_t{slot} * kLbMappingRowBytes, owner.fieldMappingData.ptr(), kLbMappingRowBytes);
                if (device.buffer_copy(owner.particles, pool->particles, 0, slot * particleBytes, particleBytes) != OK)
                    return false;
                if (customBytes > 0 &&
                    device.buffer_copy(owner.customStorage, pool->custom, 0, slot * customBytes, customBytes) != OK)
                    return false;
            }
            if (device.buffer_update(pool->instances, 0, slots * kLbInstanceRowBytes, pool->instanceRows) != OK ||
                device.buffer_update(pool->mappings, 0, slots * kLbMappingRowBytes, pool->mappingRows) != OK)
                return false;
            countGpuDispatch(0, 0, 2);
            rounds.push_back(std::move(round));
        }
    }
    return true;
}

void recordGpuBatches(RenderingDevice& device, std::int64_t list, PackedByteArray& pushConstants,
    const std::vector<GpuBatchRound>& rounds)
{
    for (const auto& round : rounds)
    {
        const auto& pool = *round.pool;
        const auto slots = static_cast<std::uint32_t>(round.members.size());
        auto* parameters = pushConstants.ptrw();
        std::fill_n(parameters, kLbPushConstantBytes, std::uint8_t{0});
        putWord(parameters, pool.capacity);
        putWord(parameters + 4, slots); // batched: the slot count
        putWord(parameters + 8, liberafx::gpu_batch::kLbBatchedSpawnCount);
        const auto groups = (slots * pool.capacity + 63u) / 64u;
        const auto spawns = std::any_of(round.members.begin(), round.members.end(),
            [](const auto& member) { return member.step.count != 0; });
        if (spawns)
        {
            device.compute_list_bind_uniform_set(list, pool.uniforms[0], 0);
            device.compute_list_set_push_constant(list, pushConstants, kLbPushConstantBytes);
            device.compute_list_dispatch(list, groups, 1, 1);
            countGpuDispatch(0, 1, 0);
            device.compute_list_add_barrier(list);
        }
        device.compute_list_bind_uniform_set(list, pool.uniforms[1], 0);
        device.compute_list_set_push_constant(list, pushConstants, kLbPushConstantBytes);
        device.compute_list_dispatch(list, groups, 1, 1);
        countGpuDispatch(0, 1, 0);
        device.compute_list_add_barrier(list);
    }
}

auto finishGpuBatches(RenderingDevice& device, const std::vector<GpuBatchRound>& rounds) -> bool
{
    for (const auto& round : rounds)
    {
        const auto& pool = *round.pool;
        const auto particleBytes = std::uint64_t{pool.capacity} * kLbParticleStride;
        const auto customBytes = std::uint64_t{pool.capacity} * pool.customStride * 4u;
        for (auto slot = 0u; slot < round.members.size(); ++slot)
        {
            auto& owner = round.members[slot].emitter->particleResources();
            if (device.buffer_copy(pool.particles, owner.particles, slot * particleBytes, 0, particleBytes) != OK)
                return false;
            if (customBytes > 0 &&
                device.buffer_copy(pool.custom, owner.customStorage, slot * customBytes, 0, customBytes) != OK)
                return false;
        }
    }
    return true;
}

auto gpuBatchPoolBytes(const GpuBatchPool& pool) -> std::uint64_t
{
    if (!pool.particles.is_valid()) return 0;
    const auto slots = std::uint64_t{pool.slots};
    const auto capacity = std::uint64_t{pool.capacity};
    return slots * (capacity * kLbParticleStride + std::max<std::uint64_t>(1, capacity * pool.customStride) * 4u +
        capacity * pool.registerCount * 4u + kLbMappingRowBytes + kLbInstanceRowBytes);
}

void releaseGpuBatchPools(RenderingDevice& device, std::deque<GpuBatchPool>& pools)
{
    for (auto& pool : pools) freePool(device, pool);
    pools.clear();
}

} // namespace liberafx::godot_adapter::gpu_runtime_detail
