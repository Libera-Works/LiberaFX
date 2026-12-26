// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): K children per event of a GPU Event Points set, decided on
// the GPU. SpawnState (binding 13, 16 words, Core LbGpuEventSpawn.h) keeps the emitter's ring; PrepareSpawn (1 thread)
// decides each step's range before the Spawn packet, which then reads it (SpawnCount 0xffffffff).
#pragma once
#include "LiberaFxGodotGpuDetail.h"

#include <atomic>
#include <cstdint>
#include <memory>

namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;
struct EmitterResources;
struct EmitterTemplate;

// #399: the children that were not born because one step asked for more than the capacity: SpawnState[5] comes back 2-3 frames
// late, one download at a time and only after a step that took events, never waited for. `total` is the renderer's sum over all
// systems, which outlives them; `seen` belongs to one SpawnState, so a new state gets a new reader.
struct GpuEventSpawnDrops {
    explicit GpuEventSpawnDrops(const std::shared_ptr<std::atomic<std::uint64_t>>& sum) : total(sum) {}
    std::shared_ptr<std::atomic<std::uint64_t>> total;
    std::atomic<bool> pending{false};
    std::uint32_t seen = 0; // written by the download that is pending
};

struct GpuEventSpawnPipeline {
    godot::RID shader, pipeline;
    // Borrowed from the renderer for the PrepareSpawn uniform sets.
    godot::RID fieldSampler, emptyField;
    const std::array<godot::RID, 2>* standIns = nullptr;
    auto ready() const -> bool { return pipeline.is_valid(); }
    auto create(godot::RenderingDevice& device, godot::String& error) -> Result;
};

// Render thread: compiles PrepareSpawn when an emitter or a template spawns per GPU event.
auto prepareEventSpawnPipeline(godot::RenderingDevice& device, GpuEventSpawnPipeline& pipeline,
    const std::vector<Emitter>& emitters, const std::vector<EmitterTemplate>& templates, godot::String& error) -> Result;

// The emitter's SpawnState: its initial words for an event spawn, a zeroed stand-in for every other emitter.
auto createSpawnState(godot::RenderingDevice& device, const Emitter& emitter) -> godot::RID;

// Inside the interpreter's compute list, before the Spawn packet: PrepareSpawn with SpawnCount = count (bit 31 on the
// first step after the frame's install), then SpawnCount 0xffffffff in `parameters` and the interpreter pipeline
// bound again. False: the emitter has no event spawn (nothing recorded).
auto recordPrepareSpawn(godot::RenderingDevice& device, std::int64_t list, const GpuEventSpawnPipeline& pipeline,
    Emitter& emitter, EmitterResources& resourceOwner, godot::PackedByteArray& parameters, std::uint32_t count,
    const godot::RID& interpreterPipeline) -> bool;

// Render thread, outside a compute list: starts the download of the dropped children when a step took events. False: it failed.
auto recordEventSpawnReadback(godot::RenderingDevice& device, const Emitter& emitter, EmitterResources& resourceOwner,
    const std::shared_ptr<std::atomic<std::uint64_t>>& total) -> bool;

} // namespace liberafx::godot_adapter::gpu_detail
