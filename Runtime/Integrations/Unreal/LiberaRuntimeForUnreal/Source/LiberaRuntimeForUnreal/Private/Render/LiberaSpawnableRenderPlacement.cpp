// Draw order (#130) and bounds (#133) of a Spawnable's renderers: each renderer's placement from Core's draw
// description and the sort keys and bounds its primitives got (LiberaDrawPlacement.h has the mechanism).
#include "LiberaSpawnableRenderStateImpl.h"

bool FLiberaSpawnableRenderState::FImpl::ReadPlacement(const liberafx::draw::Target& target,
    const std::optional<liberafx::draw::Bounds>& bounds, const FDefinition& definition, FLiberaDrawPlacement& placement)
{
    LiberaDrawPlacement::FromDescription(target, bounds ? *bounds : liberafx::draw::Bounds{}, placement);
    if (!bounds)
    {
        // A GPU renderer without bounds keeps the engine's own.
        placement.BoundsMode = ELiberaBoundsMode::Legacy;
        placement.Padding = 0;
    }
    placement.Epsilon = static_cast<float>(liberafx::host::sortOffset(1, Owner.EffectCoordinateBasis()));
    placement.View = definition.RenderView;
    placement.ViewToken = definition.RenderViewToken;
    placement.LodToken = LiberaLodViews::Token(definition.Lod, target.levels);
    placement.LodEntry = target.levels;
    placement.FadeToken = LiberaLodViews::FadeToken(definition.Lod, target.levels, 0);
    return true;
}

FName FLiberaSpawnableRenderState::GetRenderView(const FGuid& container) const
{
    const auto* definition = Impl->Definitions.Find(container);
    return definition && *definition ? (*definition)->RenderView : FName(TEXT("Game"));
}

FPrimitiveComponentId FLiberaSpawnableRenderState::GetRenderViewToken(const FGuid& container) const
{
    const auto* definition = Impl->Definitions.Find(container);
    return definition && *definition ? (*definition)->RenderViewToken : FPrimitiveComponentId{};
}

void FLiberaSpawnableRenderState::GetPrimitiveSortInfo(TArray<FLiberaNativePrimitiveSortInfo>& primitives) const
{
    check(IsInGameThread());
    primitives.Reset();
    const FInstance* current = nullptr;
    auto visibilityKind = uint32{0}; // #135: the card's visibility key kind (0 = not tracked)
    const auto add = [&](const TCHAR* kind, const FGuid& id, const auto& primitive)
    {
        auto info = FLiberaNativePrimitiveSortInfo{};
        if (!primitive.GetSortInfo(info)) return;
        info.Kind = kind;
        info.RendererId = id;
        if (visibilityKind) Impl->FillVisibility(*current, id, visibilityKind, info);
        primitives.Add(MoveTemp(info));
    };
    for (const auto& instance : Impl->Instances)
    {
        const auto& definition = *instance->Definition;
        current = instance.Get();
        visibilityKind = 0;
        for (auto index = 0; index < instance->CpuDraws.Num() && index < definition.CpuParticles.Num(); ++index)
        {
            const auto& system = definition.CpuParticles[index];
            const auto* kind = system.bMetaball ? TEXT("cpuMetaball") : system.bModel ? TEXT("cpuModel") : TEXT("cpuSprite");
            visibilityKind = system.bMetaball ? 3 : system.bModel ? 2 : 1;
            LiberaCpuParticleRendering::ForEach(instance->CpuDraws[index], [&](const LiberaCpuParticleRendering::FBatch& batch)
            {
                if (batch.Primitive) add(kind, system.Id, *batch.Primitive);
                if (batch.GpuSpritePrimitive) add(kind, system.Id, *batch.GpuSpritePrimitive);
                if (batch.ExpandedPrimitive) add(kind, system.Id, *batch.ExpandedPrimitive); // #285
                if (batch.BatchMember && batch.BatchMember->DrawnBy) add(kind, system.Id, *batch.BatchMember->DrawnBy); // #265
                if (batch.MetaballPrimitive) add(kind, system.Id, *batch.MetaballPrimitive);
            });
        }
        visibilityKind = 0;
        for (auto index = 0; index < instance->Ribbons.Num() && index < definition.Ribbons.Num(); ++index)
        {
            auto info = FLiberaNativePrimitiveSortInfo{};
            if (!instance->Ribbons[index] || !instance->Ribbons[index]->GetSortInfo(info)) continue;
            info.Kind = TEXT("ribbon");
            info.RendererId = definition.Ribbons[index].Definition.nodeId;
            // #254: its visibility (ShouldBuildDraw's key): "off (quality/LOD)" while no view draws it (no strip built).
            Impl->FillVisibility(*current, info.RendererId, 8u | (uint32(index) << 8), info);
            primitives.Add(MoveTemp(info));
        }
        for (auto index = 0; index < definition.GpuModels.Num(); ++index)
        {
            const auto& model = definition.GpuModels[index];
            const auto id = definition.GpuNodeIds.IsValidIndex(model.GpuIndex) ? definition.GpuNodeIds[model.GpuIndex] : FGuid{};
            visibilityKind = (model.bRibbonSurface ? 6u : model.bMetaball ? 5u : 4u) | (uint32(index) << 8);
            if (instance->GpuModels.IsValidIndex(index) && instance->GpuModels[index])
                add(model.bSprite ? TEXT("gpuSprite") : TEXT("gpuModel"), id, *instance->GpuModels[index]);
            if (instance->GpuMetaballs.IsValidIndex(index) && instance->GpuMetaballs[index])
                add(model.bRibbonSurface ? TEXT("gpuRibbon") : TEXT("gpuMetaball"), id, *instance->GpuMetaballs[index]);
        }
    }
}
