// #278 (docs/design/gpu-children.md §8): the world scope. The shared effect world's advance (LiberaSharedEffectWorld) is
// one scope: between beginGpuWorldBatch and endGpuWorldBatch (main thread) a player's advance hands its pooled systems
// over and defers the rest of its render-thread work; endGpuWorldBatch records one compute list with one dispatch per
// kernel and pool chunk across every player, then runs the deferred work in advance order. Fixed-step players batch
// their own systems (prepareGpuBatches).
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
    // The player's own rounds: a scope with one player records its pools in that player's compute list (a second list
    // for one player cost about 0.05-0.1 ms a frame).
    std::vector<GpuBatchRound>* rounds = nullptr;
};

void beginGpuWorldBatch() noexcept;
// A world scope is open and batching is on: advances defer to it.
auto gpuWorldBatchOpen() noexcept -> bool;
// Render thread, inside a player's advance: its systems that can join (`batched` marks them) and the rest of its frame.
void addGpuWorldBatch(const GpuWorldBatchContext& context, std::vector<Emitter>& emitters, double elapsed, double delta,
    double spawnPerSecond, std::vector<bool>& batched, std::function<Result()> rest);
// Main thread: steps every pool, then the deferred work. Ok when every part succeeded.
auto endGpuWorldBatch() -> Result;
// Drops a scope's pending work and context (test teardown).
void releaseGpuWorldBatch();

} // namespace liberafx::godot_adapter::gpu_runtime_detail
