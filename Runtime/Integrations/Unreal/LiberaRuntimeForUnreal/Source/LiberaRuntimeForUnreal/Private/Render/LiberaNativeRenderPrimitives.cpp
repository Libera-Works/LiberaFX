#include "LiberaNativeRenderPrimitives.h"
#include "PrimitiveSceneInfo.h"
#include "LiberaNativeRenderTargets.h"
#include "LiberaRenderTargetRegistry.h"
#include "LiberaProceduralGeometry.h"
#include "LiberaGpuMetaballSurface.h"
#include "Render/LiberaRenderViewTokens.h"
#include "LiberaDrawViews.h"
#include "LiberaMaterialLodFade.h"

#include "LiberaSpawnableComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "InstanceDataSceneProxy.h"
#include "InstancedStaticMeshSceneProxyDesc.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MaterialShared.h"
#include "Misc/EngineVersionComparison.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveSceneProxyDesc.h"
#include "RenderCommandFence.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "StaticMeshSceneProxy.h"
#include "StaticMeshSceneProxyDesc.h"
#include <utility>

// #249 / #285: whether a view draws the primitive's variant: the copy built for it while the draw is split per view, else
// the copy built with its LOD Fade.
static bool DrawsVariant(const FSceneView& view, const FLiberaViewFilter& views, FPrimitiveComponentId fadeToken)
{
    return views.IsSplit() ? views.Shows(LiberaDrawViews::Key(view)) : LiberaRenderViews::Draws(view, fadeToken);
}

template <typename TProxy>
static void SetProxyViews(FPrimitiveSceneDesc& scene, FLiberaDrawPlacement& placement, const FLiberaViewFilter& views)
{
    check(IsInGameThread());
    if (placement.Views == views) return;
    placement.Views = views;
    if (auto* proxy = static_cast<TProxy*>(scene.GetSceneProxy()))
    {
        ENQUEUE_RENDER_COMMAND(LiberaPrimitiveViews)([proxy, views](FRHICommandListImmediate&) { proxy->Views = views; });
    }
}

// #285: the value's lanes of the primitive's Custom Primitive Data; kept for a proxy made later.
static void SetLodFadeData(FPrimitiveSceneDesc& scene, FCustomPrimitiveData& data, FSceneInterface* target, const FVector3f& stored)
{
    check(IsInGameThread());
    using namespace LiberaMaterialLodFade;
    if (data.Data.IsEmpty() && stored.IsZero()) return; // never faded: zero is what the material reads already
    if (data.Data.Num() < kLbFirstLane + kLbLanes) data.Data.SetNumZeroed(kLbFirstLane + kLbLanes);
    auto changed = false;
    for (auto lane = 0; lane < kLbLanes; ++lane)
    {
        auto& value = data.Data[kLbFirstLane + lane];
        changed |= value != stored[lane];
        value = stored[lane];
    }
    if (changed && target && scene.GetSceneProxy()) target->UpdateCustomPrimitiveData(&scene, data);
}

class FLiberaMutableInstanceDataSceneProxy final : public FInstanceDataSceneProxy
{
public:
    explicit FLiberaMutableInstanceDataSceneProxy(FInstanceSceneDataBuffers&& buffers, int32 stride = 4)
        : FInstanceDataSceneProxy(MoveTemp(buffers)), CustomStride(stride)
    {
    }

    int32 GetAllocatedInstanceCapacity() const
    {
        return AllocatedInstanceCapacity.load(std::memory_order_relaxed);
    }

    void UpdateData(TArray<FRenderTransform>& transforms, TArray<float>& customData,
        const FTransform& primitiveTransform)
    {
        ENQUEUE_RENDER_COMMAND(LiberaInstanceDataUpdate)(
            [this, &transforms, &customData, primitiveTransform](FRHICommandListImmediate&)
            {
                WriteData(transforms, customData, primitiveTransform);
            });
    }

    void InitializeData(TArray<FRenderTransform>& transforms, TArray<float>& customData,
        const FTransform& primitiveTransform)
    {
        WriteData(transforms, customData, primitiveTransform);
    }

private:
    void WriteData(TArray<FRenderTransform>& transforms, TArray<float>& customData,
        const FTransform& primitiveTransform)
    {
        auto& buffers = InstanceSceneDataBuffers;
        auto writerTag = FInstanceSceneDataBuffers::FAccessTag(PointerHash(this));
        auto view = buffers.BeginWriteAccess(writerTag);
        buffers.SetPrimitiveLocalToWorld(primitiveTransform.ToMatrixWithScale(), writerTag);
        for (auto& transform : transforms)
        {
            transform = buffers.ComputeInstanceToPrimitiveRelative(
                transform.ToMatrix44f(), writerTag);
        }
        view.InstanceToPrimitiveRelative.Reset();
        view.InstanceToPrimitiveRelative.Append(transforms);
        view.PrevInstanceToPrimitiveRelative.Reset();
        view.InstanceCustomData.Reset();
        view.InstanceCustomData.Append(customData);
        view.NumCustomDataFloats = CustomStride;
        view.Flags.bHasPerInstanceCustomData = true;
        AllocatedInstanceCapacity.store(FMath::Min(
            view.InstanceToPrimitiveRelative.Max(), view.InstanceCustomData.Max() / CustomStride),
            std::memory_order_relaxed);
        buffers.EndWriteAccess(writerTag);
    }

    int32 CustomStride = 4;
    std::atomic<int32> AllocatedInstanceCapacity = 0;
};

