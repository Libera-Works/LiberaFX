// The mesh-section primitive of CPU ribbons and of metaball and GPU ribbon surfaces (the instanced and static mesh
// primitives are in LiberaNativeRenderPrimitives.cpp).
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaNativeRenderPrimitivesShared.h"
#include "PrimitiveSceneInfo.h"
#include "LiberaNativeRenderTargets.h"
#include "LiberaRenderTargetRegistry.h"
#include "LiberaCpuMetaballSurface.h"
#include "LiberaGpuMetaballSurface.h"
#include "Render/LiberaRenderViewTokens.h"
#include "LiberaDrawViews.h"
#include "LiberaMaterialLodFade.h"

#include "LiberaEffectPlay.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "InstanceDataSceneProxy.h"
#include "InstancedStaticMeshSceneProxyDesc.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MaterialShared.h"
#include "MeshBuilderOneFrameResources.h"
#include "Misc/EngineVersionComparison.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveSceneProxyDesc.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "RenderCommandFence.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "StaticMeshSceneProxy.h"
#include "StaticMeshSceneProxyDesc.h"
#include <utility>

class FLiberaRibbonSceneProxy final : public FPrimitiveSceneProxy
{
public:
    FLiberaRibbonSceneProxy(const FPrimitiveSceneProxyDesc& description,
        UMaterialInterface& material, std::shared_ptr<std::atomic<bool>> exactMaterialFailure,
        TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe> gpuSurface, TSharedPtr<FLiberaCpuMetaballSurface, ESPMode::ThreadSafe> cpuSurface)
        : FPrimitiveSceneProxy(description), ExactMaterialFailure(std::move(exactMaterialFailure)), GpuSurface(MoveTemp(gpuSurface)), CpuSurface(MoveTemp(cpuSurface))
    {
        // A CPU ribbon's FDynamicMeshBuilder::GetMeshElement records on the render thread's command list.
        bSupportsParallelGDME = GpuSurface.IsValid() || CpuSurface.IsValid();
        MaterialProxy = material.GetRenderProxy();
#if UE_VERSION_OLDER_THAN(5, 7, 0)
        MaterialRelevance = material.GetRelevance_Concurrent(GetScene().GetFeatureLevel());
#else
        MaterialRelevance = material.GetRelevance_Concurrent(GetScene().GetShaderPlatform());
#endif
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
            if ((visibility & (1u << viewIndex)) == 0 || !bOwnerVisible.load(std::memory_order_relaxed))
            {
                continue;
            }
            if (ExactMaterialFailure)
            {
                if (ExactMaterialFailure->load(std::memory_order_acquire))
                {
                    continue;
                }
                const auto* exact = MaterialProxy ? MaterialProxy->GetMaterialNoFallback(views[viewIndex]->GetFeatureLevel()) : nullptr;
                if (!exact || !exact->IsRenderingThreadShaderMapComplete())
                {
                    ExactMaterialFailure->store(true, std::memory_order_release);
                    continue;
                }
            }
            // #132: under a Render Texture target the proxy is in no scene pass; the slot pass draws what it adds here.
            const auto begun = bRenderTargetSlot ? FLiberaRenderTargetCapture::Begin(collector, viewIndex) : 0;
            if (GpuSurface)
            {
                GpuSurface->Draw(*this, MaterialProxy, viewIndex, collector, bTurned,
                    views[viewIndex]->GetDynamicMeshElementsShadowCullFrustum() != nullptr);
            }
            else if (CpuSurface)
            {
                CpuSurface->Draw(*this, MaterialProxy, viewIndex, collector);
            }
            else if (!Vertices.IsEmpty())
            {
                auto builder = FDynamicMeshBuilder(views[viewIndex]->GetFeatureLevel(), kLbRibbonTexCoords);
                builder.ReserveVertices(Vertices.Num());
                builder.AddVertices(Vertices);
                builder.AddTriangles(Indices);
                // #341: with the proxy's own parameters: GetMesh leaves out the Custom Primitive Data, and with it LOD Fade.
                auto parameters = FPrimitiveUniformShaderParametersBuilder{};
                BuildUniformShaderParameters(parameters);
                parameters.ReceivesDecals(false);
                auto& mesh = collector.AllocateMesh();
                // #342: its sides are the material's (no "disable backface culling").
                builder.GetMeshElement(parameters.Build(), MaterialProxy, SDPG_World, false, viewIndex,
                    collector.AllocateOneFrameResource<FMeshBuilderOneFrameResources>(), mesh);
                mesh.bCanApplyViewModeOverrides = false;
                collector.AddMesh(viewIndex, mesh);
            }
            if (bRenderTargetSlot) SlotCapture.End(*views[viewIndex], collector, viewIndex, begun);
        }
    }

    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* view) const override
    {
        auto relevance = FPrimitiveViewRelevance{};
        relevance.bDrawRelevance = IsShown(view) && bOwnerVisible.load(std::memory_order_relaxed) &&
            LiberaRenderViews::Draws(*view, ViewToken) && LiberaRenderViews::Draws(*view, LodToken) &&
            (!MaterialWait || MaterialWait->IsOver(view->GetFeatureLevel())) && DrawsVariant(*view, Views, FadeToken); // #249 the view's own LOD Fade variant, #285 or its own copy
        relevance.bDynamicRelevance = true;
        relevance.bRenderInMainPass = ShouldRenderInMainPass();
        relevance.bShadowRelevance = relevance.bDrawRelevance && IsShadowCast(view);
        MaterialRelevance.SetPrimitiveViewRelevance(relevance);
        // #647: with a velocity pass before the base pass, an opaque primitive that can move writes its depth there only.
        relevance.bVelocityRelevance = DrawsVelocity() && relevance.bOpaque && relevance.bRenderInMainPass;
        return relevance;
    }

    virtual uint32 GetMemoryFootprint() const override
    {
        return static_cast<uint32>(sizeof(*this) + GetAllocatedSize() +
            Vertices.GetAllocatedSize() + Indices.GetAllocatedSize());
    }

    void SetOwnerVisible(bool visible)
    {
        bOwnerVisible.store(visible, std::memory_order_relaxed);
    }

    // #553: the scene removes this primitive. It deletes the proxy only when a view draws the scene, which may be never (a minimized
    // game), and no view draws it any more: what it holds goes now.
    virtual void DestroyRenderThreadResources() override
    {
        GpuSurface.Reset();
        CpuSurface.Reset();
        Vertices.Empty();
        Indices.Empty();
    }

    void SetGeometry(TArray<FDynamicMeshVertex>& vertices, TArray<uint32>& indices)
    {
        Swap(Vertices, vertices);
        Swap(Indices, indices);
        if (bTurned)
            for (auto index = 0; index + 2 < Indices.Num(); index += 3) Swap(Indices[index + 1], Indices[index + 2]);
    }

    void SetSurface(FRHICommandListBase& commandList, const FLiberaCpuMetaballSurface::FVertices& vertices)
    {
        CpuSurface->Upload(commandList, vertices, bTurned);
    }

    // #342: Core winds a surface's triangles the other way round from Unreal, unless the effect's basis mirrors them: a
    // one-sided material would show the back. Set before the proxy is added. Procedural models turn theirs themselves.
    bool bTurned = false;
    // #132: set before the proxy is added when it draws into a render target slot.
    bool bRenderTargetSlot = false;
    // #128: the scope's Render View token, set before the proxy is added.
    FPrimitiveComponentId ViewToken;
    // #146/#185: the renderer's quality / LOD token (LiberaLodViews.h), set before the proxy is added.
    FPrimitiveComponentId LodToken;
    FPrimitiveComponentId FadeToken; // #249
    FLiberaViewFilter Views; // #285, render thread once the proxy is added
    TUniquePtr<ILiberaMaterialWait> MaterialWait; // #518, set before the proxy is added
    mutable FLiberaRenderTargetCapture SlotCapture;

