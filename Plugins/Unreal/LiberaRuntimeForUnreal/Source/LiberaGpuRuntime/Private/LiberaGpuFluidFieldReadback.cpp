// Fluid Field readback (docs/design/field-kinds.md §7.1).
#include "LiberaGpuFluidFieldReadback.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

namespace
{
// Render thread only: the grids of every fluid that plays.
liberafx::gpu::FluidGridShare<TRefCountPtr<FRDGPooledBuffer>>& LiberaFluidGridTable()
{
    static liberafx::gpu::FluidGridShare<TRefCountPtr<FRDGPooledBuffer>> grids;
    return grids;
}
}

void FLiberaGpuFluidFieldReadback::BeginGrid(FRDGBuilder& graph)
{
    const auto cells = Source.GpuDims[0] * Source.GpuDims[1] * Source.GpuDims[2];
    LiberaFluidGridTable().beginStep(GridId.load(), [&](const TRefCountPtr<FRDGPooledBuffer>& now, TRefCountPtr<FRDGPooledBuffer>& before)
    {
        const auto target = before ? graph.RegisterExternalBuffer(before)
            : graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), cells),
                TEXT("LiberaGpu.FluidGridBefore"));
        AddCopyBufferPass(graph, target, 0, graph.RegisterExternalBuffer(now), 0, uint64(cells) * 16);
        if (!before) before = graph.ConvertToExternalBuffer(target);
        return true;
    });
}

void FLiberaGpuFluidFieldReadback::GridMade(FRDGBuilder& graph, FRDGBufferRef grid, const std::array<double, 16>& domainToEffect)
{
    auto box = liberafx::gpu::FluidFieldGrid{};
    for (auto axis = 0; axis < 3; ++axis)
    {
        box.dims[axis] = Source.GpuDims[axis];
        box.boxMin[axis] = Source.GpuBoxMin[axis];
        box.boxSize[axis] = Source.GpuBoxSize[axis];
    }
    LiberaFluidGridTable().made(GridId.load(), graph.ConvertToExternalBuffer(grid), box, domainToEffect, GFrameCounterRenderThread);
    ++GridsMade;
}

void FLiberaGpuFluidFieldReadback::RemoveGrid()
{
    const auto id = GridId.exchange(0);
    if (id == 0) return;
    if (IsInRenderingThread())
    {
        LiberaFluidGridTable().remove(id);
        return;
    }
    ENQUEUE_RENDER_COMMAND(LiberaGpuRemoveFluidGrid)([id](FRHICommandListImmediate&) { LiberaFluidGridTable().remove(id); });
}

void FLiberaGpuFluidFieldReadback::ForgetGrid()
{
    LiberaFluidGridTable().remove(GridId.load());
    for (int32 index = 0; index < Ring; ++index) bForgotten[index] = bPending[index];
    FScopeLock scope(&Lock);
    bFresh = false;
}

FRDGBufferRef AddLiberaGpuWorldFieldWords(FRDGBuilder& graph, const TArray<uint32>* words, uint32 uploaded, bool bLate,
    const TCHAR* name, uint32& wordCount)
{
    static const uint32 noWorldFields = 0;
    const auto count = words ? uint32(words->Num()) : 0u;
    wordCount = count;
    if (count == 0) return CreateStructuredBuffer(graph, name, 4, 1, &noWorldFields, 4);
    if (uploaded == 0) uploaded = count;
    if (liberafx::world_field_pack::fluidGridCount(words->GetData(), count) == 0)
        return CreateStructuredBuffer(graph, name, 4, count, words->GetData(), uint64(uploaded) * 4);
    struct FCopy
    {
        TRefCountPtr<FRDGPooledBuffer> Cells;
        uint32 Word, CellCount;
    };
    auto copies = TArray<FCopy>{};
    auto placed = *words; // the headers are written for this frame's grids
    LiberaFluidGridTable().place(placed.GetData(), count, GFrameCounterRenderThread, bLate,
        [&](const TRefCountPtr<FRDGPooledBuffer>& cells, uint32 word, uint32 cellCount) { copies.Add({cells, word, cellCount}); });
    wordCount = uint32(liberafx::world_field_pack::blockWords(words->GetData(), count));
    const auto buffer = CreateStructuredBuffer(graph, name, 4, wordCount, placed.GetData(), uint64(uploaded) * 4);
    for (const auto& copy : copies)
        AddCopyBufferPass(graph, buffer, uint64(copy.Word) * 4, graph.RegisterExternalBuffer(copy.Cells), 0, uint64(copy.CellCount) * 16);
    return buffer;
}

int32 FLiberaGpuFluidFieldReadback::BeginStep()
{
    ++Step;
    for (int32 index = 0; index < Ring; ++index)
    {
        if (!bPending[index] || !Readbacks[index]->IsReady()) continue;
        if (bForgotten[index])
        {
            bPending[index] = bForgotten[index] = false;
            continue;
        }
        const auto* data = static_cast<const float*>(Readbacks[index]->Lock(Bytes()));
        if (LoseNext.load() > 0)
        {
            --LoseNext;
            data = nullptr;
        }
        if (data)
        {
            FScopeLock scope(&Lock);
            Cells.SetNumUninitialized(Source.CellCount() * 4);
            FMemory::Memcpy(Cells.GetData(), data, Bytes());
            DomainToEffect = Matrices[index];
            LatencySteps = int32(Step - Enqueued[index]);
            bFresh = true;
        }
        else bLost = true;
        Readbacks[index]->Unlock();
        bPending[index] = false;
    }
    if ((Readers.load() & liberafx::gpu::kLbFluidReadByCpu) == 0 || !Source.IsSource()) return -1;
    auto free = -1;
    for (int32 index = 0; index < Ring && free < 0; ++index)
        if (!bPending[index]) free = index;
    if (free < 0) return -1; // never wait
    if (!Readbacks[free]) Readbacks[free] = MakeUnique<FRHIGPUBufferReadback>(TEXT("LiberaGpu.FluidFieldReadback"));
    return free;
}

void FLiberaGpuFluidFieldReadback::Enqueue(FRDGBuilder& graph, int32 free, FRDGBufferRef grid, const std::array<double, 16>& domainToEffect)
{
    AddEnqueueCopyPass(graph, Readbacks[free].Get(), grid, Bytes());
    Matrices[free] = domainToEffect;
    Enqueued[free] = Step;
    bPending[free] = true;
}

bool FLiberaGpuFluidFieldReadback::Consume(TArray<float>& cells, std::array<double, 16>& domainToEffect, int32& latency)
{
    FScopeLock scope(&Lock);
    if (!bFresh) return false;
    cells = Cells;
    domainToEffect = DomainToEffect;
    latency = LatencySteps;
    bFresh = false;
    return true;
}