class FLiberaInstancedStaticMeshSceneProxy final : public FInstancedStaticMeshSceneProxy
{
public:
    FLiberaInstancedStaticMeshSceneProxy(const FInstancedStaticMeshSceneProxyDesc& description,
        ERHIFeatureLevel::Type featureLevel)
        : FInstancedStaticMeshSceneProxy(description, featureLevel)
    {
    }

    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* view) const override
    {
        auto relevance = FInstancedStaticMeshSceneProxy::GetViewRelevance(view);
        if (!bOwnerVisible.load(std::memory_order_relaxed) || !LiberaRenderViews::Draws(*view, ViewToken) ||
            !LiberaRenderViews::Draws(*view, LodToken) || !DrawsVariant(*view, Views, FadeToken))
        {
            relevance.bDrawRelevance = false;
            relevance.bShadowRelevance = false;
        }
        return relevance;
    }

    void SetOwnerVisible(bool visible)
    {
        bOwnerVisible.store(visible, std::memory_order_relaxed);
    }

    // #128: the scope's Render View token, set before the proxy is added.
    FPrimitiveComponentId ViewToken;
    // #146/#185: the renderer's quality / LOD token (LiberaLodViews.h), set before the proxy is added.
    FPrimitiveComponentId LodToken;
    FPrimitiveComponentId FadeToken; // #249
    FLiberaViewFilter Views; // #285, render thread once the proxy is added

private:
    std::atomic<bool> bOwnerVisible = true;
};

class FLiberaStaticMeshSceneProxy final : public FStaticMeshSceneProxy
{
public:
    explicit FLiberaStaticMeshSceneProxy(const FStaticMeshSceneProxyDesc& description)
        : FStaticMeshSceneProxy(description, false)
    {
    }

    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* view) const override
    {
        auto relevance = FStaticMeshSceneProxy::GetViewRelevance(view);
        if (!bOwnerVisible.load(std::memory_order_relaxed) || !LiberaRenderViews::Draws(*view, ViewToken) ||
            !LiberaRenderViews::Draws(*view, LodToken) || !DrawsVariant(*view, Views, FadeToken))
        {
            relevance.bDrawRelevance = false;
            relevance.bShadowRelevance = false;
        }
        return relevance;
    }

    void SetOwnerVisible(bool visible)
    {
        bOwnerVisible.store(visible, std::memory_order_relaxed);
    }

    FPrimitiveComponentId ViewToken;
    FPrimitiveComponentId LodToken; // #146/#185
    FPrimitiveComponentId FadeToken; // #249
    FLiberaViewFilter Views; // #285, render thread once the proxy is added

private:
    std::atomic<bool> bOwnerVisible = true;
};

