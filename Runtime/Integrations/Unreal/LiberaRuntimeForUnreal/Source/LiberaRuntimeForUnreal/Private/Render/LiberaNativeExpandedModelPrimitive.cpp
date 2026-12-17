// #285 stage 2: a CPU Model Renderer's vertex-expansion primitive (LiberaNativeExpandedModelPrimitive.h).
#include "LiberaNativeExpandedModelPrimitive.h"
#include "LiberaGpuModelExpansion.h"
#include "LiberaNativeRenderTargets.h"
#include "Render/LiberaRenderViewTokens.h"
#include "LiberaSpawnableComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MaterialShared.h"
#include "Misc/EngineVersionComparison.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveSceneProxyDesc.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"

class FLiberaExpandedModelSceneProxy final : public FPrimitiveSceneProxy
{
public:
    FLiberaExpandedModelSceneProxy(const FPrimitiveSceneProxyDesc& description,
        TSharedRef<FLiberaGpuModelExpansion, ESPMode::ThreadSafe> expansion, TArrayView<UMaterialInterface* const> materials)
        : FPrimitiveSceneProxy(description), Expansion(MoveTemp(expansion))
    {
        for (auto section = 0; section < Expansion->NumSections(); ++section)
        {
            const auto slot = Expansion->SectionMaterial(section);
            auto* material = materials.IsValidIndex(slot) && materials[slot] ? materials[slot]
                : UMaterial::GetDefaultMaterial(MD_Surface);
            SectionMaterials.Add(material->GetRenderProxy());
#if UE_VERSION_OLDER_THAN(5, 7, 0)
            MaterialRelevance |= material->GetRelevance_Concurrent(GetScene().GetFeatureLevel());
#else
            MaterialRelevance |= material->GetRelevance_Concurrent(GetScene().GetShaderPlatform());
#endif
        }
    }

    virtual SIZE_T GetTypeHash() const override
    {
        static auto unique = 0;
        return reinterpret_cast<SIZE_T>(&unique);
    }

    virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& views,
        const FSceneViewFamily&, uint32 visibility, FMeshElementCollector& collector) const override
    {
        for (auto viewIndex = 0; viewIndex < views.Num(); ++viewIndex)
        {
            if ((visibility & (1u << viewIndex)) == 0 || !bOwnerVisible.load(std::memory_order_relaxed)) continue;
            const auto begun = bRenderTargetSlot ? FLiberaRenderTargetCapture::Begin(collector, viewIndex) : 0;
            for (auto section = 0; section < SectionMaterials.Num(); ++section)
                Expansion->Draw(*this, SectionMaterials[section], section, viewIndex, collector);
            if (bRenderTargetSlot) SlotCapture.End(*views[viewIndex], collector, viewIndex, begun);
        }
    }

    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* view) const override
    {
        auto relevance = FPrimitiveViewRelevance{};
        relevance.bDrawRelevance = IsShown(view) && bOwnerVisible.load(std::memory_order_relaxed) &&
            LiberaRenderViews::Draws(*view, ViewToken) && LiberaRenderViews::Draws(*view, LodToken) &&
            LiberaRenderViews::Draws(*view, FadeToken);
        relevance.bDynamicRelevance = true;
        relevance.bRenderInMainPass = ShouldRenderInMainPass();
        relevance.bShadowRelevance = IsShadowCast(view);
        MaterialRelevance.SetPrimitiveViewRelevance(relevance);
        return relevance;
    }

    virtual uint32 GetMemoryFootprint() const override
    {
        return static_cast<uint32>(sizeof(*this) + GetAllocatedSize() + SectionMaterials.GetAllocatedSize());
    }

    void SetOwnerVisible(bool visible) { bOwnerVisible.store(visible, std::memory_order_relaxed); }

    bool bRenderTargetSlot = false;
    FPrimitiveComponentId ViewToken;
    FPrimitiveComponentId LodToken;
    FPrimitiveComponentId FadeToken;
    mutable FLiberaRenderTargetCapture SlotCapture;

private:
    TSharedRef<FLiberaGpuModelExpansion, ESPMode::ThreadSafe> Expansion;
    TArray<const FMaterialRenderProxy*> SectionMaterials;
    FMaterialRelevance MaterialRelevance;
    std::atomic<bool> bOwnerVisible = true;
};

struct FLiberaExpandedModelSceneProxyDesc final : FPrimitiveSceneProxyDesc
{
    TArray<UMaterialInterface*> Materials;

    virtual void GetUsedMaterials(TArray<UMaterialInterface*>& outMaterials, bool bGetDebugMaterials = false) const override
    {
        static_cast<void>(bGetDebugMaterials);
        for (auto* material : Materials)
            if (material) outMaterials.Add(material);
    }
};

