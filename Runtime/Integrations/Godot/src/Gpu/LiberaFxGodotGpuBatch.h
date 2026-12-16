// #274 (docs/design/gpu-children.md): the GPU systems of one Spawnable template inside one player step together, one
// dispatch per kernel over slots x capacity, with each instance's values (spawn range, seed, delta, time, quality tier,
// emitter rows, field rows) as data in the Instances rows. Stage 1: a pool per template, the members' particles copied
// in before the compute list and back after it. Systems that cannot join (gpu_batch::Fallback, trace, World Field data,
// a Fluid 3D grid) keep their own dispatches.
#pragma once
#include "LiberaFxGodotGpuDetail.h"

#include <deque>
#include <vector>

namespace liberafx::godot_adapter::gpu_runtime_detail {

// One template's pool (render thread). Grows to the largest slot count seen; the bindings are rebuilt when a member
// set changes the packets or flow maps they point at. Pools live in a deque, so rounds keep pointing at theirs.
struct GpuBatchPool
{
    NodeId container{}, node{};
    std::uint32_t capacity = 0, customStride = 0, registerCount = 0, slots = 0;
    godot::RID particles, custom, registers, mappings, instances;
    std::array<godot::RID, 2> uniforms{};
    std::array<godot::RID, 2> boundPackets{};
    std::array<godot::RID, kLbMaxFlowResources> boundFlowMaps{};
    godot::RID boundEvents, boundSpawnState;
    godot::PackedByteArray instanceRows, mappingRows;
    bool used = false;
};

// A pool's members this step: the emitter and its prepared step.
struct GpuBatchMember
{
    Emitter* emitter = nullptr;
    GpuParticleStep step;
};

struct GpuBatchRound
{
    GpuBatchPool* pool = nullptr;
    std::vector<GpuBatchMember> members;
};

// Test hooks and timings: batching on (default) or every system on its own.
void setGpuBatching(bool enabled) noexcept;
auto gpuBatching() noexcept -> bool;

// Can this emitter share its template's pool this frame?
auto canJoinGpuBatch(const Emitter& emitter) noexcept -> bool;
// canJoinGpuBatch, and two of its systems fit one dispatch.
auto fitsGpuBatch(const Emitter& emitter) noexcept -> bool;

// One system that may join a pool, with its step's clock.
struct GpuBatchCandidate
{
    Emitter* emitter = nullptr;
    double elapsed = 0, delta = 0, spawnPerSecond = 0;
};

// Groups the joining emitters of `emitters` by template (2 or more), prepares their steps (advancing their spawn state)
// and records the copies into the pools; `batched[i]` marks the emitters recorded here. Outside a compute list.
auto prepareGpuBatches(godot::RenderingDevice& device, const godot::RID& shader, const godot::RID& fieldSampler,
    const godot::RID& emptyField, const std::array<godot::RID, 3>& standIns, std::vector<Emitter>& emitters,
    std::deque<GpuBatchPool>& pools, double elapsed, double delta, double spawnPerSecond,
    std::vector<GpuBatchRound>& rounds, std::vector<bool>& batched) -> bool;
// prepareGpuBatches over any systems (#278 prototype B: the systems of every player of a package), groups of at least
// `minimum`; `batched[i]` marks the candidates recorded here. Appends to `rounds`.
auto prepareGpuBatchCandidates(godot::RenderingDevice& device, const godot::RID& shader, const godot::RID& fieldSampler,
    const godot::RID& emptyField, const std::array<godot::RID, 3>& standIns, const std::vector<GpuBatchCandidate>& candidates,
    std::size_t minimum, std::deque<GpuBatchPool>& pools, std::vector<GpuBatchRound>& rounds, std::vector<bool>& batched) -> bool;
// Inside the compute list (interpreter pipeline bound): one spawn and one update dispatch per round.
void recordGpuBatches(godot::RenderingDevice& device, std::int64_t list, godot::PackedByteArray& pushConstants,
    const std::vector<GpuBatchRound>& rounds);
// After the compute list: the pool slices back into the members' buffers.
auto finishGpuBatches(godot::RenderingDevice& device, const std::vector<GpuBatchRound>& rounds) -> bool;
// A pool's allocated bytes (particles, custom data, registers, field and instance rows).
auto gpuBatchPoolBytes(const GpuBatchPool& pool) -> std::uint64_t;
// Frees the pools (render thread).
void releaseGpuBatchPools(godot::RenderingDevice& device, std::deque<GpuBatchPool>& pools);

} // namespace liberafx::godot_adapter::gpu_runtime_detail