class FLiberaRibbonSceneProxy final : public FPrimitiveSceneProxy
{
public:
    FLiberaRibbonSceneProxy(const FPrimitiveSceneProxyDesc& description,
        UMaterialInterface& material, TSharedPtr<FLiberaProceduralGeometry, ESPMode::ThreadSafe> proceduralGeometry,
        std::shared_ptr<std::atomic<bool>> exactMaterialFailure,
        TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe> gpuSurface = nullptr)
        : FPrimitiveSceneProxy(description), ProceduralGeometry(MoveTemp(proceduralGeometry)),
          ExactMaterialFailure(std::move(exactMaterialFailure)), GpuSurface(MoveTemp(gpuSurface))
    {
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
            if (ProceduralGeometry)
            {
                ProceduralGeometry->Draw(*this, MaterialProxy, viewIndex, collector);
            }
            else if (GpuSurface)
            {
                GpuSurface->Draw(*this, MaterialProxy, viewIndex, collector);
            }
            else if (!Vertices.IsEmpty())
            {
                auto builder = FDynamicMeshBuilder(views[viewIndex]->GetFeatureLevel(), kLbRibbonTexCoords);
                builder.ReserveVertices(Vertices.Num());
                builder.AddVertices(Vertices);
                builder.AddTriangles(Indices);
                builder.GetMesh(GetLocalToWorld(), MaterialProxy, SDPG_World, true, false,
                    viewIndex, collector);
            }
            if (bRenderTargetSlot) SlotCapture.End(*views[viewIndex], collector, viewIndex, begun);
        }
    }

    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* view) const override
    {
        auto relevance = FPrimitiveViewRelevance{};
        relevance.bDrawRelevance = IsShown(view) && bOwnerVisible.load(std::memory_order_relaxed) &&
            LiberaRenderViews::Draws(*view, ViewToken) && LiberaRenderViews::Draws(*view, LodToken) &&
            DrawsVariant(*view, Views, FadeToken); // #249 the view's own LOD Fade variant, #285 or its own copy
        relevance.bDynamicRelevance = true;
        relevance.bRenderInMainPass = ShouldRenderInMainPass();
        relevance.bShadowRelevance = false;
        MaterialRelevance.SetPrimitiveViewRelevance(relevance);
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

    void SetGeometry(TArray<FDynamicMeshVertex>& vertices, TArray<uint32>& indices)
    {
        Swap(Vertices, vertices);
        Swap(Indices, indices);
    }

    // #132: set before the proxy is added when it draws into a render target slot.
    bool bRenderTargetSlot = false;
    // #128: the scope's Render View token, set before the proxy is added.
    FPrimitiveComponentId ViewToken;
    // #146/#185: the renderer's quality / LOD token (LiberaLodViews.h), set before the proxy is added.
    FPrimitiveComponentId LodToken;
    FPrimitiveComponentId FadeToken; // #249
    FLiberaViewFilter Views; // #285, render thread once the proxy is added
    mutable FLiberaRenderTargetCapture SlotCapture;

private:
    TArray<FDynamicMeshVertex> Vertices;
    TArray<uint32> Indices;
    const FMaterialRenderProxy* MaterialProxy = nullptr;
    FMaterialRelevance MaterialRelevance;
    std::atomic<bool> bOwnerVisible = true;
    TSharedPtr<FLiberaProceduralGeometry, ESPMode::ThreadSafe> ProceduralGeometry;
    std::shared_ptr<std::atomic<bool>> ExactMaterialFailure;
    TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe> GpuSurface;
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

namespace LiberaNativeRenderPrimitives
{
// #135: the renderer stamps a primitive it draws in a view with the view family's world time: the scene info's
// LastRenderTime for every view where it passed frustum and occlusion culling, the component data's on-screen time
// only where its occlusion state was definite (not in one-off scene captures).
float LastDrawnTime(const FPrimitiveSceneInfoData& data)
{
    const auto time = data.GetLastRenderTimeOnScreen();
    const auto* info = data.SceneProxy ? data.SceneProxy->GetPrimitiveSceneInfo() : nullptr;
    return info ? FMath::Max(time, info->LastRenderTime) : time;
}

// The scene bounds of a primitive (#130, #133): the measured ones, or the placement's (anchored and padded).
void ApplyPlacement(FPrimitiveSceneDesc& sceneDesc, const FLiberaDrawPlacement& placement, const UObject* owner,
    const FBoxSphereBounds& measuredWorld, const FBoxSphereBounds& measuredLocal, const FMatrix& renderMatrix)
{
    if (!placement.ChangesBounds())
    {
        sceneDesc.LocalBounds = measuredLocal;
        sceneDesc.Bounds = measuredWorld;
        return;
    }
    sceneDesc.Bounds = placement.Resolve(owner, measuredWorld);
    sceneDesc.LocalBounds = sceneDesc.Bounds.TransformBy(renderMatrix.Inverse());
}

void SetSortKeys(FPrimitiveSceneProxyDesc& proxyDesc, const FLiberaDrawPlacement& placement)
{
    proxyDesc.TranslucencySortPriority = placement.SortPriority();
    proxyDesc.TranslucencySortDistanceOffset = placement.SortDistanceOffset();
}

bool SortInfo(const FPrimitiveSceneDesc& sceneDesc, const FBoxSphereBounds& measured, FLiberaPrimitiveSortInfo& info)
{
    const auto* proxy = sceneDesc.GetSceneProxy();
    info.SceneBounds = sceneDesc.Bounds;
    info.MeasuredBounds = measured;
    info.bHasProxy = proxy != nullptr;
    info.SortPriority = proxy ? proxy->GetTranslucencySortPriority() : 0;
    info.SortDistanceOffset = proxy ? proxy->GetTranslucencySortDistanceOffset() : 0;
    return info.bHasProxy;
}

void SetInitialSceneState(FPrimitiveSceneDesc& sceneDesc, FPrimitiveSceneInfoData& sceneData,
    FCustomPrimitiveData& customPrimitiveData, UObject& ownerObject, FSceneInterface& scene,
    const FTransform& worldTransform, const FBoxSphereBounds& localBounds,
    FBoxSphereBounds& worldBounds, const FLiberaDrawPlacement& placement)
{
    sceneDesc.PrimitiveSceneData = &sceneData;
    sceneDesc.PrimitiveUObject = &ownerObject;
    sceneDesc.Mobility = EComponentMobility::Movable;
    sceneDesc.RenderMatrix = worldTransform.ToMatrixWithScale();
    sceneDesc.AttachmentRootPosition = worldTransform.GetLocation();
    worldBounds = localBounds.TransformBy(worldTransform);
    ApplyPlacement(sceneDesc, placement, &ownerObject, worldBounds, localBounds, sceneDesc.RenderMatrix);
    static_cast<void>(customPrimitiveData);
    static_cast<void>(scene);
}
}

struct FLiberaNativeInstancedMeshPrimitive::FImpl
{
    int32 CustomStride = 4;
    int32 ExtraStride = 0;
    struct FUploadBuffer
    {
        TArray<FRenderTransform> Transforms;
        TArray<float> CustomData;
        // Keep the referenced arrays stable until their queued render-thread copy has finished.
        FRenderCommandFence Fence;
    };

    FPrimitiveSceneDesc SceneDesc;
    FPrimitiveSceneInfoData SceneData;
    FCustomPrimitiveData CustomPrimitiveData;
    FSceneInterface* Scene = nullptr;
    FRenderCommandFence RemovalFence;
    TStrongObjectPtr<UObject> OwnerObject;
    TStrongObjectPtr<UStaticMesh> Mesh;
    TArray<TStrongObjectPtr<UMaterialInterface>> Materials;
    TSharedPtr<FLiberaMutableInstanceDataSceneProxy, ESPMode::ThreadSafe> InstanceDataProxy;
    FUploadBuffer UploadBuffers[2];
    int32 NextUploadBuffer = 0;
    FBoxSphereBounds MeshBounds;
    // #132: the slot entry of a primitive under a Render Texture target (removed before the primitive).
    TUniquePtr<FLiberaRenderTargetHandle> SlotHandle;
    bool bAdded = false;
    bool bRemovalPending = false;
};

bool FLiberaNativeInstancedMeshPrimitive::Create(ULiberaSpawnableComponent& owner, UStaticMesh* mesh,
    TArrayView<TObjectPtr<UMaterialInterface>> materials, const FTransform& primitiveTransform)
{
    auto transforms = TArray<FTransform>{};
    auto customData = TArray<FLinearColor>{};
    return CreateWithInstances(owner, mesh, materials, transforms, customData,
        primitiveTransform);
}

namespace
{
TArray<FMatrix> LiberaMatrices(TConstArrayView<FTransform> transforms)
{
    auto matrices = TArray<FMatrix>{};
    matrices.Reserve(transforms.Num());
    for (const auto& transform : transforms) matrices.Add(transform.ToMatrixWithScale());
    return matrices;
}
}

bool FLiberaNativeInstancedMeshPrimitive::CreateWithInstances(ULiberaSpawnableComponent& owner,
    UStaticMesh* mesh, TArrayView<TObjectPtr<UMaterialInterface>> materials,
    TConstArrayView<FTransform> worldTransforms, TConstArrayView<FLinearColor> customData,
    const FTransform& primitiveTransform, TConstArrayView<LiberaParticleMaterialValues> particleValues,
    TConstArrayView<float> extraCustom, int32 extraStride)
{
    return CreateWithMatrices(owner, mesh, materials, LiberaMatrices(worldTransforms), customData, primitiveTransform,
        particleValues, extraCustom, extraStride);
}

bool FLiberaNativeInstancedMeshPrimitive::CreateWithMatrices(ULiberaSpawnableComponent& owner,
    UStaticMesh* mesh, TArrayView<TObjectPtr<UMaterialInterface>> materials,
    TConstArrayView<FMatrix> worldTransforms, TConstArrayView<FLinearColor> customData,
    const FTransform& primitiveTransform, TConstArrayView<LiberaParticleMaterialValues> particleValues,
    TConstArrayView<float> extraCustom, int32 extraStride)
{
    check(IsInGameThread());
    auto* actor = owner.GetOwner();
    auto* world = actor ? actor->GetWorld() : nullptr;
    if (!actor || !world || !world->Scene || !mesh || !mesh->GetRenderData() ||
        materials.IsEmpty() || worldTransforms.Num() != customData.Num() ||
        (!particleValues.IsEmpty() && particleValues.Num() != worldTransforms.Num()) ||
        extraStride < 0 || extraStride > 64 || extraCustom.Num() != worldTransforms.Num() * extraStride)
    {
        return false;
    }
    if (!mesh->GetRenderData()->IsInitialized())
    {
        mesh->InitResources();
    }
    Impl = MakeUnique<FImpl>();
    auto& impl = *Impl;
    impl.ExtraStride = extraStride;
    impl.CustomStride = 4 + extraStride + (particleValues.IsEmpty() ? 0 : 1);
    impl.Scene = world->Scene;
    impl.OwnerObject.Reset(&owner);
    impl.Mesh.Reset(mesh);
    impl.MeshBounds = mesh->GetBounds();
    for (const auto& material : materials)
    {
        if (!material.Get())
        {
            return false;
        }
        impl.Materials.Emplace(material.Get());
    }

    auto instanceBuffers = FInstanceSceneDataBuffers{};
    auto writerTag = FInstanceSceneDataBuffers::FAccessTag(PointerHash(&instanceBuffers));
    auto view = instanceBuffers.BeginWriteAccess(writerTag);
    instanceBuffers.SetPrimitiveLocalToWorld(primitiveTransform.ToMatrixWithScale(), writerTag);
    view.InstanceLocalBounds.Add(FRenderBounds(impl.MeshBounds));
    view.NumCustomDataFloats = impl.CustomStride;
    view.Flags.bHasPerInstanceCustomData = true;
    instanceBuffers.EndWriteAccess(writerTag);
    impl.InstanceDataProxy = MakeShared<FLiberaMutableInstanceDataSceneProxy, ESPMode::ThreadSafe>(
        MoveTemp(instanceBuffers), impl.CustomStride);

    auto initialTransforms = TArray<FRenderTransform>{};
    auto initialCustomData = TArray<float>{};
    auto localBounds = FBox(ForceInit);
    initialTransforms.Reserve(worldTransforms.Num());
    initialCustomData.Reserve(worldTransforms.Num() * impl.CustomStride);
    const auto primitiveInverse = primitiveTransform.ToMatrixWithScale().Inverse();
    for (auto index = 0; index < worldTransforms.Num(); ++index)
    {
        const auto localTransform = worldTransforms[index] * primitiveInverse;
        initialTransforms.Emplace(FMatrix44f(localTransform));
        localBounds += impl.MeshBounds.TransformBy(localTransform).GetBox();
        const auto& color = customData[index];
        initialCustomData.Add(static_cast<float>(color.R));
        initialCustomData.Add(static_cast<float>(color.G));
        initialCustomData.Add(static_cast<float>(color.B));
        initialCustomData.Add(static_cast<float>(color.A));
        if (extraStride) initialCustomData.Append(extraCustom.GetData() + index * extraStride, extraStride);
        if (!particleValues.IsEmpty())
        {
            initialCustomData.Add(static_cast<float>(index));
        }
    }
    if (!localBounds.IsValid)
    {
        localBounds = impl.MeshBounds.GetBox();
    }
    const auto localBoxBounds = FBoxSphereBounds(localBounds);
    impl.InstanceDataProxy->InitializeData(initialTransforms, initialCustomData,
        primitiveTransform);

    impl.SceneDesc.PrimitiveSceneData = &impl.SceneData;
    impl.SceneDesc.PrimitiveUObject = &owner;
    impl.SceneDesc.Mobility = EComponentMobility::Movable;
    impl.SceneDesc.RenderMatrix = primitiveTransform.ToMatrixWithScale();
    impl.SceneDesc.AttachmentRootPosition = primitiveTransform.GetLocation();
    WorldBounds = localBoxBounds.TransformBy(primitiveTransform);
    LiberaNativeRenderPrimitives::ApplyPlacement(impl.SceneDesc, Placement, &owner, WorldBounds, localBoxBounds,
        impl.SceneDesc.RenderMatrix);

    auto materialOverrides = TArray<TObjectPtr<UMaterialInterface>>{};
    materialOverrides.Reserve(impl.Materials.Num());
    for (const auto& material : impl.Materials)
    {
        materialOverrides.Add(material.Get());
    }
    auto proxyDesc = FInstancedStaticMeshSceneProxyDesc{};
    proxyDesc.StaticMesh = mesh;
    proxyDesc.OverrideMaterials = MakeArrayView(materialOverrides);
    proxyDesc.InstanceDataSceneProxy = impl.InstanceDataProxy;
    proxyDesc.Scene = world->Scene;
    proxyDesc.World = world;
    proxyDesc.Owner = actor;
    proxyDesc.Component = &owner;
    proxyDesc.CustomPrimitiveData = &impl.CustomPrimitiveData;
    proxyDesc.FeatureLevel = world->Scene->GetFeatureLevel();
    proxyDesc.Mobility = EComponentMobility::Movable;
    proxyDesc.CastShadow = false;
    proxyDesc.bCastDynamicShadow = false;
    proxyDesc.bCastStaticShadow = false;
    proxyDesc.bIsVisible = true;
    proxyDesc.bRenderInMainPass = true;
    proxyDesc.bIsInstancedStaticMesh = true;
    LiberaNativeRenderPrimitives::SetSortKeys(proxyDesc, Placement);
    LiberaNativeRenderTargets::HideFromScenePasses(proxyDesc, Placement);
    auto* instancedProxy = new FLiberaInstancedStaticMeshSceneProxy(proxyDesc, world->Scene->GetFeatureLevel());
    instancedProxy->ViewToken = Placement.ViewToken;
    instancedProxy->LodToken = Placement.LodToken;
    instancedProxy->FadeToken = Placement.FadeToken;
    instancedProxy->Views = Placement.Views;
    impl.SceneData.SceneProxy = instancedProxy;
    impl.Scene->AddPrimitive(&impl.SceneDesc);
    impl.bAdded = true;
    impl.SlotHandle = LiberaNativeRenderTargets::RegisterStatic(world, Placement, impl.SceneData.SceneProxy);
    LiveInstanceCount = worldTransforms.Num();
    SubmittedBytes = uint64(LiveInstanceCount) *
        (sizeof(FRenderTransform) + sizeof(float) * impl.CustomStride) + sizeof(FTransform) +
        sizeof(FBoxSphereBounds) * 2;
    return true;
}

bool FLiberaNativeInstancedMeshPrimitive::Update(TConstArrayView<FTransform> worldTransforms,
    TConstArrayView<FLinearColor> customData, const FTransform& primitiveTransform,
    TConstArrayView<LiberaParticleMaterialValues> particleValues, TConstArrayView<float> extraCustom)
{
    return UpdateMatrices(LiberaMatrices(worldTransforms), customData, primitiveTransform, particleValues, extraCustom);
}

bool FLiberaNativeInstancedMeshPrimitive::UpdateMatrices(TConstArrayView<FMatrix> worldTransforms,
    TConstArrayView<FLinearColor> customData, const FTransform& primitiveTransform,
    TConstArrayView<LiberaParticleMaterialValues> particleValues, TConstArrayView<float> extraCustom)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_InstancedMesh_UpdateMatrices);
    check(IsInGameThread());
    if (!Impl || worldTransforms.Num() != customData.Num() ||
        (!particleValues.IsEmpty() && particleValues.Num() != worldTransforms.Num()) ||
        extraCustom.Num() != worldTransforms.Num() * Impl->ExtraStride ||
        (!worldTransforms.IsEmpty() && Impl->CustomStride != 4 + Impl->ExtraStride + (particleValues.IsEmpty() ? 0 : 1)) ||
        !Impl->InstanceDataProxy.IsValid() || !Impl->bAdded)
    {
        return false;
    }

    auto& upload = Impl->UploadBuffers[Impl->NextUploadBuffer];
    if (!upload.Fence.IsFenceComplete())
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_InstancedMesh_WaitUpload);
        upload.Fence.Wait();
    }
    upload.Transforms.Reset();
    upload.CustomData.Reset();
    upload.Transforms.Reserve(worldTransforms.Num());
    upload.CustomData.Reserve(worldTransforms.Num() * Impl->CustomStride);
    auto localBounds = FBox(ForceInit);
    const auto primitiveInverse = primitiveTransform.ToMatrixWithScale().Inverse();
    for (auto index = 0; index < worldTransforms.Num(); ++index)
    {
        const auto localTransform = worldTransforms[index] * primitiveInverse;
        upload.Transforms.Emplace(FMatrix44f(localTransform));
        localBounds += Impl->MeshBounds.TransformBy(localTransform).GetBox();
        const auto& color = customData[index];
        upload.CustomData.Add(static_cast<float>(color.R));
        upload.CustomData.Add(static_cast<float>(color.G));
        upload.CustomData.Add(static_cast<float>(color.B));
        upload.CustomData.Add(static_cast<float>(color.A));
        if (Impl->ExtraStride) upload.CustomData.Append(extraCustom.GetData() + index * Impl->ExtraStride, Impl->ExtraStride);
        if (!particleValues.IsEmpty())
        {
            upload.CustomData.Add(static_cast<float>(index));
        }
    }
    if (!localBounds.IsValid)
    {
        localBounds += FVector::ZeroVector;
    }
    const auto localBoxBounds = FBoxSphereBounds(localBounds);
    WorldBounds = localBoxBounds.TransformBy(primitiveTransform);
    Impl->SceneDesc.RenderMatrix = primitiveTransform.ToMatrixWithScale();
    Impl->SceneDesc.AttachmentRootPosition = primitiveTransform.GetLocation();
    LiberaNativeRenderPrimitives::ApplyPlacement(Impl->SceneDesc, Placement, Impl->OwnerObject.Get(), WorldBounds,
        localBoxBounds, Impl->SceneDesc.RenderMatrix);
    Impl->InstanceDataProxy->UpdateData(upload.Transforms, upload.CustomData, primitiveTransform);
    upload.Fence.BeginFence();
    Impl->NextUploadBuffer = (Impl->NextUploadBuffer + 1) % UE_ARRAY_COUNT(Impl->UploadBuffers);
    Impl->Scene->UpdatePrimitiveInstances(&Impl->SceneDesc);
    Impl->Scene->UpdatePrimitiveTransform(&Impl->SceneDesc);
    LiveInstanceCount = worldTransforms.Num();
    SubmittedBytes = uint64(LiveInstanceCount) *
        (sizeof(FRenderTransform) + sizeof(float) * Impl->CustomStride) + sizeof(FTransform) +
        sizeof(FBoxSphereBounds) * 2;
    return true;
}

