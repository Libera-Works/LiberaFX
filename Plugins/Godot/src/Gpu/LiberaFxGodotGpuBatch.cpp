// #274 / #278: GPU systems of one pool in one dispatch per kernel (LiberaFxGodotGpuBatch.h, docs/design/gpu-children.md).
#include "LiberaFxGodotGpuBatch.h"
#include "LiberaFxGodotGpuPool.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"

#include <algorithm>
#include <atomic>

namespace liberafx::godot_adapter::gpu_runtime_detail {

namespace
{
std::atomic<bool> batchingEnabled{true};
std::uint64_t prepareTag = 0;

static_assert(liberafx::gpu_batch::kLbFieldMappingRows * 16u == kLbFieldMappingBytes, "a pool slot holds one system's field rows");

// A scratch of the chunk not taken by this prepare call.
auto takeScratch(GpuPoolChunk& chunk) -> GpuBatchPool&
{
    auto found = std::find_if(chunk.scratch.begin(), chunk.scratch.end(), [](const GpuBatchPool& scratch) { return scratch.tag != prepareTag; });
    auto& free = found != chunk.scratch.end() ? *found : chunk.scratch.emplace_back();
    free.tag = prepareTag;
    return free;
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
        !emitter.qualityStopped &&
        owner.worldFieldWords == 0 && emitter.constraints.empty() && emitter.eventSpawnPerEvent == 0 &&
        emitter.capacity > 0 && owner.kernelResources[0].storage.is_valid() && owner.kernelResources[1].storage.is_valid();
}

auto prepareGpuBatches(RenderingDevice& device, const GpuStepContext& context, std::vector<Emitter>& emitters, double elapsed, double delta, double spawnPerSecond,
    std::vector<GpuBatchRound>& rounds, std::vector<bool>& batched) -> bool
{
    rounds.clear();
    batched.assign(emitters.size(), false);
    if (!gpuBatching()) return true;
    auto candidates = std::vector<GpuBatchCandidate>{};
    candidates.reserve(emitters.size());
    for (auto& emitter : emitters) candidates.push_back({&emitter, elapsed, delta, spawnPerSecond});
    auto joined = std::vector<bool>{};
    if (!prepareGpuBatchCandidates(device, context, candidates, 2, rounds, joined))
        return false;
    for (auto index = std::size_t{}; index < emitters.size(); ++index) batched[index] = joined[index];
    return true;
}

auto prepareGpuBatchCandidates(RenderingDevice& device, const GpuStepContext& context, const std::vector<GpuBatchCandidate>& candidates, std::size_t minimum,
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
        auto& round = takeScratch(chunk);
        round.steps.clear();
        for (const auto index : group)
        {
            const auto& candidate = candidates[index];
            auto& emitter = *candidate.emitter;
            auto step = GpuParticleStep{};
            batched[index] = true; // stepped here, or nothing to step this frame
            if (!prepareParticleStep(emitter, candidate.elapsed, candidate.delta, candidate.spawnPerSecond, step)) continue;
            const auto& resources = emitter.particleResources();
            auto& [slot, input] = round.steps.emplace_back(resources.poolPlace.slot, stepInput(emitter, step));
            input.fieldMappings = reinterpret_cast<const float*>(resources.fieldMappingData.ptr());
        }
        if (round.steps.empty()) continue;
        std::sort(round.steps.begin(), round.steps.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        round.members.clear();
        for (const auto& [slot, input] : round.steps) round.members.push_back({slot, &input});
        auto batch = gpu_work::ParticleBatchInput{};
        batch.capacity = chunk.pool->capacity;
        batch.registerWords = chunk.pool->registerCount;
        batch.spawnPerSlot = gpuLiveOnly() ? 0u : 1u;
        batch.memberCount = static_cast<std::uint32_t>(round.members.size());
        batch.members = round.members.data();
        auto buffers = kLbStepBuffers;
        buffers.registers = buffers.fieldMappings = gpu_work::kLbUnbound;
        round.builder.reset();
        gpu_work::addParticleBatch(round.builder, batch, buffers);
        // The packets, events and spawn state belong to the first system; the others hold equal packets and write none of the rest.
        auto given = stepBuffers(candidates[group.front()].emitter->particleResources(), context);
        given[GivenParticles] = chunk.particles;
        given[GivenCustom] = chunk.custom;
        given[GivenWorldFields] = context.emptyWorldFields;
        round.work.sampler = context.sampler;
        if (!prepareGpuWork(device, *context.programs, round.builder.view(), given.data(), GivenStepBuffers, round.work)) return false;
        countGpuDispatch(0, 0, 2);
        rounds.push_back(&round);
    }
    return true;
}

void recordGpuBatches(RenderingDevice& device, const GpuStepContext& context, std::int64_t list, const std::vector<GpuBatchRound>& rounds)
{
    for (auto* round : rounds)
    {
        const auto work = round->builder.view();
        dispatchGpuWork(device, *context.programs, work, round->work, list);
        countStepDispatches(work);
    }
}

auto gpuBatchScratchBytes(const GpuBatchPool& pool) -> std::uint64_t
{
    return pool.work.bytes();
}

void releaseGpuBatchScratch(RenderingDevice& device, GpuBatchPool& pool)
{
    pool.work.release(device);
}

} // namespace liberafx::godot_adapter::gpu_runtime_detail
