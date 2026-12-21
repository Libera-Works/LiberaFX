// GPU particles and GPU topologies as Point Set sources (#140, docs/design/gpu-point-set-sources.md): the scope's sources
// for its GPU readers, and the readback hand-off for its CPU readers (owner thread, before the next advance).
#include "LiberaSpawnableRenderStateImpl.h"

bool FLiberaSpawnableRenderState::FImpl::PublishGpuPointSets(FInstance& instance)
{
    auto runtimes = TArray<ULiberaGpuEffectRuntime*, TInlineAllocator<8>>{};
    auto sources = 0;
    for (auto index = 0; index < instance.Gpu.Num(); ++index)
    {
        if (!instance.GpuRuntimeIsFluid.IsValidIndex(index) || instance.GpuRuntimeIsFluid[index] || !instance.Gpu[index].IsValid())
            continue;
        runtimes.Add(instance.Gpu[index].Get());
        sources += instance.Gpu[index]->GetPointSetPublishCount();
    }
    if (sources == 0) return true;
    // Set indices are the scope's Point Set table: every GPU reader of the scope installs every source of the scope.
    const auto scope = instance.Container.IsValid() ? instance.Id : 0;
    for (auto* runtime : runtimes)
    {
        runtime->SetPointSetScope(runtimes);
        for (auto index = 0; index < runtime->GetPointSetPublishCount(); ++index)
        {
            const auto set = runtime->GetPointSetPublish(index)->Set;
            auto wanted = false;
            const auto read = Owner.ReadGpuPointSetReadBack(instance.Container, scope, set, wanted);
            if (read != ELiberaRuntimeResult::Ok)
                return Fail(TEXT("Cannot read whether a CPU reader reads a GPU Point Set."), read);
            // Read back only while a CPU reader reads the set; a region arrives 2-3 frames after its snapshot.
            runtime->SetPointSetReadBack(index, wanted);
            auto words = TArray<uint32>{};
            if (!runtime->ConsumePointSet(index, words) || !wanted) continue;
            const auto result = Owner.SetGpuPointSet(instance.Container, scope, set, words.GetData(), words.Num());
            if (result != ELiberaRuntimeResult::Ok)
                return Fail(TEXT("Core rejected a read-back GPU Point Set region."), result);
            runtime->CountPointSetHandOff(index);
        }
    }
    return true;
}
