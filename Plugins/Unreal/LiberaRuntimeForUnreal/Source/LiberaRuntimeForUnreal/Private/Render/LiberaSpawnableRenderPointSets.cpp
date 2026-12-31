// GPU particles and GPU topologies as Point Set sources (#140, docs/design/gpu-point-set-sources.md): the scope's sources
// for its GPU readers, and the readback hand-off for its CPU readers (owner thread, before the next advance).
#include "LiberaSpawnableRenderStateImpl.h"

bool FLiberaSpawnableRenderState::FImpl::PublishGpuPointSets(FInstance& instance)
{
    auto runtimes = TArray<ULiberaGpuEffectRuntime*, TInlineAllocator<8>>{};
    auto publishers = TArray<ULiberaGpuEffectRuntime*, TInlineAllocator<8>>{}; // the runtimes, and the waters that throw spray (#399)
    auto stopping = TArray<bool, TInlineAllocator<8>>{}; // #549, for each of runtimes: off since this frame, and empty from now on
    auto sources = 0;
    for (auto index = 0; index < instance.Gpu.Num(); ++index)
    {
        if (!instance.GpuRuntimeIsFluid.IsValidIndex(index) || !instance.Gpu[index].IsValid()) continue;
        publishers.Add(instance.Gpu[index].Get());
        if (!instance.GpuRuntimeIsFluid[index])
        {
            runtimes.Add(instance.Gpu[index].Get());
            stopping.Add(!runtimes.Last()->IsQualityStopped() && instance.GpuRuntimeNodeIds.IsValidIndex(index) &&
                IsGpuSystemStopped(instance, instance.GpuRuntimeNodeIds[index]));
        }
        sources += instance.Gpu[index]->GetPointSetPublishCount();
    }
    if (sources == 0) return true;
    // Set indices are the scope's Point Set table: every GPU reader of the scope installs every source of the scope.
    const auto host = Host(instance);
    if (!host) return Fail(TEXT("Cannot read whether a CPU reader reads a GPU Point Set."), host.Result);
    for (auto system = 0; system < runtimes.Num(); ++system)
    {
        auto* runtime = runtimes[system];
        runtime->SetPointSetScope(publishers);
        for (auto index = 0; index < runtime->GetPointSetPublishCount(); ++index)
        {
            const auto set = runtime->GetPointSetPublish(index)->Set;
            auto wanted = false;
            const auto read = host->gpuPointSetReadBack(host.Scope, set, wanted);
            if (read == liberafx::Result::InvalidHandle) wanted = false; // the scope has no CPU world, so no CPU reader
            else if (read != liberafx::Result::Ok) return Fail(TEXT("Cannot read whether a CPU reader reads a GPU Point Set."), ToLiberaResult(read));
            // Read back only while a CPU reader reads the set; a region arrives 2-3 frames after its snapshot.
            runtime->SetPointSetReadBack(index, wanted);
            auto words = TArray<uint32>{};
            if (stopping[system]) runtime->StopPointSet(index, words);
            else if (!runtime->ConsumePointSet(index, words)) continue;
            if (!wanted) continue;
            const auto result = host->setGpuPointSet(host.Scope, set, words.GetData(), static_cast<std::uint64_t>(words.Num()));
            if (result != liberafx::Result::Ok) return Fail(TEXT("Core rejected a read-back GPU Point Set region."), ToLiberaResult(result));
            runtime->CountPointSetHandOff(index);
        }
    }
    return true;
}
