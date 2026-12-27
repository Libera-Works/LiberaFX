// #278, #574 (docs/design/gpu-children.md §8.2): the steps of pooled systems are put off, so that systems of several players run
// together. The shared effect world's advance (LiberaSharedEffectWorld) is one scope: between beginGpuWorldBatch and
// endGpuWorldBatch (main thread) a player reports its steps, with a fixed step also the copy before the last one, and the
// rest of its frame. At the end all of it runs in the order that Core gives (gpu_batch::StepOrder), then the rests in the order
// of the players. Outside a scope a player's steps run at the end of its own advance.
#pragma once
#include "LiberaFxGodotGpuBatch.h"

#include <functional>

namespace liberafx::godot_adapter::gpu_runtime_detail {

struct GpuWorldBatchContext
{
    godot::RenderingDevice* device = nullptr;
    GpuStepContext step; // the first player's
    // Runs a task on Godot's render thread (the first player's queue).
    std::function<Result(std::function<Result()>)> run;
};

void beginGpuWorldBatch() noexcept;
auto gpuWorldBatchOpen() noexcept -> bool;
// Render thread, inside a player's advance. The emitter stays where it is until the flush (settleGpuWorldBatch).
void addGpuWorldCopy(Emitter& emitter);
void addGpuWorldStep(Emitter& emitter, const gpu_work::ParticleStepInput& input); // copies the emitter's field mappings of now
// Once, after the player's entries: what draws them. Returns a number for settleGpuWorldBatch.
auto addGpuWorldRest(GpuWorldBatchContext context, std::function<Result()> rest) -> std::uint64_t;
// Render thread: runs everything that waits.
auto runGpuWorldBatch() -> Result;
// Main thread: a player whose emitters move or go away, or that ends, runs what waits first, when its own is still there.
void settleGpuWorldBatch(std::uint64_t added);
// Main thread. Ok when every part succeeded.
auto endGpuWorldBatch() -> Result;
// Drops a scope's pending work and context (test teardown).
void releaseGpuWorldBatch();

} // namespace liberafx::godot_adapter::gpu_runtime_detail