bool FLiberaNativeInstancedMeshPrimitive::CreateForCompute(ULiberaSpawnableComponent& owner, UStaticMesh* mesh,
    TArrayView<TObjectPtr<UMaterialInterface>> materials, int32 capacity, int32 extraStride)
{
    check(IsInGameThread());
    if (capacity <= 0 || extraStride < 0 || extraStride > 64) return false;
    // Zero-scale instances at the origin until the first GPU write hides or places them.
    auto transforms = TArray<FTransform>{};
    transforms.Init(FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector), capacity);
    auto colors = TArray<FLinearColor>{};
    colors.Init(FLinearColor::Transparent, capacity);
    auto extra = TArray<float>{};
    extra.SetNumZeroed(capacity * extraStride);
    if (!CreateWithInstances(owner, mesh, materials, transforms, colors, FTransform::Identity, {}, extra, extraStride)) return false;
    // Without authored bounds (#133) they cover the world; a Fixed box replaces them.
    const auto world = SceneWideBounds();
    WorldBounds = world;
    LiberaNativeRenderPrimitives::ApplyPlacement(Impl->SceneDesc, Placement, Impl->OwnerObject.Get(), world, world,
        Impl->SceneDesc.RenderMatrix);
    Impl->Scene->UpdatePrimitiveTransform(&Impl->SceneDesc);
    return true;
}

