// Fluid Field (docs/design/field-kinds.md §7.1).
#include "LiberaGpuFluidField.h"
#include "GlobalRenderResources.h"
#include "RenderGraphUtils.h"
#include "RenderResource.h"
#include "RenderingThread.h"

namespace
{
// Render thread only: the grids of every fluid that plays.
liberafx::gpu::FluidGridShare<TRefCountPtr<FRDGPooledBuffer>>& LiberaFluidGridTable()
{
    static liberafx::gpu::FluidGridShare<TRefCountPtr<FRDGPooledBuffer>> grids;
    return grids;
}

// Render thread only. The words that never change while an effect plays, the distances of an SDF Field (#513,
// world_field_pack::stillWords): they come from the CPU once, for every reader with the same content, and are copied into the words of
// each frame. One that nobody read for some seconds goes.
class FLiberaStillWords final : public FRenderResource
{
public:
    FRDGBufferRef Find(FRDGBuilder& graph, const uint32* words, const liberafx::world_field_pack::StillWords& still)
    {
        constexpr auto keptFrames = 600u;
        const auto now = GFrameCounterRenderThread;
        for (auto entry = Buffers.CreateIterator(); entry; ++entry)
            if (entry.Value().Frame + keptFrames < now) entry.RemoveCurrent();
        auto& found = Buffers.FindOrAdd(uint64(still.key) << 32 | still.count);
        found.Frame = now;
        if (found.Buffer) return graph.RegisterExternalBuffer(found.Buffer);
        const auto made = CreateStructuredBuffer(graph, TEXT("LiberaGpu.StillWords"), 4, still.count, words + still.at, uint64(still.count) * 4);
        found.Buffer = graph.ConvertToExternalBuffer(made);
        return made;
    }
    virtual void ReleaseRHI() override { Buffers.Empty(); }

private:
    struct FEntry
    {
        TRefCountPtr<FRDGPooledBuffer> Buffer;
        uint64 Frame = 0;
    };
    TMap<uint64, FEntry> Buffers;
};
TGlobalResource<FLiberaStillWords> GLiberaStillWords;

// A buffer of `total` words, of which the first `uploaded` come from `words`.
FRDGBufferRef WordsBuffer(FRDGBuilder& graph, const TCHAR* name, const uint32* words, uint32 count, uint32 uploaded, uint32 total)
{
    const auto still = liberafx::world_field_pack::stillWords(words, count);
    const auto end = still.at + still.count;
    if (still.count == 0 || end > uploaded) return CreateStructuredBuffer(graph, name, 4, total, words, uint64(uploaded) * 4);
    const auto kept = GLiberaStillWords.Find(graph, words, still);
    const auto rest = uploaded - end;
    static auto moving = TArray<uint32>{}; // keeps its memory; the graph takes a copy
    moving.Reset();
    moving.Append(words, still.at);
    moving.Append(words + end, rest);
    const auto source = CreateStructuredBuffer(graph, TEXT("LiberaGpu.MovingWords"), 4, moving.Num(), moving.GetData(), uint64(moving.Num()) * 4);
    const auto buffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, total), name);
    AddCopyBufferPass(graph, buffer, 0, source, 0, uint64(still.at) * 4);
    AddCopyBufferPass(graph, buffer, uint64(still.at) * 4, kept, 0, uint64(still.count) * 4);
    if (rest != 0) AddCopyBufferPass(graph, buffer, uint64(end) * 4, source, uint64(still.at) * 4, uint64(rest) * 4);
    return buffer;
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
        return WordsBuffer(graph, name, words.GetData(), count, uploaded, count);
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
    const auto buffer = WordsBuffer(graph, name, placed.GetData(), count, uploaded, wordCount);
    for (const auto& copy : copies)
        AddCopyBufferPass(graph, buffer, uint64(copy.Word) * 4, graph.RegisterExternalBuffer(copy.Cells), 0, uint64(copy.CellCount) * 16);
    return buffer;
}
