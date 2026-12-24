// #274 / #278 (docs/design/gpu-children.md): the GPU systems of one shared pool (one program content, in any player or
// package: LiberaFxGodotGpuPool.h) step together, one dispatch per kernel over a range of a chunk's slots, with each
// instance's values (spawn range, seed, delta, time, quality tier, emitter rows, field rows) as data in the Instances
// rows. The particles live in the chunk, so nothing is copied; rows of slots without a step this round stay zero and
// the shader leaves those slots alone. Systems that cannot join (gpu_batch::Fallback, trace, World Field data, a Fluid
// 3D grid, not pooled) keep their own dispatches.
#pragma once
#include "LiberaFxGodotGpuDetail.h"

#include <deque>
#include <vector>

namespace liberafx::godot_adapter::gpu_runtime_detail {

// The batch passes' scratch over one pool chunk (render thread): registers, field and instance rows, and the spawn and
// update bindings over the chunk's particles and custom data. Rebuilt when the slot range outgrows it or the packets
// or flow maps it binds change.
struct GpuBatchPool
{
    godot::RID particles, custom; // the chunk's, not owned
    std::uint32_t capacity = 0, customStride = 0, registerCount = 0, slots = 0;
    godot::RID registers, mappings, instances;
    std::array<godot::RID, 2> uniforms{};
    std::array<godot::RID, 2> boundPackets{};
    std::array<godot::RID, kLbMaxFlowResources> boundFlowMaps{};
    godot::RID boundEvents, boundSpawnState;
    godot::PackedByteArray instanceRows, mappingRows;
    std::uint64_t tag = 0; // the prepare call that last took it
};

// A round's members this step: the emitter and its prepared step.
struct GpuBatchMember
{
    Emitter* emitter = nullptr;
    GpuParticleStep step;
};

// One dispatch per kernel over the chunk slots [first, first + count).
struct GpuBatchRound
{
    GpuBatchPool* pool = nullptr;
    std::uint32_t first = 0, count = 0;
    std::uint32_t spawnThreads = 0; // #309: one a spawn, the slots' ranges one after another
    std::vector<GpuBatchMember> members;
};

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
auto prepareGpuBatches(godot::RenderingDevice& device, const godot::RID& shader, const godot::RID& fieldSampler,
    const godot::RID& emptyField, const std::array<godot::RID, 2>& standIns, std::vector<Emitter>& emitters,
    double elapsed, double delta, double spawnPerSecond, std::vector<GpuBatchRound>& rounds, std::vector<bool>& batched) -> bool;
// prepareGpuBatches over any systems (the world scope: every player's), groups of at least `minimum`; `batched[i]`
// marks the candidates recorded here. Appends to `rounds`.
auto prepareGpuBatchCandidates(godot::RenderingDevice& device, const godot::RID& shader, const godot::RID& fieldSampler,
    const godot::RID& emptyField, const std::array<godot::RID, 2>& standIns, const std::vector<GpuBatchCandidate>& candidates,
    std::size_t minimum, std::vector<GpuBatchRound>& rounds, std::vector<bool>& batched) -> bool;
// Inside the compute list (interpreter pipeline bound): one spawn and one update dispatch per round.
void recordGpuBatches(godot::RenderingDevice& device, std::int64_t list, godot::PackedByteArray& pushConstants,
    const std::vector<GpuBatchRound>& rounds);
// A scratch's allocated bytes (registers, field and instance rows).
auto gpuBatchScratchBytes(const GpuBatchPool& pool) -> std::uint64_t;
// Frees a scratch's buffers and bindings (render thread).
void releaseGpuBatchScratch(godot::RenderingDevice& device, GpuBatchPool& pool);

} // namespace liberafx::godot_adapter::gpu_runtime_detail
