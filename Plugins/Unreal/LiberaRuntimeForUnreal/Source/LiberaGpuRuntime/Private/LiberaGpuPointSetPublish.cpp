// GPU Point Set sources (#140, docs/design/gpu-point-set-sources.md): snapshot, install and readback of a published set.
#include "LiberaGpuPointSetPublish.h"
#include "LiberaGpuFluidFieldReadback.h"
#include "LiberaGpuTopology.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "RenderGraphUtils.h"

FRDGBufferRef FLiberaGpuPointSetPublish::Snapshot(FRDGBuilder& graph, TRefCountPtr<FRDGPooledBuffer>& stored, uint32 words,
    const TCHAR* name)
{
    const auto count = FMath::Max(words, 1u);
    if (stored && stored->Desc.NumElements == count && stored->Desc.BytesPerElement == 4)
        return graph.RegisterExternalBuffer(stored);
    // Zeroed once: an empty set until the first Write, and the columns past the written points stay 0.
    auto buffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, count), name);
    AddClearUAVPass(graph, graph.CreateUAV(buffer), 0u);
    stored = graph.ConvertToExternalBuffer(buffer);
    return buffer;
}

void FLiberaGpuPointSetPublish::TakeReadbacks()
{
    // The newest finished copy is handed over; older finished ones are dropped.
    auto newest = -1;
    for (int32 index = 0; index < Ring; ++index)
        if (bPending[index] && Readbacks[index]->IsReady() && (newest < 0 || Enqueued[index] > Enqueued[newest])) newest = index;
    if (newest < 0) return;
    const auto bytes = Desc.RegionWords * 4u;
    if (!bForgotten[newest])
    {
        if (const auto* data = static_cast<const uint32*>(Readbacks[newest]->Lock(bytes)))
        {
            FScopeLock scope(&Lock);
            Words = TArray<uint32>(data, int32(Desc.RegionWords));
            bFresh = true;
        }
        Readbacks[newest]->Unlock();
    }
    for (int32 index = 0; index < Ring; ++index)
        if (bPending[index] && Enqueued[index] <= Enqueued[newest]) bPending[index] = bForgotten[index] = false;
}

void FLiberaGpuPointSetPublish::AddSnapshotPasses(FRDGBuilder& graph, FRDGBufferRef particles, const FLiberaGpuTopology* topology,
    const TCHAR* profileName, bool readBack)
{
    if (readBack) TakeReadbacks();
    const auto fromTopology = Desc.Topology >= 0;
    if (fromTopology ? !topology || !topology->bBuilt || !topology->Points || !topology->Segments || !topology->Counters : !particles)
        return;
    ++Snapshots; // #212
    RDG_EVENT_SCOPE(graph, "LiberaGpu.PointSetSnapshot");
    auto region = Snapshot(graph, Region, Desc.RegionWords, TEXT("LiberaGpu.PointSetRegion"));
    auto scratch = Snapshot(graph, Scratch, Desc.ScratchWords, TEXT("LiberaGpu.PointSetScratch"));
    const auto shaders = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    const auto chunks = liberafx::gpu_point_set::chunks(Desc.Slots);
    const auto groups = FIntVector(FMath::DivideAndRoundUp(chunks, 64u), 1, 1);
    // Count (a chunk of 64 elements a thread), Scan (one thread over the chunks), Write: RDG puts the UAV barriers between.
    if (!fromTopology)
    {
        const auto source = FUintVector4(Desc.Slots, Desc.Points, chunks, Desc.Events);
        const auto pass = [&](auto shader, const TCHAR* name, FIntVector count)
        {
            auto parameters = graph.AllocParameters<FLiberaGpuPointSetParticlesParameters>();
            parameters->LiberaGpuPointSetParticlesParticles = graph.CreateSRV(particles);
            parameters->LiberaGpuPointSetParticlesRegion = graph.CreateUAV(region);
            parameters->LiberaGpuPointSetParticlesScratch = graph.CreateUAV(scratch);
            parameters->LiberaGpuPointSetParticlesSource = source;
            FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.PointSetParticles%s", profileName, name), shader, parameters, count);
        };
        pass(TShaderMapRef<FLiberaGpuPointSetParticlesCountCS>(shaders), TEXT("Count"), groups);
        pass(TShaderMapRef<FLiberaGpuPointSetParticlesScanCS>(shaders), TEXT("Scan"), FIntVector(1, 1, 1));
        pass(TShaderMapRef<FLiberaGpuPointSetParticlesWriteCS>(shaders), TEXT("Write"), groups);
    }
    else
    {
        auto points = graph.RegisterExternalBuffer(topology->Points);
        auto segments = graph.RegisterExternalBuffer(topology->Segments);
        auto counters = graph.RegisterExternalBuffer(topology->Counters);
        const auto source = FUintVector4(Desc.Slots, Desc.Points, Desc.Primitives, chunks);
        const auto pass = [&](auto shader, const TCHAR* name, FIntVector count)
        {
            auto parameters = graph.AllocParameters<FLiberaGpuPointSetTopologyParameters>();
            parameters->LiberaGpuPointSetTopologyPoints = graph.CreateSRV(points);
            parameters->LiberaGpuPointSetTopologySegments = graph.CreateSRV(segments);
            parameters->LiberaGpuPointSetTopologyCounters = graph.CreateSRV(counters);
            parameters->LiberaGpuPointSetTopologyRegion = graph.CreateUAV(region);
            parameters->LiberaGpuPointSetTopologyScratch = graph.CreateUAV(scratch);
            parameters->LiberaGpuPointSetTopologySource = source;
            FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.PointSetTopology%s", profileName, name), shader, parameters, count);
        };
        pass(TShaderMapRef<FLiberaGpuPointSetTopologyCountCS>(shaders), TEXT("Count"), groups);
        pass(TShaderMapRef<FLiberaGpuPointSetTopologyScanCS>(shaders), TEXT("Scan"), FIntVector(1, 1, 1));
        pass(TShaderMapRef<FLiberaGpuPointSetTopologyWriteCS>(shaders), TEXT("Write"), groups);
    }
    if (!readBack || !bReadBack.load()) return;
    auto free = -1;
    for (int32 index = 0; index < Ring && free < 0; ++index)
        if (!bPending[index]) free = index;
    if (free < 0) return; // never wait: a busy ring skips this frame
    if (!Readbacks[free]) Readbacks[free] = MakeUnique<FRHIGPUBufferReadback>(TEXT("LiberaGpu.PointSetReadback"));
    AddEnqueueCopyPass(graph, Readbacks[free].Get(), region, Desc.RegionWords * 4u);
    Enqueued[free] = ++Sequence;
    bPending[free] = true;
    ++ReadbacksQueued;
}