private:
    TArray<FDynamicMeshVertex> Vertices;
    TArray<uint32> Indices;
    const FMaterialRenderProxy* MaterialProxy = nullptr;
    FMaterialRelevance MaterialRelevance;
    std::atomic<bool> bOwnerVisible = true;
    std::shared_ptr<std::atomic<bool>> ExactMaterialFailure;
    TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe> GpuSurface;
    TSharedPtr<FLiberaCpuMetaballSurface, ESPMode::ThreadSafe> CpuSurface;
};

struct FLiberaRibbonSceneProxyDesc final : FPrimitiveSceneProxyDesc
{
    UMaterialInterface* Material = nullptr;

    virtual void GetUsedMaterials(TArray<UMaterialInterface*>& outMaterials,
        bool bGetDebugMaterials = false) const override
    {
        static_cast<void>(bGetDebugMaterials);
        if (Material)
        {
            outMaterials.Add(Material);
        }
    }
};

void FLiberaNativeRibbonPrimitive::SetLodFade(const FVector3f& stored)
{
    SetLodFadeData(SceneDesc, CustomPrimitiveData, Scene, stored);
}

void FLiberaNativeRibbonPrimitive::SetViews(const FLiberaViewFilter& views)
{
    SetProxyViews<FLiberaRibbonSceneProxy>(SceneDesc, Placement, views);
}

