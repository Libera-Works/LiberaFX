// #278: GPU particle pools across effects (LiberaGpuPool.h).
#include "LiberaGpuPool.h"
#include "Gpu/LiberaGpuEffectAsset.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include <atomic>

namespace
{
// A pool's particles and custom data stay below this (the per-system bound of LiberaGpuState.cpp, for every slot).
constexpr uint64 kLbPoolMaximumBytes = 1024ull * 1024ull * 1024ull;

// Render thread. A key may hold several pools only on a hash collision (different packets).
TMap<uint64, TArray<TSharedPtr<FLiberaGpuPool, ESPMode::ThreadSafe>>> GLiberaGpuPools;
std::atomic<uint64> GPoolCount{0}, GPoolSlots{0}, GPoolUsed{0}, GPoolBytes{0}, GPoolUsedBytes{0};

void CountTotals()
{
    auto pools = uint64(0), slots = uint64(0), used = uint64(0), bytes = uint64(0), usedBytes = uint64(0);
    for (const auto& entry : GLiberaGpuPools)
        for (const auto& pool : entry.Value)
        {
            ++pools;
            slots += pool->Slots();
            used += uint64(pool->Live);
            bytes += pool->Slots() * pool->SlotBytes();
            usedBytes += uint64(pool->Live) * pool->SlotBytes();
        }
    GPoolCount = pools;
    GPoolSlots = slots;
    GPoolUsed = used;
    GPoolBytes = bytes;
    GPoolUsedBytes = usedBytes;
}

bool SamePackets(const FLiberaGpuPool& pool, const TArray<FLiberaGpuKernelPacket>& kernels)
{
    if (pool.Packets.Num() != kernels.Num()) return false;
    for (auto index = 0; index < kernels.Num(); ++index)
        if (pool.Packets[index] != kernels[index].Bytes) return false;
    return true;
}

// Clears particles [first, first + count) and their custom data: zero words are dead particles and zero custom data.
void ClearSlots(FRDGBuilder& graph, const FLiberaGpuPool& pool, FRDGBufferRef particles, FRDGBufferRef custom,
    uint32 first, uint32 count)
{
    auto zeros = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4,
        FMath::Max(count * pool.Capacity * 20, count * pool.CustomWords)), TEXT("LiberaGpu.PoolZeros"));
    AddClearUAVPass(graph, graph.CreateUAV(zeros), 0u);
    AddCopyBufferPass(graph, particles, uint64(first) * pool.Capacity * 80, zeros, 0, uint64(count) * pool.Capacity * 80);
    AddCopyBufferPass(graph, custom, uint64(first) * pool.CustomWords * 4, zeros, 0, uint64(count) * pool.CustomWords * 4);
}

void Free(const TSharedPtr<FLiberaGpuPool, ESPMode::ThreadSafe>& pool, uint32 slot)
{
    check(IsInRenderingThread());
    if (!pool->Used.IsValidIndex(int32(slot)) || !pool->Used[int32(slot)]) return;
    pool->Used[int32(slot)] = false;
    if (--pool->Live == 0)
        if (auto* list = GLiberaGpuPools.Find(pool->Key))
        {
            list->Remove(pool);
            if (list->IsEmpty()) GLiberaGpuPools.Remove(pool->Key);
        }
    CountTotals();
}
}

auto FLiberaGpuPool::End() const -> uint32
{
    for (auto slot = Used.Num(); slot > 0; --slot)
        if (Used[slot - 1]) return uint32(slot);
    return 0;
}

FLiberaGpuPoolSlot::~FLiberaGpuPoolSlot()
{
    if (IsInRenderingThread())
    {
        Free(Pool, Slot);
        return;
    }
    ENQUEUE_RENDER_COMMAND(LiberaGpuFreePoolSlot)([pool = Pool, slot = Slot](FRHICommandListImmediate&)
    {
        Free(pool, slot);
    });
}