bool FLiberaNativeExpandedModelPrimitive::Create(ULiberaSpawnableComponent& owner,
    TSharedRef<FLiberaGpuModelExpansion, ESPMode::ThreadSafe> expansion, TArrayView<UMaterialInterface* const> materials,
    const FVector& origin)
{
    check(IsInGameThread());
    auto* actor = owner.GetOwner();
    auto* world = actor ? actor->GetWorld() : nullptr;
    if (!actor || !world || !world->Scene) return false;
    auto proxyDesc = FLiberaExpandedModelSceneProxyDesc{};
    proxyDesc.Scene = world->Scene;
    proxyDesc.World = world;
    proxyDesc.Owner = actor;
    proxyDesc.Component = &owner;
    for (auto* material : materials)
    {
        proxyDesc.Materials.Add(material);
        MaterialObjects.Emplace(material);
    }
    LiberaNativeRenderPrimitives::SetSortKeys(proxyDesc, Placement);
    proxyDesc.CustomPrimitiveData = &CustomPrimitiveData;
    proxyDesc.FeatureLevel = world->Scene->GetFeatureLevel();
    proxyDesc.Mobility = EComponentMobility::Movable;
    // As the instanced CPU model primitive: no shadows.
    proxyDesc.CastShadow = false;
    proxyDesc.bCastDynamicShadow = false;
    proxyDesc.bCastStaticShadow = false;
    proxyDesc.bIsVisible = true;
    proxyDesc.bRenderInMainPass = true;
    LiberaNativeRenderTargets::HideFromScenePasses(proxyDesc, Placement);
    Scene = world->Scene;
    OwnerObject.Reset(&owner);
    LocalBounds = FBoxSphereBounds(FVector::ZeroVector, FVector::ZeroVector, 0);
    LiberaNativeRenderPrimitives::SetInitialSceneState(SceneDesc, SceneData, CustomPrimitiveData, *OwnerObject.Get(),
        *Scene, FTransform(origin), LocalBounds, WorldBounds, Placement);
    auto* proxy = new FLiberaExpandedModelSceneProxy(proxyDesc, MoveTemp(expansion), materials);
    proxy->bRenderTargetSlot = !Placement.Slot.IsNone();
    proxy->ViewToken = Placement.ViewToken;
    proxy->LodToken = Placement.LodToken;
    proxy->FadeToken = Placement.FadeToken;
    SceneData.SceneProxy = proxy;
    Scene->AddPrimitive(&SceneDesc);
    bAdded = true;
    SlotHandle = LiberaNativeRenderTargets::Register(world, Placement, [proxy](const FSceneView& view, FLiberaRenderTargetMeshes& out)
    {
        proxy->SlotCapture.Gather(*proxy, view, out);
    });
    return true;
}

void FLiberaNativeExpandedModelPrimitive::SetBounds(const FBoxSphereBounds& world, const FVector& origin)
{
    check(IsInGameThread());
    const auto transform = FTransform(origin);
    WorldBounds = world;
    LocalBounds = world.TransformBy(transform.ToInverseMatrixWithScale());
    SceneDesc.RenderMatrix = transform.ToMatrixWithScale();
    SceneDesc.AttachmentRootPosition = origin;
    LiberaNativeRenderPrimitives::ApplyPlacement(SceneDesc, Placement, OwnerObject.Get(), WorldBounds, LocalBounds,
        SceneDesc.RenderMatrix);
    if (bAdded && Scene) Scene->UpdatePrimitiveTransform(&SceneDesc);
}

void FLiberaNativeExpandedModelPrimitive::RefreshBounds()
{
    check(IsInGameThread());
    if (!bAdded || !Scene || !Placement.ChangesBounds()) return;
    const auto bounds = Placement.Resolve(OwnerObject.Get(), WorldBounds);
    if (bounds.Origin.Equals(SceneDesc.Bounds.Origin, 0.01) && bounds.BoxExtent.Equals(SceneDesc.Bounds.BoxExtent, 0.01)) return;
    SceneDesc.Bounds = bounds;
    SceneDesc.LocalBounds = bounds.TransformBy(SceneDesc.RenderMatrix.Inverse());
    Scene->UpdatePrimitiveTransform(&SceneDesc);
}

void FLiberaNativeExpandedModelPrimitive::SetVisible(bool visible)
{
    check(IsInGameThread());
    if (auto* proxy = static_cast<FLiberaExpandedModelSceneProxy*>(SceneDesc.GetSceneProxy())) proxy->SetOwnerVisible(visible);
}

bool FLiberaNativeExpandedModelPrimitive::GetSortInfo(FLiberaPrimitiveSortInfo& info) const
{
    return bAdded && LiberaNativeRenderPrimitives::SortInfo(SceneDesc, WorldBounds, info);
}

float FLiberaNativeExpandedModelPrimitive::GetLastDrawnTime() const
{
    return LiberaNativeRenderPrimitives::LastDrawnTime(SceneData);
}

void FLiberaNativeExpandedModelPrimitive::Remove()
{
    check(IsInGameThread());
    if (!bAdded || !Scene) return;
    SlotHandle.Reset();
    Scene->RemovePrimitive(&SceneDesc);
    Scene->ReleasePrimitive(&SceneDesc);
    bAdded = false;
    bRemovalPending = true;
    RemovalFence.BeginFence();
}

FLiberaNativeExpandedModelPrimitive::~FLiberaNativeExpandedModelPrimitive()
{
    check(IsInGameThread());
    Remove();
    if (bRemovalPending) RemovalFence.Wait();
}
