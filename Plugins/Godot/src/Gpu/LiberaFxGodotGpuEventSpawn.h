// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): K children per event of a GPU Event Points set, decided on
// the GPU. SpawnState (binding 12, 16 words, Core LbGpuEventSpawn.h) keeps the emitter's ring; PrepareSpawn (1 thread)
// decides each step's range before the Spawn packet, which then reads it (SpawnCount 0xffffffff).
#pragma once
#include "LiberaFxGodotGpuDetail.h"

#include <atomic>
#include <cstdint>
#include <memory>

namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;
struct EmitterResources;

// #399: the children that were not born because one step asked for more than the capacity: SpawnState[5] comes back 2-3 frames
// late, one download at a time and only after a step that took events, never waited for. `total` is the renderer's sum over all
// systems, which outlives them; `seen` belongs to one SpawnState, so a new state gets a new reader.
struct GpuEventSpawnDrops {
    explicit GpuEventSpawnDrops(const std::shared_ptr<std::atomic<std::uint64_t>>& sum) : total(sum) {}
    std::shared_ptr<std::atomic<std::uint64_t>> total;
    std::atomic<bool> pending{false};
    std::uint32_t seen = 0; // written by the download that is pending
};

// The emitter's SpawnState: its initial words for an event spawn, a zeroed stand-in for every other emitter.
auto createSpawnState(godot::RenderingDevice& device, const Emitter& emitter) -> godot::RID;

// Render thread, outside a compute list: starts the download of the dropped children when a step took events. False: it failed.
auto recordEventSpawnReadback(godot::RenderingDevice& device, const Emitter& emitter, EmitterResources& resourceOwner,
    const std::shared_ptr<std::atomic<std::uint64_t>>& total) -> bool;

} // namespace liberafx::godot_adapter::gpu_detail
