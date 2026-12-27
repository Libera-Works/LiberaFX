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

// A scratch of the chunk not taken since beginGpuBatches.
auto takeScratch(GpuPoolChunk& chunk) -> GpuBatchPool&
{
    auto found = std::find_if(chunk.scratch.begin(), chunk.scratch.end(), [](const GpuBatchPool& scratch) { return scratch.tag != prepareTag; });
    auto& free = found != chunk.scratch.end() ? *found : chunk.scratch.emplace_back();
    free.tag = prepareTag;
    return free;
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

auto canPutOffGpuStep(const Emitter& emitter) noexcept -> bool
{
    const auto& owner = emitter.particleResources();
    return gpuBatching() && owner.pooled() && !emitter.qualityStopped &&
        emitter.batchFallback == static_cast<std::uint8_t>(liberafx::gpu_batch::Fallback::None) &&
        owner.kernelResources[0].storage.is_valid() && owner.kernelResources[1].storage.is_valid();
}

void beginGpuBatches() noexcept
{
    ++prepareTag;
}

auto prepareGpuBatch(RenderingDevice& device, const GpuStepContext& context, const std::vector<GpuBatchMember>& members) -> GpuBatchRound
{
    const auto& first = members.front().emitter->particleResources();
    auto& chunk = *first.poolPlace.chunk;
    auto& round = takeScratch(chunk);
    round.members.clear();
    for (const auto& member : members) round.members.push_back({member.emitter->particleResources().poolPlace.place.slot, member.input});
    auto batch = gpu_work::ParticleBatchInput{};
    batch.capacity = chunk.capacity;
    batch.registerWords = chunk.registerWords;
    batch.spawnPerSlot = gpuLiveOnly() ? 0u : 1u;
    batch.memberCount = static_cast<std::uint32_t>(round.members.size());
    batch.members = round.members.data();
    auto buffers = kLbStepBuffers;
    buffers.registers = buffers.fieldMappings = gpu_work::kLbUnbound;
    round.builder.reset();
    gpu_work::addParticleBatch(round.builder, batch, buffers);
    // The packets, events and spawn state belong to the first system; the others hold equal packets and write none of the rest.
    auto given = stepBuffers(first, context);
    given[GivenWorldFields] = context.emptyWorldFields;
    round.work.sampler = context.sampler;
    if (!prepareGpuWork(device, *context.programs, round.builder.view(), given.data(), GivenStepBuffers, round.work)) return nullptr;
    countGpuDispatch(0, 0, 2);
    return &round;
}

auto recordGpuBatch(RenderingDevice& device, const GpuStepContext& context, std::int64_t list, GpuBatchRound round) -> bool
{
    const auto work = round->builder.view();
    countStepDispatches(work);
    return dispatchGpuWork(device, *context.programs, work, round->work, list);
}

void releaseGpuBatchScratch(RenderingDevice& device, GpuBatchPool& pool)
{
    pool.work.release(device);
}

} // namespace liberafx::godot_adapter::gpu_runtime_detail
