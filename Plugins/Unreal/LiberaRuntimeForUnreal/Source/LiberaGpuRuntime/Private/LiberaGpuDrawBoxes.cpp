#include "Gpu/LiberaGpuDrawBoxes.h"
#include "LiberaGpuDrawBoxPass.h"
#include "LiberaGpuAsyncReadback.h"
#include "LiberaGpuTopology.h"
#include "GlobalShader.h"
#include "Misc/ScopeLock.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "ShaderParameterStruct.h"

static constexpr uint32 kLbDrawBoxBytes = liberafx::host::kLbDrawnBoxWords * sizeof(uint32);

class FLiberaGpuDrawBoxCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuDrawBoxCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuDrawBoxCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Core/Shared/Shaders/GpuDrawBox (gpu-draw-box).
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuDrawBoxInstances)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuDrawBoxBox)
        SHADER_PARAMETER(uint32, LiberaGpuDrawBoxInstanceCount)
        SHADER_PARAMETER(FVector4f, LiberaGpuDrawBoxMeshCentre)
        SHADER_PARAMETER(FVector4f, LiberaGpuDrawBoxMeshExtent)
        SHADER_PARAMETER_ARRAY(FVector4f, LiberaGpuDrawBoxToBox, [3])
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuDrawBoxCS, "/LiberaGpu/Private/LiberaGpuDrawBox.usf", "Measure", SF_Compute);

class FLiberaGpuStripBoxCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuStripBoxCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuStripBoxCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Core/Shared/Shaders/GpuStripBox (gpu-strip-box).
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaGpuStripBoxPoints)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaGpuStripBoxSegments)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaGpuStripBoxCounters)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuStripBoxBox)
        SHADER_PARAMETER(uint32, LiberaGpuStripBoxSegmentCapacity)
        SHADER_PARAMETER(float, LiberaGpuStripBoxHalfWidth)
        SHADER_PARAMETER_ARRAY(FVector4f, LiberaGpuStripBoxToBox, [3])
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuStripBoxCS, "/LiberaGpu/Private/LiberaGpuStripBox.usf", "Measure", SF_Compute);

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
static void PutRows(const FMatrix& matrix, TStaticArray<FVector4f, 3>& rows)
{
    for (auto row = 0; row < 3; ++row)
        rows[row] = FVector4f(FVector4(matrix.M[0][row], matrix.M[1][row], matrix.M[2][row], matrix.M[3][row]));
}

// The box's words, all 0; null when a download of this draw is on its way.
static FRDGBufferRef Begin(FRDGBuilder& graph, const FLiberaGpuDrawBoxPlace& place, const void* draw)
{
    if (!place.Log) return nullptr;
    place.Log->Poll();
    if (place.Log->IsPending(draw, place.Key.Renderer)) return nullptr;
    const auto words = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), liberafx::host::kLbDrawnBoxWords),
        TEXT("LiberaGpu.DrawBox"));
    AddClearUAVPass(graph, graph.CreateUAV(words), 0u);
    return words;
}

void AddLiberaGpuDrawBoxPass(FRDGBuilder& graph, const FLiberaGpuDrawBoxPlace& place, const void* draw, FRDGBufferRef instances,
    int32 count, const FVector& hostOrigin)
{
    if (!instances || count <= 0) return;
    const auto words = Begin(graph, place, draw);
    if (!words) return;
    auto rows = TStaticArray<FVector4f, 3>{};
    PutRows(FTranslationMatrix(hostOrigin) * place.WorldToBox, rows);
    auto* pass = graph.AllocParameters<FLiberaGpuDrawBoxCS::FParameters>();
    pass->LiberaGpuDrawBoxInstances = graph.CreateUAV(instances);
    pass->LiberaGpuDrawBoxBox = graph.CreateUAV(words);
    pass->LiberaGpuDrawBoxInstanceCount = uint32(count);
    pass->LiberaGpuDrawBoxMeshCentre = FVector4f(FVector3f(place.MeshCentre), 0);
    pass->LiberaGpuDrawBoxMeshExtent = FVector4f(FVector3f(place.MeshExtent), 0);
    for (auto row = 0; row < 3; ++row) pass->LiberaGpuDrawBoxToBox[row] = rows[row];
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.DrawBox"),
        TShaderMapRef<FLiberaGpuDrawBoxCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), pass,
        FComputeShaderUtils::GetGroupCount(count, 64));
    place.Log->Download(graph, words, draw, place.Key, place.Eye);
}

void AddLiberaGpuStripBoxPass(FRDGBuilder& graph, const FLiberaGpuTopology& topology, FRDGBufferRef points,
    const FLiberaGpuRenderView& render)
{
    if (!topology.Box || !points) return;
    const auto& place = *topology.Box;
    const auto words = Begin(graph, place, &topology);
    if (!words) return;
    const auto world = FTranslationMatrix(render.HostOrigin) * place.WorldToBox;
    auto rows = TStaticArray<FVector4f, 3>{};
    PutRows(FMatrix(LiberaGpuTopologySimToHost(render).GetTransposed()) * world, rows);
    // As wide as the draw makes it (LiberaGpuTopologyDrawWidthToHost).
    const auto size = FVector(world.M[0][0], world.M[0][1], world.M[0][2]).Size();
    const auto segments = topology.PointCapacity();
    auto* pass = graph.AllocParameters<FLiberaGpuStripBoxCS::FParameters>();
    pass->LiberaGpuStripBoxPoints = graph.CreateSRV(points);
    pass->LiberaGpuStripBoxSegments = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Segments));
    pass->LiberaGpuStripBoxCounters = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Counters));
    pass->LiberaGpuStripBoxBox = graph.CreateUAV(words);
    pass->LiberaGpuStripBoxSegmentCapacity = segments;
    pass->LiberaGpuStripBoxHalfWidth = float(0.5 * FMath::Abs(topology.Draw.SizeScale * render.UnitsPerMetre) * size);
    for (auto row = 0; row < 3; ++row) pass->LiberaGpuStripBoxToBox[row] = rows[row];
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.StripBox"),
        TShaderMapRef<FLiberaGpuStripBoxCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), pass,
        FComputeShaderUtils::GetGroupCount(int32(segments), 64));
    place.Log->Download(graph, words, &topology, place.Key, place.Eye);
}