void FLiberaNativeInstancedMeshPrimitive::RefreshBounds()
{
    check(IsInGameThread());
    if (!Impl || !Impl->bAdded || !Impl->Scene || !Placement.ChangesBounds()) return;
    const auto bounds = Placement.Resolve(Impl->OwnerObject.Get(), WorldBounds);
    if (bounds.Origin.Equals(Impl->SceneDesc.Bounds.Origin, 0.01) &&
        bounds.BoxExtent.Equals(Impl->SceneDesc.Bounds.BoxExtent, 0.01)) return;
    Impl->SceneDesc.Bounds = bounds;
    Impl->SceneDesc.LocalBounds = bounds.TransformBy(Impl->SceneDesc.RenderMatrix.Inverse());
    Impl->Scene->UpdatePrimitiveTransform(&Impl->SceneDesc);
}

FBoxSphereBounds FLiberaNativeInstancedMeshPrimitive::SceneWideBounds()
{
    return FBoxSphereBounds(FVector::ZeroVector, FVector(HALF_WORLD_MAX), HALF_WORLD_MAX * UE_SQRT_3);
}

void FLiberaNativeInstancedMeshPrimitive::SetComputeBounds(const FBoxSphereBounds& world)
{
    check(IsInGameThread());
    if (!Impl || !Impl->bAdded || !Impl->Scene) return;
    WorldBounds = world;
    const auto previousOrigin = Impl->SceneDesc.Bounds.Origin;
    const auto previousExtent = Impl->SceneDesc.Bounds.BoxExtent;
    LiberaNativeRenderPrimitives::ApplyPlacement(Impl->SceneDesc, Placement, Impl->OwnerObject.Get(), world,
        world.TransformBy(Impl->SceneDesc.RenderMatrix.Inverse()), Impl->SceneDesc.RenderMatrix);
    if (Impl->SceneDesc.Bounds.Origin.Equals(previousOrigin, 0.01) && Impl->SceneDesc.Bounds.BoxExtent.Equals(previousExtent, 0.01))
        return;
    Impl->Scene->UpdatePrimitiveTransform(&Impl->SceneDesc);
}

