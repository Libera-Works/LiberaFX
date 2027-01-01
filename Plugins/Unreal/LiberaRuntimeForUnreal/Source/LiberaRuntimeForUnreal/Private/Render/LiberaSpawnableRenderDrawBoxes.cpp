// #413: where the GPU draws of an effect in an editor's preview are, seen from their Bounds (docs/design/bounds.md, "What the
// preview measures"). The render thread measures them (LiberaGpuDrawBoxes.cpp).
#include "LiberaSpawnableRenderStateImpl.h"
#include "Engine/StaticMesh.h"
#include "Gpu/LiberaGpuDrawBoxes.h"

bool FLiberaSpawnableRenderState::FImpl::DrawBoxPlace(const FInstance& instance, const FLiberaDrawPlacement& placement, int32 gpuIndex,
    const FString& renderer, FLiberaGpuDrawBoxPlace& out) const
{
    if (!Owner.Effect().DrawBoxes || !instance.Definition->GpuNodeIds.IsValidIndex(gpuIndex) ||
        !InstancePlacement(placement, instance).WorldToBox(&Owner.Effect(), out.WorldToBox, out.Eye))
        return false;
    out.Log = Owner.Effect().DrawBoxes;
    out.Key = {instance.Definition->GpuNodeIds[gpuIndex].ToString(EGuidFormats::DigitsWithHyphensLower), renderer,
        placement.BoundsMode == ELiberaBoundsMode::Camera};
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ModelBoxPlace(const FInstance& instance, int32 index, FLiberaGpuDrawBoxPlace& out) const
{
    if (!Owner.Effect().DrawBoxes) return false;
    const auto& model = instance.Definition->GpuModels[index];
    const auto* mesh = model.bSprite ? model.Sprite.Mesh.Get()
        : !model.ProceduralModel.IsEmpty() && instance.GpuProceduralMeshes.IsValidIndex(index)
            ? instance.GpuProceduralMeshes[index].Get() : model.Draw.Mesh.Get();
    if (!mesh || !DrawBoxPlace(instance, model.Placement, model.GpuIndex, model.FlowId, out)) return false;
    mesh->GetBoundingBox().GetCenterAndExtents(out.MeshCentre, out.MeshExtent);
    return true;
}

void FLiberaSpawnableRenderState::FImpl::PlaceStripBoxes(const FInstance& instance)
{
    if (!Owner.Effect().DrawBoxes) return;
    const auto& programs = instance.Definition->GpuStrips;
    for (auto gpuIndex = 0; gpuIndex < programs.Num(); ++gpuIndex)
    {
        auto* runtime = programs[gpuIndex].IsEmpty() ? nullptr : GpuModelRuntime(instance, gpuIndex);
        if (!runtime) continue;
        auto places = TArray<TOptional<FLiberaGpuDrawBoxPlace>>{};
        for (const auto& strip : programs[gpuIndex])
        {
            auto place = FLiberaGpuDrawBoxPlace{};
            auto& to = places.AddDefaulted_GetRef();
            if (strip.bDrawn && DrawBoxPlace(instance, strip.Placement, gpuIndex, strip.Node, place)) to = MoveTemp(place);
        }
        runtime->SetTopologyDrawBoxes(places);
    }
}
