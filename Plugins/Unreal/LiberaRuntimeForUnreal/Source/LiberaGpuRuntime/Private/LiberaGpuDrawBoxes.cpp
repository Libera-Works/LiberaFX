#include "Gpu/LiberaGpuDrawBoxes.h"
#include "LiberaGpuDrawBoxPass.h"
#include "LiberaGpuAsyncReadback.h"
#include "LiberaGpuTopology.h"
#include "LiberaGpuWork.h"
#include "Misc/ScopeLock.h"
#include "RenderingThread.h"

static constexpr uint32 kLbDrawBoxBytes = liberafx::host::kLbDrawnBoxWords * sizeof(uint32);

struct FLiberaGpuDrawBoxLog::FDownload
{
    FLiberaGpuAsyncBufferReadback Readback;
    const void* Draw = nullptr;
    FLiberaGpuDrawBoxKey Key;
    FVector Eye = FVector::ZeroVector;
};

FLiberaGpuDrawBoxLog::FLiberaGpuDrawBoxLog() = default;

FLiberaGpuDrawBoxLog::~FLiberaGpuDrawBoxLog()
{
    // The downloads belong to the render thread; the last owner may be the preview.
    if (Downloads.IsEmpty() || IsInRenderingThread()) return;
    ENQUEUE_RENDER_COMMAND(LiberaGpuDrawBoxRelease)([downloads = MoveTemp(Downloads)](FRHICommandListImmediate&) {});
}

TArray<FLiberaGpuDrawBoxLog::FBox> FLiberaGpuDrawBoxLog::Read()
{
    ENQUEUE_RENDER_COMMAND(LiberaGpuDrawBoxPoll)([log = AsShared()](FRHICommandListImmediate&) { log->Poll(); });
    auto boxes = TArray<FBox>{};
    {
        FScopeLock guard(&Lock);
        for (const auto& item : Seen) boxes.Add({item.Key, item.Value});
    }
    boxes.Sort([](const FBox& a, const FBox& b)
    {
        if (const auto order = a.Key.Node.Compare(b.Key.Node); order != 0) return order < 0;
        if (const auto order = a.Key.Renderer.Compare(b.Key.Renderer); order != 0) return order < 0;
        return a.Key.bCamera < b.Key.bCamera;
    });
    return boxes;
}

void FLiberaGpuDrawBoxLog::Poll()
{
    for (auto index = Downloads.Num() - 1; index >= 0; --index)
    {
        auto& download = *Downloads[index];
        if (!download.Readback.IsReady()) continue;
        auto box = liberafx::host::Box{};
        auto drawn = false;
        if (const auto* words = static_cast<const uint32*>(download.Readback.Get().Lock(kLbDrawBoxBytes)))
        {
            drawn = liberafx::host::decodeDrawnBox(words, box);
            download.Readback.Get().Unlock();
        }
        if (drawn)
        {
            FScopeLock guard(&Lock);
            Seen.FindOrAdd(download.Key).add(box, {download.Eye.X, download.Eye.Y, download.Eye.Z});
        }
        Downloads.RemoveAtSwap(index);
    }
}

bool FLiberaGpuDrawBoxLog::IsPending(const void* draw, const FString& renderer) const
{
    return Downloads.ContainsByPredicate([&](const auto& item) { return item->Draw == draw && item->Key.Renderer == renderer; });
}

void FLiberaGpuDrawBoxLog::Download(FRDGBuilder& graph, FRDGBufferRef words, const void* draw, const FLiberaGpuDrawBoxKey& key,
    const FVector& eye)
{
    auto& download = *Downloads.Add_GetRef(MakeUnique<FDownload>());
    download.Draw = draw;
    download.Key = key;
    download.Eye = eye;
    download.Readback.Enqueue(graph, words, kLbDrawBoxBytes, TEXT("LiberaGpu.DrawBoxReadback"));
}

// The kernels' rows (column vectors) of a row-vector matrix.
static void PutRows(const FMatrix& matrix, float (&rows)[3][4])
{
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 4; ++column) rows[row][column] = float(matrix.M[column][row]);
}

// Whether to measure: not while a download of this draw is on its way.
static bool Wanted(const FLiberaGpuDrawBoxPlace& place, const void* draw)
{
    if (!place.Log) return false;
    place.Log->Poll();
    return !place.Log->IsPending(draw, place.Key.Renderer);
}

void AddLiberaGpuDrawBoxPass(FRDGBuilder& graph, const FLiberaGpuDrawBoxPlace& place, const void* draw, FRDGBufferRef instances,
    int32 count, const FVector& hostOrigin)
{
    if (!instances || count <= 0 || !Wanted(place, draw)) return;
    auto input = liberafx::gpu_work::DrawBoxInput{};
    input.instances = uint32(count);
    for (auto axis = 0; axis < 3; ++axis)
    {
        input.meshCentre[axis] = float(place.MeshCentre[axis]);
        input.meshExtent[axis] = float(place.MeshExtent[axis]);
    }
    PutRows(FTranslationMatrix(hostOrigin) * place.WorldToBox, input.toBox);
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    const auto box = liberafx::gpu_work::addDrawBox(builder, input, 0);
    const FLiberaGpuWorkInput given[]{{instances, nullptr}};
    place.Log->Download(graph, AddLiberaGpuWork(graph, builder.view(), given, nullptr)[int32(box)], draw, place.Key, place.Eye);
}

void AddLiberaGpuStripBoxPass(FRDGBuilder& graph, const FLiberaGpuTopology& topology, FRDGBufferRef points,
    const FLiberaGpuRenderView& render)
{
    if (!topology.Box || !points || !Wanted(*topology.Box, &topology)) return;
    const auto& place = *topology.Box;
    const auto world = FTranslationMatrix(render.HostOrigin) * place.WorldToBox;
    // As wide as the draw makes it (LiberaGpuTopologyDrawWidthToHost).
    const auto size = FVector(world.M[0][0], world.M[0][1], world.M[0][2]).Size();
    auto input = liberafx::gpu_work::StripBoxInput{};
    input.segments = topology.PointCapacity();
    input.halfWidth = float(0.5 * FMath::Abs(topology.Draw->sizeScale * render.UnitsPerMetre) * size);
    PutRows(FMatrix(LiberaGpuTopologySimToHost(render).GetTransposed()) * world, input.toBox);
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    const auto box = liberafx::gpu_work::addStripBox(builder, input, {0, 1, 2});
    if (box == liberafx::gpu_work::kLbUnbound) return;
    const FLiberaGpuWorkInput given[]{{points, nullptr}, {graph.RegisterExternalBuffer(topology.Segments), nullptr},
        {graph.RegisterExternalBuffer(topology.Counters), nullptr}};
    place.Log->Download(graph, AddLiberaGpuWork(graph, builder.view(), given, nullptr)[int32(box)], &topology, place.Key, place.Eye);
}