auto LiberaGpuAllocatePoolSlot(FRDGBuilder& graph, uint64 key, uint32 capacity, uint32 customStride,
    const TArray<FLiberaGpuKernelPacket>& kernels) -> TSharedPtr<FLiberaGpuPoolSlot, ESPMode::ThreadSafe>
{
    check(IsInRenderingThread());
    const auto customWords = FMath::Max(1u, capacity * customStride);
    auto& list = GLiberaGpuPools.FindOrAdd(key);
    auto pool = TSharedPtr<FLiberaGpuPool, ESPMode::ThreadSafe>{};
    for (const auto& candidate : list)
        if (candidate->Capacity == capacity && candidate->CustomWords == customWords && SamePackets(*candidate, kernels))
            pool = candidate;
    if (!pool)
    {
        pool = MakeShared<FLiberaGpuPool, ESPMode::ThreadSafe>();
        pool->Key = key;
        pool->Capacity = capacity;
        pool->CustomWords = customWords;
        for (const auto& kernel : kernels) pool->Packets.Add(kernel.Bytes);
        list.Add(pool);
    }
    auto slot = pool->Used.Find(false);
    if (slot == INDEX_NONE)
    {
        // Full: double (one slot at first), copy the used slots, clear the new ones.
        const auto old = pool->Slots();
        const auto grown = FMath::Max(1u, old * 2);
        if (uint64(grown) * pool->SlotBytes() > kLbPoolMaximumBytes)
        {
            if (pool->Live == 0) list.Remove(pool);
            if (list.IsEmpty()) GLiberaGpuPools.Remove(key);
            return nullptr;
        }
        auto particles = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(80, grown * capacity), TEXT("LiberaGpu.PoolParticles"));
        auto custom = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, grown * customWords), TEXT("LiberaGpu.PoolCustom"));
        if (old > 0)
        {
            AddCopyBufferPass(graph, particles, 0, graph.RegisterExternalBuffer(pool->Particles), 0, uint64(old) * capacity * 80);
            AddCopyBufferPass(graph, custom, 0, graph.RegisterExternalBuffer(pool->CustomData), 0, uint64(old) * customWords * 4);
        }
        ClearSlots(graph, *pool, particles, custom, old, grown - old);
        pool->Particles = graph.ConvertToExternalBuffer(particles);
        pool->CustomData = graph.ConvertToExternalBuffer(custom);
        pool->Used.SetNumZeroed(int32(grown));
        slot = int32(old);
    }
    else
    {
        // A freed slot holds its last system's particles: clear it for the new one.
        ClearSlots(graph, *pool, graph.RegisterExternalBuffer(pool->Particles), graph.RegisterExternalBuffer(pool->CustomData),
            uint32(slot), 1);
    }
    pool->Used[slot] = true;
    ++pool->Live;
    CountTotals();
    return MakeShared<FLiberaGpuPoolSlot, ESPMode::ThreadSafe>(pool, uint32(slot));
}

void LiberaGpuClearPoolSlot(FRDGBuilder& graph, const FLiberaGpuPoolSlot& slot)
{
    const auto& pool = *slot.Pool;
    ClearSlots(graph, pool, graph.RegisterExternalBuffer(pool.Particles), graph.RegisterExternalBuffer(pool.CustomData), slot.Slot, 1);
}

auto LiberaGpuOwnParticles(FRDGBuilder& graph, const TRefCountPtr<FRDGPooledBuffer>& buffer, uint32 base, uint32 capacity)
    -> FRDGBufferRef
{
    auto source = graph.RegisterExternalBuffer(buffer);
    if (base == 0) return source;
    auto own = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(80, capacity), TEXT("LiberaGpu.SlotParticles"));
    AddCopyBufferPass(graph, own, 0, source, uint64(base) * 80, uint64(capacity) * 80);
    return own;
}

auto LiberaGpuReadPoolTotals() -> FLiberaGpuPoolTotals
{
    return {GPoolCount.load(), GPoolSlots.load(), GPoolUsed.load(), GPoolBytes.load(), GPoolUsedBytes.load()};
}
