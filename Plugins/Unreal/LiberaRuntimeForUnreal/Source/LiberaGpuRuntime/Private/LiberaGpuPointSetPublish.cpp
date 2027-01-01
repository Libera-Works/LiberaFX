// GPU Point Set sources (#140, docs/design/gpu-point-set-sources.md): snapshot, install and readback of a published set.
#include "LiberaGpuPointSetPublish.h"
#include "LiberaGpuFluidField.h"
#include "LiberaGpuState.h"
#include "LiberaGpuTopology.h"
#include "LiberaGpuWork.h"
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

void FLiberaGpuPointSetPublish::AddSnapshotPasses(FRDGBuilder& graph, FRDGBufferRef particles, uint32 particleLayout, const FLiberaGpuTopology* topology,
    const TCHAR* profileName, bool last)
{
    const auto lines = FromTopology();
    const auto built = lines ? topology && topology->bBuilt && topology->Points && topology->Segments && topology->Counters : particles != nullptr;
    if (!Source || !built) return;
    RDG_EVENT_SCOPE(graph, "LiberaGpu.PointSetSnapshot");
    auto region = Snapshot(graph, Region, Desc->regionWords, TEXT("LiberaGpu.PointSetRegion"));
    auto scratch = Snapshot(graph, Scratch, Desc->scratchWords, TEXT("LiberaGpu.PointSetScratch"));
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    auto given = TArray<FLiberaGpuWorkInput, TInlineAllocator<5>>{};
    if (lines)
    {
        Source->addPointSet(builder, liberafx::gpu_work::PointSetTopologyBuffers{0, 1, 2, 3, 4}, last);
        for (const auto& buffer : {topology->Points, topology->Segments, topology->Counters}) given.Add({graph.RegisterExternalBuffer(buffer), nullptr});
    }
    else
    {
        Source->addPointSet(builder, liberafx::gpu_work::PointSetParticlesBuffers{0, 1, 2}, particleLayout, last);
        given.Add({particles, nullptr});
    }
    given.Add({region, nullptr});
    given.Add({scratch, nullptr});
    const auto list = builder.view();
    AddLiberaGpuWork(graph, list, given, nullptr, profileName);
}

FRDGBufferRef FLiberaGpuPointSetPublish::RegisterRegion(FRDGBuilder& graph) const
{
    return Region ? graph.RegisterExternalBuffer(Region) : FRDGBufferRef{};
}

bool FLiberaGpuPointSetPublish::AddInstallPass(FRDGBuilder& graph, FRDGBufferRef worldFields, const TCHAR* profileName) const
{
    if (!Region || !worldFields) return false;
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    liberafx::gpu_work::addPointSetInstall(builder, Desc->set, Desc->regionWords, 0, 1);
    const FLiberaGpuWorkInput given[]{{graph.RegisterExternalBuffer(Region), nullptr}, {worldFields, nullptr}};
    AddLiberaGpuWork(graph, builder.view(), given, nullptr, profileName);
    return true;
}

void FLiberaGpuPointSetPublish::Clear(FRDGBuilder& graph) const
{
    if (Region) AddClearUAVPass(graph, graph.CreateUAV(graph.RegisterExternalBuffer(Region)), 0u);
}

FRDGBufferRef AddLiberaGpuWorldFieldUpload(FRDGBuilder& graph, const FLiberaGpuStep& step, const TCHAR* profileName)
{
    const auto words = step.Words();
    const auto uploaded = step.Step->worldFieldUpload;
    auto wordCount = 0u; // the step's values have it
    auto buffer = AddLiberaGpuWorldFieldWords(graph, words, uploaded, false, TEXT("LiberaGpu.WorldFields"), wordCount);
    if (uploaded < uint32(words.Num()))
    {
        // #140: every set of the scope, those of its waters too (#399).
        RDG_EVENT_SCOPE(graph, "LiberaGpu.PointSetInstall");
        const auto scope = step.Frame->systems[step.Step->system].scope;
        for (auto index = 0u; index < step.Frame->systemCount; ++index)
            if (step.Frame->systems[index].scope == scope)
                for (const auto& publish : step.States[index]->PointSetPublishes) publish->AddInstallPass(graph, buffer, profileName);
    }
    return buffer;
}
