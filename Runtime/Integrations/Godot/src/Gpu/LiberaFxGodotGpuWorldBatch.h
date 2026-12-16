// #278 prototype B (docs/design/gpu-children.md §8.3), measurement only: the GPU systems of one template across every
// player of a package step in one pool. Between beginGpuWorldBatch and endGpuWorldBatch (main thread, test hooks), a
// player's advance hands its joining systems over and defers the rest of its render-thread work; endGpuWorldBatch records
// one compute list for every pool, copies back and runs the deferred work in advance order. Fixed-step players keep A.
#pragma once
#include "LiberaFxGodotGpuBatch.h"

#include <functional>

namespace liberafx::godot_adapter::gpu_runtime_detail {

struct GpuWorldBatchContext
{
    godot::RenderingDevice* device = nullptr;
    godot::RID shader, fieldSampler, emptyField, pipeline;
    std::array<godot::RID, 3> standIns{};
    // Runs a task on Godot's render thread (the first player's queue).
    std::function<Result(std::function<Result()>)> run;
};

void setGpuBatchAcrossPlayers(bool enabled) noexcept;
auto gpuBatchAcrossPlayers() noexcept -> bool;
void beginGpuWorldBatch() noexcept;
// A world scope is open and batching is on: advances defer to it.
auto gpuWorldBatchOpen() noexcept -> bool;
// Render thread, inside a player's advance: its systems that can join (`batched` marks them) and the rest of its frame.
void addGpuWorldBatch(const GpuWorldBatchContext& context, std::vector<Emitter>& emitters, double elapsed, double delta,
    double spawnPerSecond, std::vector<bool>& batched, std::function<Result()> rest);
// Main thread: steps every pool, then the deferred work. Ok when every part succeeded.
auto endGpuWorldBatch() -> Result;
// The world pools' storage: allocated bytes and the slots in use / allocated (memory report).
struct GpuWorldBatchMemory
{
    std::uint64_t bytes = 0;
    std::uint64_t slotsUsed = 0, slotsAllocated = 0, pools = 0;
};
auto gpuWorldBatchMemory() noexcept -> GpuWorldBatchMemory;
// Frees the world pools (render thread of the given context's device).
void releaseGpuWorldBatch();

} // namespace liberafx::godot_adapter::gpu_runtime_detail