bool FLiberaNativeInstancedMeshPrimitive::GetSortInfo(FLiberaPrimitiveSortInfo& info) const
{
    return Impl && Impl->bAdded && LiberaNativeRenderPrimitives::SortInfo(Impl->SceneDesc, WorldBounds, info);
}

FSceneInterface* FLiberaNativeInstancedMeshPrimitive::GetScene() const
{
    return Impl && Impl->bAdded ? Impl->Scene : nullptr;
}

FPrimitiveSceneDesc* FLiberaNativeInstancedMeshPrimitive::GetSceneDesc() const
{
    return Impl && Impl->bAdded ? &Impl->SceneDesc : nullptr;
}

int32 FLiberaNativeInstancedMeshPrimitive::GetCustomDataFloats() const
{
    return Impl ? Impl->CustomStride : 0;
}

bool FLiberaNativeInstancedMeshPrimitive::HasSceneProxy() const
{
    return Impl && Impl->SceneDesc.GetSceneProxy() != nullptr;
}

float FLiberaNativeInstancedMeshPrimitive::GetLastDrawnTime() const
{
    return Impl ? LiberaNativeRenderPrimitives::LastDrawnTime(Impl->SceneData) : -1000.0f;
}

int32 FLiberaNativeInstancedMeshPrimitive::GetAllocatedInstanceCapacity() const
{
    if (!Impl || !Impl->InstanceDataProxy.IsValid())
    {
        return 0;
    }
    const auto* mutableProxy = static_cast<const FLiberaMutableInstanceDataSceneProxy*>(
        Impl->InstanceDataProxy.Get());
    return mutableProxy->GetAllocatedInstanceCapacity();
}

