// #278 (docs/design/gpu-children.md §8): the shared GPU particle pools. Every batchable GPU system (gpu_batch::Fallback
// None) keeps its particles and custom data in a slot of the pool of its program content, across players and packages:
// the key is a hash of the kernel packets, capacity and custom stride, and a key match also compares the packet bytes
// (no silent sharing on a collision). Its kernels and draws read the slot at ParticleBase = slot x capacity.
// A pool is a list of chunks. A chunk is one particle buffer and one custom-data buffer that never move or grow, so the
// uniform sets bound to them stay valid; a full pool adds a chunk as large as all the ones before it (doubling). One
// free list: the lowest free slot of the first chunk that has one. A chunk whose last slot goes stays for
// kLbGpuPoolHoldSeconds (a game that spawns and destroys the same effect every few frames keeps it), then
// trimGpuPools frees it, and a pool with its last chunk: the pool shrinks by its emptied chunks. Render thread only.
#pragma once
#include "LiberaFxGodotGpuBatch.h"

#include <memory>

namespace liberafx::godot_adapter::gpu_detail {

struct GpuPool;

struct GpuPoolChunk
{
    GpuPool* pool = nullptr;
    godot::RID particles, custom;
    std::uint32_t slots = 0, live = 0;
    std::vector<bool> used;
    double emptySince = -1; // steady-clock seconds since the chunk emptied (< 0: in use); freed after the hold
    // The batch passes' bindings, registers and rows over this chunk (LiberaFxGodotGpuBatch.cpp); one per flow-map
    // set stepped in one frame.
    std::deque<gpu_runtime_detail::GpuBatchPool> scratch;
};

struct GpuPool
{
    std::uint64_t key = 0;
    std::uint32_t capacity = 0, customStride = 0, registerCount = 0;
    std::array<godot::PackedByteArray, 2> packets;
    std::vector<std::unique_ptr<GpuPoolChunk>> chunks;
};

} // namespace liberafx::godot_adapter::gpu_detail

namespace liberafx::godot_adapter::gpu_runtime_detail {

// Can this system live in a pool: batching on (setGpuBatching: systems set up while it is off keep buffers of their own),
// batchable, no verification capture, its packets still at hand (setupEmitter, before they are uploaded and cleared).
auto canPoolEmitter(const Emitter& emitter, bool captureExecution, bool copySource) noexcept -> bool;
// A cleared slot for the emitter (its packets compared on a key match): sets particles, customStorage, poolPlace and
// particleBase. False when the device cannot allocate a chunk.
auto allocateGpuPoolSlot(godot::RenderingDevice& device, const Emitter& emitter, std::uint32_t registerCount,
    EmitterResources& resources) -> bool;
// Gives the slot back: particles and customStorage are forgotten, not freed; an emptied chunk waits out the hold.
void releaseGpuPoolSlot(godot::RenderingDevice& device, EmitterResources& resources);
// Zeroes the slot's particles (a quality-stopped system).
auto clearGpuPoolSlot(godot::RenderingDevice& device, const Emitter& emitter) -> bool;

// A system's own particles / custom data (readbacks of the test hooks): its slot when pooled, else its whole buffer. Render thread.
auto readOwnParticles(godot::RenderingDevice& device, const EmitterResources& resources) -> godot::PackedByteArray;
auto readOwnCustom(godot::RenderingDevice& device, const EmitterResources& resources) -> godot::PackedByteArray;

inline constexpr double kLbGpuPoolHoldSeconds = 2.0;
// Render thread: frees the chunks empty for the hold (and pools left without one).
void trimGpuPools(godot::RenderingDevice& device);
// Main thread: when a chunk waits out its hold, asks the render thread to trim (at most twice a second).
void requestGpuPoolTrim();
// Extension uninitialize (main thread), after every player: the empty chunks go without waiting out their hold (#385).
void releaseGpuPools();

// The shared pools now (any thread): pools, chunks, allocated and used slots, their bytes (particles and custom data).
struct GpuPoolTotals
{
    std::uint64_t pools = 0, chunks = 0, slots = 0, usedSlots = 0, bytes = 0, usedBytes = 0;
    std::uint64_t allocations = 0; // chunks created so far, a running count
};
auto gpuPoolTotals() noexcept -> GpuPoolTotals;

} // namespace liberafx::godot_adapter::gpu_runtime_detail
