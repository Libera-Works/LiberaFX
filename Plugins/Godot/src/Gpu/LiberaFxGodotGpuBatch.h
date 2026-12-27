// #274 / #278 (docs/design/gpu-children.md): the GPU systems of one shared pool (one program content, in any player or
// package: LiberaFxGodotGpuPool.h) step together, one dispatch per kernel over a range of a chunk's slots, with each
// instance's values (spawn range, seed, delta, time, quality tier, emitter rows, field rows) as data in the Instances
// rows. The particles live in the chunk, so nothing is copied; rows of slots without a step this round stay zero and
// the shader leaves those slots alone. Core says which systems step together (gpu_batch::StepOrder).
#pragma once
#include "LiberaFxGodotGpuDetail.h"

#include <deque>
#include <vector>

namespace liberafx::godot_adapter::gpu_runtime_detail {

// The work of one round over a pool chunk (render thread): Core's list and what the executor keeps for it: registers, field and instance rows, sets.
struct GpuBatchPool
{
    gpu_work::Builder builder;
    gpu_detail::GpuKeptBuffers work;
    std::vector<gpu_work::ParticleBatchMember> members;
    std::uint64_t tag = 0; // the beginGpuBatches that last took it
};

// One dispatch per kernel over the chunk slots of the round's systems.
using GpuBatchRound = GpuBatchPool*;

// Test hooks and timings: batching on (default) or every system on its own.
void setGpuBatching(bool enabled) noexcept;
auto gpuBatching() noexcept -> bool;

// Can this emitter's step be put off, to run with others of its pool (LiberaFxGodotGpuWorldBatch.h)?
auto canPutOffGpuStep(const Emitter& emitter) noexcept -> bool;

// The steps of several systems of one chunk, in the order of their slots. Outside a compute list.
struct GpuBatchMember
{
    const Emitter* emitter = nullptr;
    const gpu_work::ParticleStepInput* input = nullptr; // with its field mappings
};
// Core's list and its buffers; null: failed. A chunk takes another scratch for each batch since beginGpuBatches.
void beginGpuBatches() noexcept;
auto prepareGpuBatch(godot::RenderingDevice& device, const GpuStepContext& context, const std::vector<GpuBatchMember>& members) -> GpuBatchRound;
// Inside the compute list: one spawn and one update dispatch.
auto recordGpuBatch(godot::RenderingDevice& device, const GpuStepContext& context, std::int64_t list, GpuBatchRound round) -> bool;
// Frees a scratch's buffers and bindings (render thread).
void releaseGpuBatchScratch(godot::RenderingDevice& device, GpuBatchPool& pool);

} // namespace liberafx::godot_adapter::gpu_runtime_detail