void FLiberaNativeInstancedMeshPrimitive::SetVisible(bool visible)
{
    check(IsInGameThread());
    if (Impl)
    {
        if (auto* proxy = static_cast<FLiberaInstancedStaticMeshSceneProxy*>(Impl->SceneDesc.GetSceneProxy()))
        {
            proxy->SetOwnerVisible(visible);
        }
    }
}

void FLiberaNativeInstancedMeshPrimitive::Remove()
{
    check(IsInGameThread());
    if (Impl && Impl->bAdded && Impl->Scene)
    {
        Impl->SlotHandle.Reset();
        Impl->Scene->RemovePrimitive(&Impl->SceneDesc);
        Impl->Scene->ReleasePrimitive(&Impl->SceneDesc);
        Impl->bAdded = false;
        Impl->bRemovalPending = true;
        Impl->RemovalFence.BeginFence();
        LiveInstanceCount = 0;
    }
}

FLiberaNativeInstancedMeshPrimitive::FLiberaNativeInstancedMeshPrimitive() = default;

FLiberaNativeInstancedMeshPrimitive::~FLiberaNativeInstancedMeshPrimitive()
{
    check(IsInGameThread());
    Remove();
    if (Impl && Impl->bRemovalPending)
    {
        Impl->RemovalFence.Wait();
    }
}

bool FLiberaNativeMeshPrimitive::Create(ULiberaSpawnableComponent& owner, UStaticMesh* mesh,
    TArrayView<TObjectPtr<UMaterialInterface>> materials, const FTransform& worldTransform,
    int32 translucentSortPriority, FGuid drawId, FGuid containerId, int64 instanceId)
{
    check(IsInGameThread());
    auto* actor = owner.GetOwner();
    auto* world = actor ? actor->GetWorld() : nullptr;
    if (!actor || !world || !world->Scene || !mesh || !mesh->GetRenderData())
    {
        return false;
    }
    if (!mesh->GetRenderData()->IsInitialized())
    {
        mesh->InitResources();
    }

    auto proxyDesc = FStaticMeshSceneProxyDesc{};
    proxyDesc.StaticMesh = mesh;
    proxyDesc.OverrideMaterials = materials;
    proxyDesc.Scene = world->Scene;
    proxyDesc.World = world;
    proxyDesc.Owner = actor;
    proxyDesc.Component = &owner;
    proxyDesc.CustomPrimitiveData = &CustomPrimitiveData;
    proxyDesc.FeatureLevel = world->Scene->GetFeatureLevel();
    proxyDesc.Mobility = EComponentMobility::Movable;
    proxyDesc.CastShadow = false;
    proxyDesc.bCastDynamicShadow = false;
    proxyDesc.bCastStaticShadow = false;
    proxyDesc.bIsVisible = true;
    proxyDesc.bRenderInMainPass = true;
    LiberaNativeRenderPrimitives::SetSortKeys(proxyDesc, Placement);
    if (Placement.Priority == 0) proxyDesc.TranslucencySortPriority = translucentSortPriority;
    LiberaNativeRenderTargets::HideFromScenePasses(proxyDesc, Placement);
    Scene = world->Scene;
    OwnerObject.Reset(&owner);
    MeshObject.Reset(mesh);
    MaterialObjects.Reset(materials.Num());
    for (const auto& material : materials)
    {
        MaterialObjects.Emplace(material.Get());
    }
    DrawId = drawId;
    ContainerId = containerId;
    InstanceId = instanceId;
    LocalBounds = mesh->GetBounds();
    LiberaNativeRenderPrimitives::SetInitialSceneState(SceneDesc, SceneData,
        CustomPrimitiveData, *OwnerObject.Get(), *Scene, worldTransform, LocalBounds, WorldBounds, Placement);
    auto* meshProxy = new FLiberaStaticMeshSceneProxy(proxyDesc);
    meshProxy->ViewToken = Placement.ViewToken;
    meshProxy->LodToken = Placement.LodToken;
    meshProxy->FadeToken = Placement.FadeToken;
    meshProxy->Views = Placement.Views;
    SceneData.SceneProxy = meshProxy;
    Scene->AddPrimitive(&SceneDesc);
    bAdded = true;
    SlotHandle = LiberaNativeRenderTargets::RegisterStatic(world, Placement, SceneData.SceneProxy);
    return true;
}

