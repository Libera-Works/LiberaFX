// #278 (docs/design/gpu-children.md §8): GPU particle pools. Every system whose program can run with others (Core
// batchFallback none) keeps its particles and custom data in a slot of one pool per program content: the same
// program in any effect or package, so one simulation dispatch per step covers them all (LiberaGpuBatchDispatch.cpp).
// Slot s holds particles [s × Capacity, (s + 1) × Capacity); every pass that reads them adds the ParticleBase constant.
// Render thread only, except where noted.
#pragma once
#include "CoreMinimal.h"
#include "RenderGraphResources.h"

class FRDGBuilder;
struct FLiberaGpuKernelPacket;

struct FLiberaGpuPool
{
    uint64 Key = 0;
    uint32 Capacity = 0;   // particles per slot
    uint32 CustomWords = 0; // custom-data words per slot (Capacity × custom stride, at least 1)
    // The programs' packet words: a key match shares the pool only when these are equal too (no silent collision).
    TArray<TArray<uint8>> Packets;
    TRefCountPtr<FRDGPooledBuffer> Particles, CustomData;
    TArray<bool> Used;
    int32 Live = 0;
    // Slots allocated (Used.Num()) and the highest used slot + 1.
    auto Slots() const -> uint32 { return uint32(Used.Num()); }
    auto End() const -> uint32;
    auto SlotBytes() const -> uint64 { return uint64(Capacity) * 80 + uint64(CustomWords) * 4; }
};

// A system's slot. Its release (on any thread) frees the slot on the render thread; the pool goes when its last slot
// does.
struct FLiberaGpuPoolSlot
{
    FLiberaGpuPoolSlot(TSharedPtr<FLiberaGpuPool, ESPMode::ThreadSafe> pool, uint32 slot) : Pool(MoveTemp(pool)), Slot(slot) {}
    ~FLiberaGpuPoolSlot();
    FLiberaGpuPoolSlot(const FLiberaGpuPoolSlot&) = delete;
    auto operator=(const FLiberaGpuPoolSlot&) -> FLiberaGpuPoolSlot& = delete;
    const TSharedPtr<FLiberaGpuPool, ESPMode::ThreadSafe> Pool;
    const uint32 Slot;
    auto ParticleBase() const -> uint32 { return Slot * Pool->Capacity; }
};

// A slot for a system of this program, its particles cleared (dead) and its custom data zero; the pool grows by
// doubling (one copy of the used slots) when it is full. Null when the pool would pass the per-pool byte bound.
auto LiberaGpuAllocatePoolSlot(FRDGBuilder& graph, uint64 key, uint32 capacity, uint32 customStride,
    const TArray<FLiberaGpuKernelPacket>& kernels) -> TSharedPtr<FLiberaGpuPoolSlot, ESPMode::ThreadSafe>;

// Clears one slot's particles (every one dead) and custom data, as a stopped system's buffer is cleared (#258).
void LiberaGpuClearPoolSlot(FRDGBuilder& graph, const FLiberaGpuPoolSlot& slot);

// A system's own particles as a buffer of their own (readbacks and copies, which take no source offset): the buffer
// itself at base 0, else a copy of [base, base + capacity) particles.
auto LiberaGpuOwnParticles(FRDGBuilder& graph, const TRefCountPtr<FRDGPooledBuffer>& buffer, uint32 base, uint32 capacity)
    -> FRDGBufferRef;

// Statistics (any thread): pools, allocated slots, used slots, and bytes of particles and custom data.
struct FLiberaGpuPoolTotals
{
    uint64 Pools = 0, Slots = 0, UsedSlots = 0, Bytes = 0, UsedBytes = 0;
};
auto LiberaGpuReadPoolTotals() -> FLiberaGpuPoolTotals;
