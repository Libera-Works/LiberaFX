// #278 (docs/design/gpu-children.md §8): the shared GPU particle pools. Every batchable GPU system (gpu_batch::Fallback
// None) keeps its particles and custom data in a slot of the pool of its program, across players and packages. Core
// decides pool, chunk, slot, growth and hold time (#574, LbGpuPool.h); here are the buffers of the chunks, which never
// move or grow, so the uniform sets bound to them stay valid. The kernels and draws of a system read its slot at
// ParticleBase = slot x capacity. Render thread only.
#pragma once
#include "LiberaFxGodotGpuBatch.h"

#include <memory>

namespace liberafx::godot_adapter::gpu_detail {

struct GpuPoolChunk
{
    godot::RID particles, custom;
    std::uint32_t capacity = 0, customWords = 0; // of a system
    std::uint32_t registerWords = 0;             // of a particle
    // The batch passes' bindings, registers and rows over this chunk (LiberaFxGodotGpuBatch.cpp); one per flow-map
    // set stepped in one frame.
    std::deque<gpu_runtime_detail::GpuBatchPool> scratch;
};

} // namespace liberafx::godot_adapter::gpu_detail

namespace liberafx::godot_adapter::gpu_runtime_detail {

// Can this system live in a pool: batching on (setGpuBatching: systems set up while it is off keep buffers of their own),
// batchable, no verification capture, its packets still at hand (setupEmitter, before they are uploaded and cleared).
auto canPoolEmitter(const Emitter& emitter) noexcept -> bool;
// A cleared slot for the emitter: sets particles, customStorage, poolPlace and
// particleBase. False when the device cannot allocate a chunk.
auto allocateGpuPoolSlot(godot::RenderingDevice& device, const Emitter& emitter, std::uint32_t registerCount,
    EmitterResources& resources) -> bool;
// Gives the slot back: particles and customStorage are forgotten, not freed; an emptied chunk waits out the hold.
void releaseGpuPoolSlot(EmitterResources& resources);
// Whether no other system has a slot of its pool.
auto aloneInGpuPool(const EmitterResources& resources) noexcept -> bool;
// Zeroes the slot's particles (a quality-stopped system).
auto clearGpuPoolSlot(godot::RenderingDevice& device, const Emitter& emitter) -> bool;

// A system's own particles (readbacks of the test hooks): its slot when pooled, else its whole buffer. Render thread.
auto readOwnParticles(godot::RenderingDevice& device, const EmitterResources& resources) -> godot::PackedByteArray;

// Render thread: frees the chunks empty for the hold (and pools left without one).
void trimGpuPools(godot::RenderingDevice& device);
// Main thread: when a chunk waits out its hold, asks the render thread to trim (at most twice a second).
void requestGpuPoolTrim();
// Extension uninitialize (main thread), after every player: the empty chunks go without waiting out their hold (#385).
void releaseGpuPools();

// The shared pools now (any thread): pools, chunks, allocated and used slots, their bytes (particles and custom data).
auto gpuPoolTotals() noexcept -> gpu_pool::Totals;

} // namespace liberafx::godot_adapter::gpu_runtime_detail