float FLiberaNativeRibbonPrimitive::GetLastDrawnTime() const
{
    return LiberaNativeRenderPrimitives::LastDrawnTime(SceneData, CreatedTime);
}

bool FLiberaNativeRibbonPrimitive::Create(FLiberaEffectPlay& owner,
    UMaterialInterface* material, const FTransform& worldTransform,
    std::shared_ptr<std::atomic<bool>> exactMaterialFailure,
    TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe> gpuSurface,
    TSharedPtr<FLiberaCpuMetaballSurface, ESPMode::ThreadSafe> cpuSurface)
{
    check(IsInGameThread());
    auto* actor = owner.GetOwner();
    auto* world = actor ? actor->GetWorld() : nullptr;
    if (!actor || !world || !world->Scene || !material)
    {
        return false;
    }
    auto proxyDesc = FLiberaRibbonSceneProxyDesc{};
    proxyDesc.Scene = world->Scene;
    proxyDesc.World = world;
    proxyDesc.Owner = actor;
    proxyDesc.Component = &owner.Effect();
    proxyDesc.Material = material;
    LiberaNativeRenderPrimitives::SetSortKeys(proxyDesc, Placement);
    proxyDesc.CustomPrimitiveData = &CustomPrimitiveData;
    proxyDesc.FeatureLevel = world->Scene->GetFeatureLevel();
    proxyDesc.Mobility = EComponentMobility::Movable;
    proxyDesc.CastShadow = proxyDesc.bCastDynamicShadow = Placement.bCastShadows; // #647
    proxyDesc.bCastStaticShadow = false;
    proxyDesc.bIsVisible = true;
    proxyDesc.bRenderInMainPass = true;
    LiberaNativeRenderTargets::HideFromScenePasses(proxyDesc, Placement);
    Scene = world->Scene;
    CreatedTime = static_cast<float>(world->GetTimeSeconds());
    OwnerObject = &owner.Effect();
    MaterialObject.Reset(material);
    LiberaNativeRenderPrimitives::SetInitialSceneState(SceneDesc, SceneData,
        CustomPrimitiveData, owner.Effect(), *Scene, worldTransform, LocalBounds, WorldBounds, Placement);
    auto* proxy = new FLiberaRibbonSceneProxy(proxyDesc, *material,
        std::move(exactMaterialFailure), MoveTemp(gpuSurface), MoveTemp(cpuSurface));
    proxy->bTurned = owner.EffectToHostMatrix().RotDeterminant() > 0;
    proxy->bRenderTargetSlot = !Placement.Slot.IsNone();
    proxy->ViewToken = Placement.ViewToken;
    proxy->LodToken = Placement.LodToken;
    proxy->FadeToken = Placement.FadeToken;
    proxy->Views = Placement.Views;
    if (auto* editor = ILiberaEditorServices::Get()) proxy->MaterialWait = editor->WaitFor({material});
    SceneData.SceneProxy = proxy;
    Scene->AddPrimitive(&SceneDesc);
    bAdded = true;
    // #132: the batches the proxy gathers for a view are drawn into the slot.
    SlotHandle = LiberaNativeRenderTargets::Register(world, Placement, [proxy](const FSceneView& view, FLiberaRenderTargetMeshes& out)
    {
        proxy->SlotCapture.Gather(*proxy, view, out);
    });
    return true;
}

bool FLiberaNativeRibbonPrimitive::SetGeometry(TArray<FDynamicMeshVertex>& vertices,
    TArray<uint32>& indices, FRenderCommandFence& uploadFence, const FTransform& worldTransform)
{
    check(IsInGameThread());
    auto* proxy = static_cast<FLiberaRibbonSceneProxy*>(SceneDesc.GetSceneProxy());
    if (!bAdded || !Scene || !proxy || !uploadFence.IsFenceComplete())
    {
        return false;
    }
    const auto geometryBytes = uint64(vertices.Num()) * sizeof(FDynamicMeshVertex) +
        uint64(indices.Num()) * sizeof(uint32);
    auto bounds = FBox(ForceInit);
    for (const auto& vertex : vertices)
    {
        bounds += FVector(vertex.Position);
    }
    if (!bounds.IsValid)
    {
        bounds += FVector::ZeroVector;
    }
    LocalBounds = FBoxSphereBounds(bounds);
    SetTransform(worldTransform);
    SubmittedBytes += geometryBytes;
    ENQUEUE_RENDER_COMMAND(LiberaRibbonGeometry)(
        [proxy, &vertices, &indices](FRHICommandListImmediate&)
        {
            proxy->SetGeometry(vertices, indices);
        });
    uploadFence.BeginFence();
    return true;
}

