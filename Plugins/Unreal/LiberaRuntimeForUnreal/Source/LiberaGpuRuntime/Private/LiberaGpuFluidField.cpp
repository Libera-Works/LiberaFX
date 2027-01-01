// Fluid Field (docs/design/field-kinds.md §7.1).
#include "LiberaGpuFluidField.h"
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

TUniquePtr<FLiberaGpuFluidField> FLiberaGpuFluidField::Make(const std::shared_ptr<const liberafx::gpu_payload::FluidField>& desc)
{
    auto source = desc ? liberafx::gpu::GpuSource::fluidGrid(liberafx::gpu::loneReadbacks(), *desc) : nullptr;
    return source ? MakeUnique<FLiberaGpuFluidField>(MoveTemp(source), desc) : nullptr;
}

void FLiberaGpuFluidField::BeginGrid(FRDGBuilder& graph)
{
    const auto cells = Desc->gpuGrid.cellCount();
    LiberaFluidGridTable().beginStep(Source->gridId(), [&](const TRefCountPtr<FRDGPooledBuffer>& now, TRefCountPtr<FRDGPooledBuffer>& before)
    {
        const auto target = before ? graph.RegisterExternalBuffer(before)
            : graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), cells),
                TEXT("LiberaGpu.FluidGridBefore"));
        AddCopyBufferPass(graph, target, 0, graph.RegisterExternalBuffer(now), 0, uint64(cells) * 16);
        if (!before) before = graph.ConvertToExternalBuffer(target);
        return true;
    });
}

void FLiberaGpuFluidField::GridMade(FRDGBuilder& graph, FRDGBufferRef grid, const std::array<double, 16>& domainToEffect)
{
    LiberaFluidGridTable().made(Source->gridId(), graph.ConvertToExternalBuffer(grid), Desc->gpuGrid, domainToEffect, GFrameCounterRenderThread);
    ++GridsMade;
}

void FLiberaGpuFluidField::RemoveGrid()
{
    const auto id = Source->gridId();
    if (id == 0) return;
    if (IsInRenderingThread())
    {
        LiberaFluidGridTable().remove(id);
        return;
    }
    ENQUEUE_RENDER_COMMAND(LiberaGpuRemoveFluidGrid)([id](FRHICommandListImmediate&) { LiberaFluidGridTable().remove(id); });
}

FRDGBufferRef AddLiberaGpuWorldFieldWords(FRDGBuilder& graph, TConstArrayView<uint32> words, uint32 uploaded, bool bLate,
    const TCHAR* name, uint32& wordCount)
{
    static const uint32 noWorldFields = 0;
    const auto count = uint32(words.Num());
    wordCount = count;
    if (count == 0) return CreateStructuredBuffer(graph, name, 4, 1, &noWorldFields, 4);
    if (uploaded == 0) uploaded = count;
    if (liberafx::world_field_pack::fluidGridCount(words.GetData(), count) == 0)
        return CreateStructuredBuffer(graph, name, 4, count, words.GetData(), uint64(uploaded) * 4);
    struct FCopy
    {
        TRefCountPtr<FRDGPooledBuffer> Cells;
        uint32 Word, CellCount;
    };
    auto copies = TArray<FCopy>{};
    static auto placed = TArray<uint32>{}; // render thread; keeps its memory. The headers are written for this frame's grids
    placed = words;
    LiberaFluidGridTable().place(placed.GetData(), count, GFrameCounterRenderThread, bLate,
        [&](const TRefCountPtr<FRDGPooledBuffer>& cells, uint32 word, uint32 cellCount) { copies.Add({cells, word, cellCount}); });
    wordCount = uint32(liberafx::world_field_pack::blockWords(words.GetData(), count));
    const auto buffer = CreateStructuredBuffer(graph, name, 4, wordCount, placed.GetData(), uint64(uploaded) * 4);
    for (const auto& copy : copies)
        AddCopyBufferPass(graph, buffer, uint64(copy.Word) * 4, graph.RegisterExternalBuffer(copy.Cells), 0, uint64(copy.CellCount) * 16);
    return buffer;
}
