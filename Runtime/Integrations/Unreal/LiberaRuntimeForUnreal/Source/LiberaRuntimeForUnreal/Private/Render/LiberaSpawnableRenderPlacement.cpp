// Draw order (#130) and bounds (#133) of a Spawnable's renderers: reading each renderer entry's placement and the
// sort keys and bounds its primitives got (LiberaDrawPlacement.h has the mechanism).
#include "LiberaSpawnableRenderStateImpl.h"

bool FLiberaSpawnableRenderState::FImpl::ReadPlacement(const TSharedPtr<FJsonObject>& object, const FDefinition& definition,
    FLiberaDrawPlacement& placement)
{
    auto error = FString{};
    return LiberaDrawPlacement::Read(object, definition.SortGroups, placement, error) || Fail(error);
}

void FLiberaSpawnableRenderState::GetPrimitiveSortInfo(TArray<FLiberaNativePrimitiveSortInfo>& primitives) const
{
    check(IsInGameThread());
    primitives.Reset();
    const auto add = [&](const TCHAR* kind, const FGuid& id, const auto& primitive)
    {
        auto info = FLiberaNativePrimitiveSortInfo{};
        if (!primitive.GetSortInfo(info)) return;
        info.Kind = kind;
        info.RendererId = id;
        primitives.Add(MoveTemp(info));
    };
    for (const auto& instance : Impl->Instances)
    {
        const auto& definition = *instance->Definition;
        for (auto index = 0; index < instance->Draws.Num() && index < definition.Draws.Num(); ++index)
            if (instance->Draws[index]) add(TEXT("directDraw"), definition.Draws[index].Id, *instance->Draws[index]);
        for (auto index = 0; index < instance->CpuDraws.Num() && index < definition.CpuParticles.Num(); ++index)
        {
            const auto& system = definition.CpuParticles[index];
            const auto* kind = system.bMetaball ? TEXT("cpuMetaball") : system.bModel ? TEXT("cpuModel") : TEXT("cpuSprite");
            LiberaCpuParticleRendering::ForEach(instance->CpuDraws[index], [&](const LiberaCpuParticleRendering::FBatch& batch)
            {
                if (batch.Primitive) add(kind, system.Id, *batch.Primitive);
                if (batch.MetaballPrimitive) add(kind, system.Id, *batch.MetaballPrimitive);
            });
        }
        for (auto index = 0; index < instance->Ribbons.Num() && index < definition.Ribbons.Num(); ++index)
        {
            auto info = FLiberaNativePrimitiveSortInfo{};
            if (!instance->Ribbons[index] || !instance->Ribbons[index]->GetSortInfo(info)) continue;
            info.Kind = TEXT("ribbon");
            info.RendererId = definition.Ribbons[index].Definition.nodeId;
            primitives.Add(MoveTemp(info));
        }
        for (auto index = 0; index < definition.GpuModels.Num(); ++index)
        {
            const auto& model = definition.GpuModels[index];
            const auto id = definition.GpuNodeIds.IsValidIndex(model.GpuIndex) ? definition.GpuNodeIds[model.GpuIndex] : FGuid{};
            if (instance->GpuModels.IsValidIndex(index) && instance->GpuModels[index])
                add(model.bSprite ? TEXT("gpuSprite") : TEXT("gpuModel"), id, *instance->GpuModels[index]);
            if (instance->GpuMetaballs.IsValidIndex(index) && instance->GpuMetaballs[index])
                add(TEXT("gpuMetaball"), id, *instance->GpuMetaballs[index]);
        }
    }
}
