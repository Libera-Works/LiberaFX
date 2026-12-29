// #278: the buffers of the GPU particle pools across effects (LiberaGpuPool.h).
#include "LiberaGpuPool.h"
#include "Gpu/LiberaGpuEffectAsset.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "Containers/Ticker.h"
#include <atomic>

namespace gpu_pool = liberafx::gpu_pool;

namespace
{
// Render thread.
gpu_pool::ParticlePools GLiberaGpuPools;
TArray<TSharedPtr<FLiberaGpuPoolChunk, ESPMode::ThreadSafe>> GLiberaGpuPoolChunks; // by Place::chunk
std::atomic<bool> GPoolsWait{false}, GTrimTicker{false};
FCriticalSection GTotalsLock;
gpu_pool::Totals GTotals; // for any thread

// While an empty chunk waits out its hold, the core ticker (game thread) asks the render thread to trim twice a second,
// so it goes even when no effect plays any more.
void EnsureTrimTicker()
{
    if (GTrimTicker.exchange(true)) return;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
    {
        if (!GPoolsWait.load())
        {
            GTrimTicker = false;
            // One that emptied in between has seen a ticker that is gone now.
            if (!GPoolsWait.load() || GTrimTicker.exchange(true)) return false;
        }
        ENQUEUE_RENDER_COMMAND(LiberaGpuTrimPools)([](FRHICommandListImmediate&) { LiberaGpuTrimPools(); });
        return true;
    }), 0.5f);
}

void Changed()
{
    GPoolsWait = GLiberaGpuPools.waiting();
    FScopeLock lock(&GTotalsLock);
    GTotals = GLiberaGpuPools.totals();
}

// Zero words are dead particles and zero custom data.
void ClearSlot(FRDGBuilder& graph, const FLiberaGpuPoolChunk& chunk, uint32 slot)
{
    const auto particleBytes = uint64(chunk.Capacity) * liberafx::gpu::gpuParticleBytes(chunk.ParticleLayout), customBytes = uint64(chunk.CustomWords) * 4;
    auto zeros = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(FMath::Max(particleBytes, customBytes) / 4)), TEXT("LiberaGpu.PoolZeros"));
    AddClearUAVPass(graph, graph.CreateUAV(zeros), 0u);
    AddCopyBufferPass(graph, graph.RegisterExternalBuffer(chunk.Particles), slot * particleBytes, zeros, 0, particleBytes);
    if (customBytes != 0) AddCopyBufferPass(graph, graph.RegisterExternalBuffer(chunk.CustomData), slot * customBytes, zeros, 0, customBytes);
}

void Free(const gpu_pool::Place& place)
{
    check(IsInRenderingThread());
    GLiberaGpuPools.release(place, FPlatformTime::Seconds()); // an emptied chunk stays for the hold (LiberaGpuTrimPools)
    Changed();
    if (GLiberaGpuPools.waiting()) EnsureTrimTicker();
}
}

FLiberaGpuPoolSlot::~FLiberaGpuPoolSlot()
{
    if (IsInRenderingThread())
    {
        Free(Place);
        return;
    }
    ENQUEUE_RENDER_COMMAND(LiberaGpuFreePoolSlot)([place = Place](FRHICommandListImmediate&) { Free(place); });
}

auto LiberaGpuAllocatePoolSlot(FRDGBuilder& graph, uint32 capacity, uint32 particleLayout, uint32 customStride, uint32 registerWords,
    const TArray<FLiberaGpuKernelPacket>& kernels) -> TSharedPtr<FLiberaGpuPoolSlot, ESPMode::ThreadSafe>
{
    check(IsInRenderingThread());
    auto packets = TArray<gpu_pool::Packet, TInlineAllocator<2>>{};
    for (const auto& kernel : kernels) packets.Add({kernel.Bytes.GetData(), size_t(kernel.Bytes.Num())});
    const auto taken = GLiberaGpuPools.take({capacity, particleLayout, capacity * customStride, registerWords, packets.GetData(), uint32(packets.Num())});
    if (taken.place.chunk == gpu_pool::kLbNone) return nullptr;
    if (int32(taken.place.chunk) >= GLiberaGpuPoolChunks.Num()) GLiberaGpuPoolChunks.SetNum(int32(taken.place.chunk) + 1);
    auto& chunk = GLiberaGpuPoolChunks[int32(taken.place.chunk)];
    if (taken.newChunk)
    {
        chunk = MakeShared<FLiberaGpuPoolChunk, ESPMode::ThreadSafe>();
        chunk->Capacity = capacity;
        chunk->ParticleLayout = particleLayout;
        chunk->CustomWords = capacity * customStride;
        const auto make = [&graph](const FRDGBufferDesc& desc, const TCHAR* name)
        {
            const auto buffer = graph.CreateBuffer(desc, name);
            AddClearUAVPass(graph, graph.CreateUAV(buffer), 0u);
            return graph.ConvertToExternalBuffer(buffer);
        };
        chunk->Particles = make(LiberaGpuParticlesDesc(taken.slots * capacity, particleLayout), TEXT("LiberaGpu.PoolParticles"));
        chunk->CustomData = make(FRDGBufferDesc::CreateStructuredDesc(4, FMath::Max(1u, taken.slots * chunk->CustomWords)), TEXT("LiberaGpu.PoolCustom"));
    }
    else ClearSlot(graph, *chunk, taken.place.slot);
    Changed();
    return MakeShared<FLiberaGpuPoolSlot, ESPMode::ThreadSafe>(chunk, taken.place);
}

void LiberaGpuClearPoolSlot(FRDGBuilder& graph, const FLiberaGpuPoolSlot& slot)
{
    ClearSlot(graph, *slot.Chunk, slot.Place.slot);
}

void LiberaGpuTrimPools()
{
    check(IsInRenderingThread());
    for (const auto chunk : GLiberaGpuPools.trim(FPlatformTime::Seconds())) GLiberaGpuPoolChunks[int32(chunk)] = nullptr;
    Changed();
}

auto LiberaGpuOwnParticles(FRDGBuilder& graph, const TRefCountPtr<FRDGPooledBuffer>& buffer, uint32 base, uint32 capacity, uint32 layout)
    -> FRDGBufferRef
{
    auto source = graph.RegisterExternalBuffer(buffer);
    if (base == 0) return source;
    auto own = graph.CreateBuffer(LiberaGpuParticlesDesc(capacity, layout), TEXT("LiberaGpu.SlotParticles"));
    const auto bytes = uint64(liberafx::gpu::gpuParticleBytes(layout));
    AddCopyBufferPass(graph, own, 0, source, base * bytes, capacity * bytes);
    return own;
}

auto LiberaGpuReadPoolTotals() -> gpu_pool::Totals
{
    FScopeLock lock(&GTotalsLock);
    return GTotals;
}
