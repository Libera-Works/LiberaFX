// #278 (docs/design/gpu-children.md §8): GPU particle pools. Every system whose program can run with others (Core
// batchFallback none) keeps its particles and custom data in a slot of a chunk of the pool of its program: the same
// program in any effect or package, so one simulation dispatch per step covers a chunk (LiberaGpuBatchDispatch.cpp).
// Core decides chunk, slot, growth and release (LbGpuPool.h); here are the buffers. Slot s holds particles
// [s × Capacity, (s + 1) × Capacity); every pass that reads them adds the ParticleBase constant.
// Render thread only, except where noted.
#pragma once
#include "CoreMinimal.h"
#include "RenderGraphResources.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuPool.h"

class FRDGBuilder;
struct FLiberaGpuKernelPacket;

// A buffer of whole particles. Its elements are the record's rows of 16 bytes, so every record size has the same kind of buffer.
// layout: which rows a particle has (LbGpuLayout.generated.h).
inline auto LiberaGpuParticlesDesc(uint32 count, uint32 layout) -> FRDGBufferDesc
{
    return FRDGBufferDesc::CreateStructuredDesc(liberafx::gpu::kLbGpuParticleRowBytes, count * liberafx::gpu::gpuParticleRows(layout));
}

// The buffers of one chunk. They never move and never grow.
struct FLiberaGpuPoolChunk
{
    uint32 Capacity = 0;    // particles per slot
    uint32 ParticleLayout = 0; // which rows a particle has (LbGpuLayout.generated.h)
    uint32 CustomWords = 0; // custom-data words per slot (Capacity × custom stride)
    TRefCountPtr<FRDGPooledBuffer> Particles, CustomData;
};

// A system's slot. Its release (on any thread) frees the slot on the render thread; an emptied chunk stays for
// liberafx::gpu_pool::kLbHoldSeconds (LiberaGpuTrimPools).
struct FLiberaGpuPoolSlot
{
    FLiberaGpuPoolSlot(TSharedPtr<FLiberaGpuPoolChunk, ESPMode::ThreadSafe> chunk, const liberafx::gpu_pool::Place& place) : Chunk(MoveTemp(chunk)), Place(place) {}
    ~FLiberaGpuPoolSlot();
    FLiberaGpuPoolSlot(const FLiberaGpuPoolSlot&) = delete;
    auto operator=(const FLiberaGpuPoolSlot&) -> FLiberaGpuPoolSlot& = delete;
    const TSharedPtr<FLiberaGpuPoolChunk, ESPMode::ThreadSafe> Chunk;
    const liberafx::gpu_pool::Place Place;
    auto ParticleBase() const -> uint32 { return Place.slot * Chunk->Capacity; }
};

// A slot for a system of this program, its particles cleared (dead) and its custom data zero. Null when no pool takes
// it: the system has buffers of its own then. registerWords: of one particle.
auto LiberaGpuAllocatePoolSlot(FRDGBuilder& graph, uint32 capacity, uint32 particleLayout, uint32 customStride, uint32 registerWords,
    const TArray<FLiberaGpuKernelPacket>& kernels) -> TSharedPtr<FLiberaGpuPoolSlot, ESPMode::ThreadSafe>;

// Render thread: frees the chunks that have been empty for the hold.
void LiberaGpuTrimPools();

// Clears one slot's particles (every one dead) and custom data, as a stopped system's buffer is cleared (#258).
void LiberaGpuClearPoolSlot(FRDGBuilder& graph, const FLiberaGpuPoolSlot& slot);

// A system's own particles as a buffer of their own (readbacks and copies, which take no source offset): the buffer
// itself at base 0, else a copy of [base, base + capacity) particles.
auto LiberaGpuOwnParticles(FRDGBuilder& graph, const TRefCountPtr<FRDGPooledBuffer>& buffer, uint32 base, uint32 capacity, uint32 layout)
    -> FRDGBufferRef;

// Statistics (any thread).
auto LiberaGpuReadPoolTotals() -> liberafx::gpu_pool::Totals;