bool FLiberaNativeRibbonPrimitive::SetSurface(const FLiberaCpuMetaballSurface::FVertices& vertices, FRenderCommandFence& uploadFence,
    const FTransform& worldTransform)
{
    check(IsInGameThread());
    auto* proxy = static_cast<FLiberaRibbonSceneProxy*>(SceneDesc.GetSceneProxy());
    if (!bAdded || !Scene || !proxy || !uploadFence.IsFenceComplete()) return false;
    SetTransform(worldTransform);
    SubmittedBytes += vertices.Bytes();
    ENQUEUE_RENDER_COMMAND(LiberaMetaballGeometry)([proxy, &vertices](FRHICommandListImmediate& commandList)
    {
        proxy->SetSurface(commandList, vertices);
    });
    uploadFence.BeginFence();
    return true;
}

void FLiberaNativeRibbonPrimitive::SetLocalBounds(const FBoxSphereBounds& bounds)
{
    LocalBounds = bounds;
}

void FLiberaNativeRibbonPrimitive::SetTransform(const FTransform& worldTransform)
{
    check(IsInGameThread());
    WorldTransform = worldTransform;
    SceneDesc.RenderMatrix = worldTransform.ToMatrixWithScale();
    SceneDesc.AttachmentRootPosition = worldTransform.GetLocation();
    WorldBounds = LocalBounds.TransformBy(worldTransform);
    LiberaNativeRenderPrimitives::ApplyPlacement(SceneDesc, Placement, OwnerObject.Get(), WorldBounds, LocalBounds,
        SceneDesc.RenderMatrix);
    SubmittedBytes = sizeof(FMatrix) + sizeof(FVector) + sizeof(FBoxSphereBounds) * 2;
    if (bAdded && Scene)
    {
        Scene->UpdatePrimitiveTransform(&SceneDesc);
    }
}

void FLiberaNativeRibbonPrimitive::MoveTo(const FTransform& worldTransform)
{
    if (!WorldTransform.Equals(worldTransform, 0)) SetTransform(worldTransform);
}

void FLiberaNativeRibbonPrimitive::RefreshBounds()
{
    check(IsInGameThread());
    if (!bAdded || !Scene || !Placement.ChangesBounds()) return;
    const auto bounds = Placement.Resolve(OwnerObject.Get(), WorldBounds);
    if (bounds.Origin.Equals(SceneDesc.Bounds.Origin, 0.01) && bounds.BoxExtent.Equals(SceneDesc.Bounds.BoxExtent, 0.01)) return;
    SceneDesc.Bounds = bounds;
    SceneDesc.LocalBounds = bounds.TransformBy(SceneDesc.RenderMatrix.Inverse());
    Scene->UpdatePrimitiveTransform(&SceneDesc);
}

bool FLiberaNativeRibbonPrimitive::GetSortInfo(FLiberaPrimitiveSortInfo& info) const
{
    return bAdded && LiberaNativeRenderPrimitives::SortInfo(SceneDesc, WorldBounds, info);
}

void FLiberaNativeRibbonPrimitive::SetVisible(bool visible)
{
    check(IsInGameThread());
    if (auto* proxy = static_cast<FLiberaRibbonSceneProxy*>(SceneDesc.GetSceneProxy()))
    {
        proxy->SetOwnerVisible(visible);
    }
}

void FLiberaNativeRibbonPrimitive::Remove()
{
    check(IsInGameThread());
    if (bAdded && Scene)
    {
        SlotHandle.Reset();
        Scene->RemovePrimitive(&SceneDesc);
        Scene->ReleasePrimitive(&SceneDesc);
        bAdded = false;
        bRemovalPending = true;
        RemovalFence.BeginFence();
    }
}

FLiberaNativeRibbonPrimitive::~FLiberaNativeRibbonPrimitive()
{
    check(IsInGameThread());
    Remove();
    if (bRemovalPending)
    {
        RemovalFence.Wait();
    }
    // FScene owns the proxy until its deferred primitive-scene update deletes it.
}
