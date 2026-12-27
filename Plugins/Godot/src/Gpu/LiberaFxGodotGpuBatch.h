// #274 / #278 (docs/design/gpu-children.md): the GPU systems of one shared pool (one program content, in any player or
// package: LiberaFxGodotGpuPool.h) step together, one dispatch per kernel over a range of a chunk's slots, with each
// instance's values (spawn range, seed, delta, time, quality tier, emitter rows, field rows) as data in the Instances
// rows. The particles live in the chunk, so nothing is copied; rows of slots without a step this round stay zero and
// the shader leaves those slots alone. Systems that cannot join (gpu_batch::Fallback, World Field data, a Fluid
// 3D grid, not pooled) keep their own dispatches.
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
    // The systems of the round, by slot, and what each of them does.
    std::vector<std::pair<std::uint32_t, gpu_work::ParticleStepInput>> steps;
    std::vector<gpu_work::ParticleBatchMember> members;
    std::uint64_t tag = 0; // the prepare call that last took it
};

// One dispatch per kernel over the chunk slots of the round's systems.
using GpuBatchRound = GpuBatchPool*;

// Test hooks and timings: batching on (default) or every system on its own.
void setGpuBatching(bool enabled) noexcept;
auto gpuBatching() noexcept -> bool;

// Can this emitter step in its pool this frame?
auto canJoinGpuBatch(const Emitter& emitter) noexcept -> bool;

// One system that may join, with its step's clock.
struct GpuBatchCandidate
{
    Emitter* emitter = nullptr;
    double elapsed = 0, delta = 0, spawnPerSecond = 0;
};

// The joining emitters of one player grouped by pool chunk (groups of 2 or more), their steps prepared (advancing their
// spawn state) and their rows uploaded; `batched[i]` marks the emitters recorded here. Outside a compute list.
auto prepareGpuBatches(godot::RenderingDevice& device, const GpuStepContext& context, std::vector<Emitter>& emitters,
    double elapsed, double delta, double spawnPerSecond, std::vector<GpuBatchRound>& rounds, std::vector<bool>& batched) -> bool;
// prepareGpuBatches over any systems (the world scope: every player's), groups of at least `minimum`; `batched[i]`
// marks the candidates recorded here. Appends to `rounds`.
auto prepareGpuBatchCandidates(godot::RenderingDevice& device, const GpuStepContext& context, const std::vector<GpuBatchCandidate>& candidates,
    std::size_t minimum, std::vector<GpuBatchRound>& rounds, std::vector<bool>& batched) -> bool;
// Inside the compute list: one spawn and one update dispatch per round.
void recordGpuBatches(godot::RenderingDevice& device, const GpuStepContext& context, std::int64_t list, const std::vector<GpuBatchRound>& rounds);
// A scratch's allocated bytes (registers, field and instance rows).
auto gpuBatchScratchBytes(const GpuBatchPool& pool) -> std::uint64_t;
// Frees a scratch's buffers and bindings (render thread).
void releaseGpuBatchScratch(godot::RenderingDevice& device, GpuBatchPool& pool);

} // namespace liberafx::godot_adapter::gpu_runtime_detail