void FLiberaNativeMeshPrimitive::SetTransform(const FTransform& worldTransform)
{
    check(IsInGameThread());
    WorldTransform = worldTransform;
    SceneDesc.RenderMatrix = worldTransform.ToMatrixWithScale();
    SceneDesc.AttachmentRootPosition = worldTransform.GetLocation();
    WorldBounds = LocalBounds.TransformBy(worldTransform);
    if (Placement.ChangesBounds())
        LiberaNativeRenderPrimitives::ApplyPlacement(SceneDesc, Placement, OwnerObject.Get(), WorldBounds, LocalBounds,
            SceneDesc.RenderMatrix);
    else
        SceneDesc.Bounds = WorldBounds;
    SubmittedBytes = sizeof(FMatrix) + sizeof(FVector) + sizeof(FBoxSphereBounds) * 2;
    if (bAdded && Scene)
    {
        Scene->UpdatePrimitiveTransform(&SceneDesc);
    }
}

void FLiberaNativeMeshPrimitive::SetVisible(bool visible)
{
    check(IsInGameThread());
    if (auto* proxy = static_cast<FLiberaStaticMeshSceneProxy*>(SceneDesc.GetSceneProxy()))
    {
        proxy->SetOwnerVisible(visible);
    }
}

bool FLiberaNativeMeshPrimitive::HasSceneProxy() const
{
    return SceneDesc.GetSceneProxy() != nullptr;
}

void FLiberaNativeInstancedMeshPrimitive::SetViews(const FLiberaViewFilter& views)
{
    SetProxyViews<FLiberaInstancedStaticMeshSceneProxy>(Impl->SceneDesc, Placement, views);
}

void FLiberaNativeInstancedMeshPrimitive::SetLodFade(const FVector3f& stored)
{
    SetLodFadeData(Impl->SceneDesc, Impl->CustomPrimitiveData, Impl->Scene, stored);
}

void FLiberaNativeRibbonPrimitive::SetLodFade(const FVector3f& stored)
{
    SetLodFadeData(SceneDesc, CustomPrimitiveData, Scene, stored);
}

void FLiberaNativeRibbonPrimitive::SetViews(const FLiberaViewFilter& views)
{
    SetProxyViews<FLiberaRibbonSceneProxy>(SceneDesc, Placement, views);
}

float FLiberaNativeMeshPrimitive::GetLastDrawnTime() const
{
    return LiberaNativeRenderPrimitives::LastDrawnTime(SceneData);
}

float FLiberaNativeRibbonPrimitive::GetLastDrawnTime() const
{
    return LiberaNativeRenderPrimitives::LastDrawnTime(SceneData);
}

bool FLiberaNativeMeshPrimitive::GetSortInfo(FLiberaPrimitiveSortInfo& info) const
{
    return bAdded && LiberaNativeRenderPrimitives::SortInfo(SceneDesc, WorldBounds, info);
}

void FLiberaNativeMeshPrimitive::Remove()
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

FLiberaNativeMeshPrimitive::~FLiberaNativeMeshPrimitive()
{
    check(IsInGameThread());
    Remove();
    if (bRemovalPending)
    {
        RemovalFence.Wait();
    }
    // FScene owns the proxy until its deferred primitive-scene update deletes it.
}

bool FLiberaNativeRibbonPrimitive::Create(ULiberaSpawnableComponent& owner,
    UMaterialInterface* material, const FTransform& worldTransform,
    TSharedPtr<FLiberaProceduralGeometry, ESPMode::ThreadSafe> proceduralGeometry,
    std::shared_ptr<std::atomic<bool>> exactMaterialFailure,
    TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe> gpuSurface)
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
    proxyDesc.Component = &owner;
    proxyDesc.Material = material;
    LiberaNativeRenderPrimitives::SetSortKeys(proxyDesc, Placement);
    proxyDesc.CustomPrimitiveData = &CustomPrimitiveData;
    proxyDesc.FeatureLevel = world->Scene->GetFeatureLevel();
    proxyDesc.Mobility = EComponentMobility::Movable;
    proxyDesc.CastShadow = false;
    proxyDesc.bCastDynamicShadow = false;
    proxyDesc.bCastStaticShadow = false;
    proxyDesc.bIsVisible = true;
    proxyDesc.bRenderInMainPass = true;
    LiberaNativeRenderTargets::HideFromScenePasses(proxyDesc, Placement);
    Scene = world->Scene;
    OwnerObject.Reset(&owner);
    MaterialObject.Reset(material);
    LiberaNativeRenderPrimitives::SetInitialSceneState(SceneDesc, SceneData,
        CustomPrimitiveData, *OwnerObject.Get(), *Scene, worldTransform, LocalBounds, WorldBounds, Placement);
    auto* proxy = new FLiberaRibbonSceneProxy(proxyDesc, *material,
        MoveTemp(proceduralGeometry), std::move(exactMaterialFailure), MoveTemp(gpuSurface));
    proxy->bRenderTargetSlot = !Placement.Slot.IsNone();
    proxy->ViewToken = Placement.ViewToken;
    proxy->LodToken = Placement.LodToken;
    proxy->FadeToken = Placement.FadeToken;
    proxy->Views = Placement.Views;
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