FRDGBufferRef FLiberaGpuPointSetPublish::RegisterRegion(FRDGBuilder& graph) const
{
    return Region ? graph.RegisterExternalBuffer(Region) : FRDGBufferRef{};
}

bool FLiberaGpuPointSetPublish::AddInstallPass(FRDGBuilder& graph, FRDGBufferRef worldFields, const TCHAR* profileName) const
{
    if (!Region || !worldFields) return false;
    auto parameters = graph.AllocParameters<FLiberaGpuPointSetInstallParameters>();
    parameters->LiberaGpuPointSetInstallRegion = graph.CreateSRV(graph.RegisterExternalBuffer(Region));
    parameters->LiberaGpuPointSetInstallWorldField = graph.CreateUAV(worldFields);
    parameters->LiberaGpuPointSetInstallInstall = FUintVector4(Desc.Set, Desc.RegionWords, 0, 0);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.PointSetInstall.%u", profileName, Desc.Set),
        TShaderMapRef<FLiberaGpuPointSetInstallCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), parameters,
        FIntVector(FMath::DivideAndRoundUp(Desc.RegionWords, 64u), 1, 1));
    return true;
}

bool FLiberaGpuPointSetPublish::Consume(TArray<uint32>& words)
{
    FScopeLock scope(&Lock);
    if (!bFresh || bStopping) return false;
    words = Words;
    bFresh = false;
    return true;
}

void FLiberaGpuPointSetPublish::Stop(TArray<uint32>& words)
{
    auto region = std::vector<uint32>{};
    if (Desc.Topology < 0) liberafx::gpu_point_set::publishParticles(nullptr, 0, Desc.Points, region, Desc.Events);
    else liberafx::gpu_point_set::publishTopology(nullptr, 0, nullptr, 0, Desc.Slots, Desc.Points, Desc.Primitives, region);
    words = TArray<uint32>(region.data(), int32(region.size()));
    FScopeLock scope(&Lock);
    bStopping = true;
}

void FLiberaGpuPointSetPublish::Forget(FRDGBuilder& graph)
{
    if (Region) AddClearUAVPass(graph, graph.CreateUAV(graph.RegisterExternalBuffer(Region)), 0u);
    for (int32 index = 0; index < Ring; ++index) bForgotten[index] = bPending[index];
    FScopeLock scope(&Lock);
    bFresh = bStopping = false;
}

FRDGBufferRef AddLiberaGpuWorldFieldUpload(FRDGBuilder& graph, const TArray<uint32>* words,
    const TArray<TSharedPtr<FLiberaGpuPointSetPublish, ESPMode::ThreadSafe>>& publishes, const TCHAR* profileName, uint32& wordCount)
{
    const auto count = words ? uint32(words->Num()) : 0u;
    // Words from 27's value on are written on the GPU (the GPU Point Set regions): never uploaded.
    const auto tail = count > liberafx::point_set::kLbGpuTailWord ? (*words)[liberafx::point_set::kLbGpuTailWord] : 0u;
    const auto uploaded = tail > 0 && tail < count ? tail : count;
    auto buffer = AddLiberaGpuWorldFieldWords(graph, words, uploaded, false, TEXT("LiberaGpu.WorldFields"), wordCount);
    if (uploaded < count)
    {
        RDG_EVENT_SCOPE(graph, "LiberaGpu.PointSetInstall");
        for (const auto& publish : publishes)
            if (publish) publish->AddInstallPass(graph, buffer, profileName);
    }
    return buffer;
}
