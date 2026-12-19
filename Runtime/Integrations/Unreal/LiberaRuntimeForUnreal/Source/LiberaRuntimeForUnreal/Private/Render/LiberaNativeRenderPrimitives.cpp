#include "LiberaNativeRenderPrimitives.h"
#include "LiberaNativeRenderPrimitivesShared.h"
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
        // #335: Lumen's surface cache reads instance transforms on the CPU and asserts without them. GPU-written
        // instances never had one there (their CPU copy was empty); ray traced Lumen still sees them.
        if (IsInstanceDataGPUOnly()) bVisibleInLumenScene = false;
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

struct FLiberaNativeInstancedMeshPrimitive::FImpl
{
    int32 CustomStride = 4;
    int32 ExtraStride = 0;
    int32 GpuCapacity = 0; // #335: CreateForCompute; no instance data on the CPU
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
    FLiberaCompiledMaterialRefresh MaterialRefresh; // #308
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
    return CreateInstanced(owner, mesh, materials, worldTransforms, customData, primitiveTransform, particleValues,
        extraCustom, extraStride, 0);
}

bool FLiberaNativeInstancedMeshPrimitive::CreateInstanced(ULiberaSpawnableComponent& owner,
    UStaticMesh* mesh, TArrayView<TObjectPtr<UMaterialInterface>> materials,
    TConstArrayView<FMatrix> worldTransforms, TConstArrayView<FLinearColor> customData,
    const FTransform& primitiveTransform, TConstArrayView<LiberaParticleMaterialValues> particleValues,
    TConstArrayView<float> extraCustom, int32 extraStride, int32 gpuCapacity)
{
    check(IsInGameThread());
    auto* actor = owner.GetOwner();
    auto* world = actor ? actor->GetWorld() : nullptr;
    if (!actor || !world || !world->Scene || !mesh || !mesh->GetRenderData() ||
        materials.IsEmpty() || worldTransforms.Num() != customData.Num() ||
        (!particleValues.IsEmpty() && particleValues.Num() != worldTransforms.Num()) ||
        extraStride < 0 || extraStride > kLbMaxExtraFloats || extraCustom.Num() != worldTransforms.Num() * extraStride)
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
    impl.GpuCapacity = gpuCapacity;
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

    auto instanceBuffers = FInstanceSceneDataBuffers(/*InbInstanceDataIsGPUOnly=*/gpuCapacity > 0);
    auto writerTag = FInstanceSceneDataBuffers::FAccessTag(PointerHash(&instanceBuffers));
    auto view = instanceBuffers.BeginWriteAccess(writerTag);
    instanceBuffers.SetPrimitiveLocalToWorld(primitiveTransform.ToMatrixWithScale(), writerTag);
    view.InstanceLocalBounds.Add(FRenderBounds(impl.MeshBounds));
    view.NumCustomDataFloats = impl.CustomStride;
    view.Flags.bHasPerInstanceCustomData = true;
    if (gpuCapacity > 0) view.NumInstancesGPUOnly = gpuCapacity;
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
    if (gpuCapacity == 0) impl.InstanceDataProxy->InitializeData(initialTransforms, initialCustomData, primitiveTransform);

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
    // #335: the distance field scene reads instance transforms on the CPU and asserts without them.
    if (gpuCapacity > 0) proxyDesc.bAffectDistanceFieldLighting = false;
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
    impl.MaterialRefresh.Start(*instancedProxy, proxyDesc);
    impl.SlotHandle = LiberaNativeRenderTargets::RegisterStatic(world, Placement, impl.SceneData.SceneProxy);
    LiveInstanceCount = gpuCapacity > 0 ? gpuCapacity : worldTransforms.Num();
    SubmittedBytes = uint64(worldTransforms.Num()) *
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
    if (!Impl || Impl->GpuCapacity > 0 || worldTransforms.Num() != customData.Num() ||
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
    if (capacity <= 0 || extraStride < 0 || extraStride > kLbMaxExtraFloats) return false;
    // #335: no instance data on the CPU. With it the engine would upload all of it again for every GPU write, which
    // then replaces it. New GPU Scene instances are hidden until the first write (FGPUScene::AddClearInstancesPass).
    if (!CreateInstanced(owner, mesh, materials, {}, {}, FTransform::Identity, {}, {}, extraStride, capacity)) return false;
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
    info.CustomDataFloats = GetCustomDataFloats();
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
    if (Impl->GpuCapacity > 0) return Impl->GpuCapacity;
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
        Impl->MaterialRefresh.Stop();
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
    MaterialRefresh.Start(*meshProxy, proxyDesc);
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

float FLiberaNativeMeshPrimitive::GetLastDrawnTime() const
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
        MaterialRefresh.Stop();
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
