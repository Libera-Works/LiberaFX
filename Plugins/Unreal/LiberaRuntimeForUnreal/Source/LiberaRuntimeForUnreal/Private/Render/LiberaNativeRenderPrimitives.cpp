#include "LiberaNativeRenderPrimitives.h"
#include "LiberaNativeRenderPrimitivesShared.h"
#include "PrimitiveSceneInfo.h"
#include "LiberaNativeRenderTargets.h"
#include "LiberaRenderTargetRegistry.h"
#include "LiberaGpuMetaballSurface.h"
#include "Gpu/LiberaGpuModelPlaces.h"
#include "Render/LiberaRenderViewTokens.h"
#include "LiberaDrawViews.h"
#include "LiberaMaterialLodFade.h"

#include "LiberaEffectPlay.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "GameFramework/Actor.h"
#include "GPUSceneWriter.h"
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

static TAutoConsoleVariable<int32> CVarLiberaModelVelocity(TEXT("Libera.Models.Velocity"), 1,
    TEXT("#573: opaque and masked models of particles tell the engine where they were in the frame before, for temporal anti-aliasing ")
    TEXT("and motion blur (1, default), or not (0: for measurements). Read when a draw is made."));

// #573: the primitives whose models have a velocity. At the end of a world's frame those that got no new places come to rest.
struct FLiberaMovingModels
{
    TArray<FLiberaNativeInstancedMeshPrimitive*> Primitives;
    FDelegateHandle EndOfFrame;

    static FLiberaMovingModels& Get()
    {
        static FLiberaMovingModels models;
        return models;
    }

    void Add(FLiberaNativeInstancedMeshPrimitive* primitive)
    {
        check(IsInGameThread());
        Primitives.AddUnique(primitive);
        if (EndOfFrame.IsValid()) return;
        // Also on a pause, when nothing advances. A draw that is written after this in the same frame replaces the rest.
        EndOfFrame = FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.AddLambda([this](UWorld* world)
        {
            for (auto* item : Primitives)
                if (world && item->GetScene() == world->Scene) item->Rest(GFrameCounter);
        });
    }

    void Remove(FLiberaNativeInstancedMeshPrimitive* primitive)
    {
        Primitives.RemoveSwap(primitive, EAllowShrinking::No);
        if (!Primitives.IsEmpty() || !EndOfFrame.IsValid()) return;
        FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Remove(EndOfFrame);
        EndOfFrame.Reset();
    }
};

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

    // before (#573): where the instances were in the frame before, in the primitive's frame of now; empty: where they are now.
    void UpdateData(TArray<FRenderTransform>& transforms, TArray<float>& customData, TArray<FRenderTransform>& before,
        const FTransform& primitiveTransform)
    {
        ENQUEUE_RENDER_COMMAND(LiberaInstanceDataUpdate)(
            [this, &transforms, &customData, &before, primitiveTransform](FRHICommandListImmediate&)
            {
                WriteData(transforms, customData, before, primitiveTransform);
            });
    }

    // #573: the instances stand still.
    void Rest()
    {
        ENQUEUE_RENDER_COMMAND(LiberaInstanceDataRest)([this](FRHICommandListImmediate&)
        {
            auto writerTag = FInstanceSceneDataBuffers::FAccessTag(PointerHash(this));
            auto view = InstanceSceneDataBuffers.BeginWriteAccess(writerTag);
            if (view.Flags.bHasPerInstanceDynamicData) view.PrevInstanceToPrimitiveRelative = view.InstanceToPrimitiveRelative;
            InstanceSceneDataBuffers.EndWriteAccess(writerTag);
        });
    }

    void InitializeData(TArray<FRenderTransform>& transforms, TArray<float>& customData,
        const FTransform& primitiveTransform)
    {
        auto before = TArray<FRenderTransform>{};
        WriteData(transforms, customData, before, primitiveTransform);
    }

    // The box of the mesh that every instance shares.
    void UpdateLocalBounds(const FRenderBounds& bounds)
    {
        ENQUEUE_RENDER_COMMAND(LiberaInstanceBoundsUpdate)([this, bounds](FRHICommandListImmediate&)
        {
            auto writerTag = FInstanceSceneDataBuffers::FAccessTag(PointerHash(this));
            auto view = InstanceSceneDataBuffers.BeginWriteAccess(writerTag);
            view.InstanceLocalBounds.Reset();
            view.InstanceLocalBounds.Add(bounds);
            InstanceSceneDataBuffers.EndWriteAccess(writerTag);
        });
    }

private:
    void WriteData(TArray<FRenderTransform>& transforms, TArray<float>& customData, TArray<FRenderTransform>& before,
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
        if (view.Flags.bHasPerInstanceDynamicData) // as many as there are instances, or the engine stops
        {
            for (auto& transform : before) transform = buffers.ComputeInstanceToPrimitiveRelative(transform.ToMatrix44f(), writerTag);
            view.PrevInstanceToPrimitiveRelative.Append(before.Num() == transforms.Num() ? before : transforms);
        }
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
        // #573: the engine sets this only when the CPU updates instances; those that the GPU writes need it from the start.
        if (GetInstanceDataHeader().Flags.bHasPerInstanceDynamicData) bAlwaysHasVelocity = true;
    }

    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* view) const override
    {
        auto relevance = FInstancedStaticMeshSceneProxy::GetViewRelevance(view);
        if (bAlwaysHasVelocity) LiberaModelVelocity::Look(*view); // #573
        if (!bOwnerVisible.load(std::memory_order_relaxed) || !LiberaRenderViews::Draws(*view, ViewToken) ||
            !LiberaRenderViews::Draws(*view, LodToken) || !DrawsVariant(*view, Views, FadeToken) ||
            (MaterialWait && !MaterialWait->IsOver(view->GetFeatureLevel())))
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
    TUniquePtr<ILiberaMaterialWait> MaterialWait; // #518, set before the proxy is added

private:
    std::atomic<bool> bOwnerVisible = true;
};

struct FLiberaNativeInstancedMeshPrimitive::FImpl
{
    int32 CustomStride = 4;
    int32 ExtraStride = 0;
    int32 GpuCapacity = 0; // #335: CreateForCompute; no instance data on the CPU
    // #573: the instances have a velocity. Places: of CreateForCompute; LastMove: the frame of the last Update, 0 at rest.
    bool bVelocity = false;
    TSharedPtr<FLiberaGpuModelPlaces, ESPMode::ThreadSafe> Places;
    uint64 LastMove = 0;
    struct FUploadBuffer
    {
        TArray<FRenderTransform> Transforms;
        TArray<float> CustomData;
        TArray<FRenderTransform> Before; // #573
        // Keep the referenced arrays stable until their queued render-thread copy has finished.
        FRenderCommandFence Fence;
    };

    FPrimitiveSceneDesc SceneDesc;
    FPrimitiveSceneInfoData SceneData;
    float CreatedTime = -1000.0f; // world time, #570
    FCustomPrimitiveData CustomPrimitiveData;
    FSceneInterface* Scene = nullptr;
    FRenderCommandFence RemovalFence;
    TWeakObjectPtr<ULiberaEffectComponent> OwnerObject; // the component ends the primitive, so a strong one would keep both
    TStrongObjectPtr<UStaticMesh> Mesh;
    TArray<TStrongObjectPtr<UMaterialInterface>> Materials;
    TSharedPtr<FLiberaMutableInstanceDataSceneProxy, ESPMode::ThreadSafe> InstanceDataProxy;
    FUploadBuffer UploadBuffers[2];
    int32 NextUploadBuffer = 0;
    FBoxSphereBounds MeshBounds;
    // #132: the slot entry of a primitive under a Render Texture target (removed before the primitive).
    TUniquePtr<FLiberaRenderTargetHandle> SlotHandle;
    TUniquePtr<ILiberaMaterialRefresh> MaterialRefresh; // #308
    bool bAdded = false;
    bool bRemovalPending = false;
};

bool FLiberaNativeInstancedMeshPrimitive::Create(FLiberaEffectPlay& owner, UStaticMesh* mesh,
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

bool Mirrors(const FTransform& transform) { return transform.GetDeterminant() < 0; }

// The frame of a primitive whose instances are mirrored: the same place, but for the engine its transform mirrors too.
FTransform MirroredFrame(FTransform frame)
{
    frame.SetScale3D(frame.GetScale3D() * FVector(-1, 1, 1));
    return frame;
}

struct FShare
{
    TArray<FMatrix> Matrices;
    TArray<FLinearColor> Colors;
    TArray<float> Extra;
    TArray<FTransform> Before;

    FShare(bool mirrored, TConstArrayView<FTransform> transforms, TConstArrayView<FLinearColor> colors, TConstArrayView<float> extra, int32 stride,
        TConstArrayView<FTransform> before = {})
    {
        for (auto index = 0; index < transforms.Num(); ++index)
        {
            if (Mirrors(transforms[index]) != mirrored) continue;
            Matrices.Add(transforms[index].ToMatrixWithScale());
            Colors.Add(colors[index]);
            if (before.Num() == transforms.Num()) Before.Add(before[index]);
            if (stride) Extra.Append(extra.GetData() + index * stride, stride);
        }
    }
};
}

bool FLiberaNativeInstancedMeshPrimitive::MakeMirrored(
    TFunctionRef<bool(FLiberaNativeInstancedMeshPrimitive&, FLiberaEffectPlay&, TArrayView<TObjectPtr<UMaterialInterface>>)> create)
{
    auto* owner = Impl->OwnerObject.Get();
    if (!owner) return false;
    auto materials = TArray<TObjectPtr<UMaterialInterface>>{};
    for (const auto& material : Impl->Materials) materials.Add(material.Get());
    auto made = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
    made->Placement = Placement;
    made->bVertexOffset = bVertexOffset;
    made->VertexReach = VertexReach;
    made->bMirroredFrame = true;
    if (!create(*made, *owner->FindPlay(), MakeArrayView(materials))) return false;
    made->SetVisible(bVisible);
    if (LodFade) made->SetLodFade(*LodFade);
    Mirrored = MoveTemp(made);
    return true;
}

void FLiberaNativeInstancedMeshPrimitive::AddMirrored(bool upright)
{
    if (Mirrored->LiveInstanceCount > 0) WorldBounds = upright ? WorldBounds + Mirrored->WorldBounds : Mirrored->WorldBounds;
    LiveInstanceCount += Mirrored->LiveInstanceCount;
    SubmittedBytes += Mirrored->SubmittedBytes;
}

bool FLiberaNativeInstancedMeshPrimitive::CreateWithInstances(FLiberaEffectPlay& owner,
    UStaticMesh* mesh, TArrayView<TObjectPtr<UMaterialInterface>> materials,
    TConstArrayView<FTransform> worldTransforms, TConstArrayView<FLinearColor> customData,
    const FTransform& primitiveTransform, TConstArrayView<LiberaParticleMaterialValues> particleValues,
    TConstArrayView<float> extraCustom, int32 extraStride)
{
    if (!bSplitMirrored || customData.Num() != worldTransforms.Num() || extraCustom.Num() != worldTransforms.Num() * extraStride ||
        !worldTransforms.ContainsByPredicate(Mirrors))
        return CreateWithMatrices(owner, mesh, materials, LiberaMatrices(worldTransforms), customData, primitiveTransform,
            particleValues, extraCustom, extraStride);
    const auto upright = FShare(false, worldTransforms, customData, extraCustom, extraStride);
    const auto mirrored = FShare(true, worldTransforms, customData, extraCustom, extraStride);
    if (!CreateWithMatrices(owner, mesh, materials, upright.Matrices, upright.Colors, primitiveTransform, {}, upright.Extra, extraStride) ||
        !MakeMirrored([&](auto& second, auto& component, auto slots)
        {
            return second.CreateWithMatrices(component, mesh, slots, mirrored.Matrices, mirrored.Colors, MirroredFrame(primitiveTransform), {},
                mirrored.Extra, extraStride);
        }))
        return false;
    AddMirrored(!upright.Matrices.IsEmpty());
    return true;
}

bool FLiberaNativeInstancedMeshPrimitive::CreateWithMatrices(FLiberaEffectPlay& owner,
    UStaticMesh* mesh, TArrayView<TObjectPtr<UMaterialInterface>> materials,
    TConstArrayView<FMatrix> worldTransforms, TConstArrayView<FLinearColor> customData,
    const FTransform& primitiveTransform, TConstArrayView<LiberaParticleMaterialValues> particleValues,
    TConstArrayView<float> extraCustom, int32 extraStride)
{
    return CreateInstanced(owner, mesh, materials, worldTransforms, customData, primitiveTransform, particleValues,
        extraCustom, extraStride, 0);
}

bool FLiberaNativeInstancedMeshPrimitive::CreateInstanced(FLiberaEffectPlay& owner,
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
    impl.OwnerObject = &owner.Effect();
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
    // #573: translucent materials write no velocity, so their models pay nothing for it.
    impl.bVelocity = (bSplitMirrored || bMirroredFrame) && HasSolid(impl.Materials) && CVarLiberaModelVelocity.GetValueOnGameThread() != 0;
    if (impl.bVelocity && gpuCapacity > 0) impl.Places = MakeShared<FLiberaGpuModelPlaces, ESPMode::ThreadSafe>();

    auto instanceBuffers = FInstanceSceneDataBuffers(/*InbInstanceDataIsGPUOnly=*/gpuCapacity > 0);
    auto writerTag = FInstanceSceneDataBuffers::FAccessTag(PointerHash(&instanceBuffers));
    auto view = instanceBuffers.BeginWriteAccess(writerTag);
    instanceBuffers.SetPrimitiveLocalToWorld(primitiveTransform.ToMatrixWithScale(), writerTag);
    // Not an empty box: the views then draw every instance, but a shadow map would look for the pages at the box.
    constexpr auto everywhere = 1.0e7f;
    view.InstanceLocalBounds.Add(bVertexOffset ? FRenderBounds(FVector3f(-everywhere), FVector3f(everywhere))
        : FRenderBounds(impl.MeshBounds));
    view.NumCustomDataFloats = impl.CustomStride;
    view.Flags.bHasPerInstanceCustomData = true;
    view.Flags.bHasPerInstanceDynamicData = impl.bVelocity;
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
    localBounds = localBounds.ExpandBy(VertexReach); // the primitive's frame only moves the instances
    const auto localBoxBounds = FBoxSphereBounds(localBounds);
    if (gpuCapacity == 0) impl.InstanceDataProxy->InitializeData(initialTransforms, initialCustomData, primitiveTransform);

    impl.CreatedTime = static_cast<float>(world->GetTimeSeconds());
    impl.SceneDesc.PrimitiveSceneData = &impl.SceneData;
    impl.SceneDesc.PrimitiveUObject = &owner.Effect();
    impl.SceneDesc.Mobility = EComponentMobility::Movable;
    impl.SceneDesc.RenderMatrix = primitiveTransform.ToMatrixWithScale();
    impl.SceneDesc.AttachmentRootPosition = primitiveTransform.GetLocation();
    WorldBounds = localBoxBounds.TransformBy(primitiveTransform);
    LiberaNativeRenderPrimitives::ApplyPlacement(impl.SceneDesc, Placement, &owner.Effect(), WorldBounds, localBoxBounds,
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
    proxyDesc.Component = &owner.Effect();
    proxyDesc.CustomPrimitiveData = &impl.CustomPrimitiveData;
    proxyDesc.FeatureLevel = world->Scene->GetFeatureLevel();
    proxyDesc.Mobility = EComponentMobility::Movable;
    proxyDesc.CastShadow = proxyDesc.bCastDynamicShadow = Placement.bCastShadows; // #647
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
    auto* editor = ILiberaEditorServices::Get();
    if (editor)
    {
        auto usedMaterials = TArray<UMaterialInterface*>{};
        proxyDesc.GetUsedMaterials(usedMaterials);
        instancedProxy->MaterialWait = editor->WaitFor(usedMaterials);
    }
    impl.SceneData.SceneProxy = instancedProxy;
    impl.Scene->AddPrimitive(&impl.SceneDesc);
    impl.bAdded = true;
    if (impl.bVelocity) FLiberaMovingModels::Get().Add(this);
    if (editor) impl.MaterialRefresh = editor->RefreshWhenCompiled(*instancedProxy, proxyDesc);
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
    if (!bSplitMirrored || !Impl || customData.Num() != worldTransforms.Num() || extraCustom.Num() != worldTransforms.Num() * Impl->ExtraStride ||
        (!Mirrored && !worldTransforms.ContainsByPredicate(Mirrors)))
        return UpdateMatrices(LiberaMatrices(worldTransforms), customData, primitiveTransform, particleValues, extraCustom);
    auto upright = FShare(false, worldTransforms, customData, extraCustom, Impl->ExtraStride, Before);
    auto mirrored = FShare(true, worldTransforms, customData, extraCustom, Impl->ExtraStride, Before);
    const auto frame = MirroredFrame(primitiveTransform);
    Before = MoveTemp(upright.Before);
    if (!UpdateMatrices(upright.Matrices, upright.Colors, primitiveTransform, {}, upright.Extra)) return false;
    if (Mirrored)
    {
        Mirrored->VertexReach = VertexReach;
        Mirrored->Before = MoveTemp(mirrored.Before);
        if (!Mirrored->UpdateMatrices(mirrored.Matrices, mirrored.Colors, frame, {}, mirrored.Extra)) return false;
    }
    else if (!MakeMirrored([&](auto& second, auto& component, auto slots)
        {
            return second.CreateWithMatrices(component, Impl->Mesh.Get(), slots, mirrored.Matrices, mirrored.Colors, frame, {}, mirrored.Extra,
                Impl->ExtraStride);
        }))
        return false;
    AddMirrored(!upright.Matrices.IsEmpty());
    return true;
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

    FollowMesh(); // the scene gets the transforms below in any case
    auto& upload = Impl->UploadBuffers[Impl->NextUploadBuffer];
    if (!upload.Fence.IsFenceComplete())
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_InstancedMesh_WaitUpload);
        upload.Fence.Wait();
    }
    upload.Transforms.Reset();
    upload.CustomData.Reset();
    upload.Before.Reset();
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
    if (Impl->bVelocity)
    {
        if (Before.Num() == worldTransforms.Num())
            for (const auto& place : Before) upload.Before.Emplace(FMatrix44f(place.ToMatrixWithScale() * primitiveInverse));
        Impl->LastMove = GFrameCounter;
    }
    Before.Reset();
    if (!localBounds.IsValid)
    {
        localBounds += FVector::ZeroVector;
    }
    localBounds = localBounds.ExpandBy(VertexReach);
    const auto localBoxBounds = FBoxSphereBounds(localBounds);
    WorldBounds = localBoxBounds.TransformBy(primitiveTransform);
    Impl->SceneDesc.RenderMatrix = primitiveTransform.ToMatrixWithScale();
    Impl->SceneDesc.AttachmentRootPosition = primitiveTransform.GetLocation();
    LiberaNativeRenderPrimitives::ApplyPlacement(Impl->SceneDesc, Placement, Impl->OwnerObject.Get(), WorldBounds,
        localBoxBounds, Impl->SceneDesc.RenderMatrix);
    Impl->InstanceDataProxy->UpdateData(upload.Transforms, upload.CustomData, upload.Before, primitiveTransform);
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

bool FLiberaNativeInstancedMeshPrimitive::CreateForCompute(FLiberaEffectPlay& owner, UStaticMesh* mesh,
    TArrayView<TObjectPtr<UMaterialInterface>> materials, int32 capacity, int32 extraStride)
{
    check(IsInGameThread());
    if (capacity <= 0 || extraStride < 0 || extraStride > kLbMaxExtraFloats) return false;
    // #335: no instance data on the CPU. With it the engine would upload all of it again for every GPU write, which
    // then replaces it. New GPU Scene instances are hidden until the first write (FGPUScene::AddClearInstancesPass).
    const auto frame = bMirroredFrame ? MirroredFrame(FTransform::Identity) : FTransform::Identity;
    if (!CreateInstanced(owner, mesh, materials, {}, {}, frame, {}, {}, extraStride, capacity)) return false;
    if (bSplitMirrored) MirrorWatch = MakeShared<FLiberaGpuMirrorWatch, ESPMode::ThreadSafe>();
    // Without authored bounds (#133) they cover the world; a Fixed box replaces them.
    const auto world = SceneWideBounds();
    WorldBounds = world;
    LiberaNativeRenderPrimitives::ApplyPlacement(Impl->SceneDesc, Placement, Impl->OwnerObject.Get(), world, world,
        Impl->SceneDesc.RenderMatrix);
    Impl->Scene->UpdatePrimitiveTransform(&Impl->SceneDesc);
    return true;
}

void FLiberaNativeInstancedMeshPrimitive::ExpectMirrored()
{
    if (MirrorWatch) MirrorWatch->bFound.store(true, std::memory_order_relaxed);
}

void FLiberaNativeInstancedMeshPrimitive::WriteShares(
    TFunctionRef<void(FLiberaNativeInstancedMeshPrimitive&, const FLiberaGpuModelShare&)> write)
{
    using EShows = FLiberaGpuModelShare::EShows;
    if (MirrorWatch && !Mirrored && Impl && Impl->bAdded && MirrorWatch->bFound.load(std::memory_order_relaxed))
        MakeMirrored([this](auto& second, auto& component, auto slots)
        {
            if (!second.CreateForCompute(component, Impl->Mesh.Get(), slots, Impl->GpuCapacity, Impl->ExtraStride)) return false;
            second.SetComputeBounds(WorldBounds);
            return true;
        });
    const auto tables = ReservePlaces(0);
    const auto share = [&](const FLiberaNativeInstancedMeshPrimitive& primitive, EShows shows, const auto& watch)
    {
        const auto places = primitive.Impl ? primitive.Impl->Places : nullptr;
        if (!places) return FLiberaGpuModelShare{shows, watch};
        if (&primitive != this) places->ShareTables(*Impl->Places);
        places->Written(GFrameCounter, tables != 0);
        return FLiberaGpuModelShare{shows, watch, places, GFrameCounter, tables, places->Entries(), bPutElsewhere};
    };
    const auto nobody = TSharedPtr<FLiberaGpuMirrorWatch, ESPMode::ThreadSafe>{};
    if (!Mirrored)
    {
        write(*this, share(*this, EShows::All, MirrorWatch));
        return;
    }
    write(*this, share(*this, EShows::Upright, nobody));
    write(*Mirrored, share(*Mirrored, EShows::Mirrored, nobody));
}

bool FLiberaNativeInstancedMeshPrimitive::HasVelocity() const { return Impl && Impl->bVelocity; }

uint32 FLiberaNativeInstancedMeshPrimitive::ReservePlaces(uint32 rows)
{
    return Impl && Impl->Places ? Impl->Places->Reserve(FMath::Max(int32(rows), Impl->GpuCapacity)) : 0;
}

bool FLiberaNativeInstancedMeshPrimitive::HasSolid(TConstArrayView<TStrongObjectPtr<UMaterialInterface>> materials)
{
    return materials.ContainsByPredicate([](const auto& material) { return material && !IsTranslucentBlendMode(material->GetBlendMode()); });
}

void FLiberaNativeInstancedMeshPrimitive::Rest(uint64 frame)
{
    if (!Impl || !Impl->bAdded || !Impl->Scene) return;
    if (Impl->Places)
    {
        Impl->Places->Rest(Impl->Scene, &Impl->SceneDesc, Impl->GpuCapacity, frame);
        return;
    }
    if (Impl->LastMove == 0 || Impl->LastMove >= frame) return;
    Impl->LastMove = 0;
    Impl->InstanceDataProxy->Rest();
    Impl->Scene->UpdatePrimitiveInstances(&Impl->SceneDesc);
}

bool FLiberaNativeInstancedMeshPrimitive::FollowMesh()
{
    const auto now = Impl->Mesh->GetBounds();
    if (now == Impl->MeshBounds) return false;
    Impl->MeshBounds = now;
    if (bVertexOffset) return false; // its instances have a box around everything
    Impl->InstanceDataProxy->UpdateLocalBounds(FRenderBounds(now));
    return true;
}

void FLiberaNativeInstancedMeshPrimitive::RefreshBounds()
{
    check(IsInGameThread());
    if (!Impl || !Impl->bAdded || !Impl->Scene) return;
    if (Mirrored) Mirrored->RefreshBounds();
    const auto moved = FollowMesh();
    if (!Placement.ChangesBounds())
    {
        if (moved) Impl->Scene->UpdatePrimitiveTransform(&Impl->SceneDesc);
        return;
    }
    const auto bounds = Placement.Resolve(Impl->OwnerObject.Get(), WorldBounds);
    if (!moved && bounds.Origin.Equals(Impl->SceneDesc.Bounds.Origin, 0.01) &&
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
    if (Mirrored)
    {
        Mirrored->Placement.BatchAnchor = Placement.BatchAnchor;
        Mirrored->SetComputeBounds(world);
    }
    WorldBounds = world;
    const auto moved = FollowMesh();
    const auto previousOrigin = Impl->SceneDesc.Bounds.Origin;
    const auto previousExtent = Impl->SceneDesc.Bounds.BoxExtent;
    LiberaNativeRenderPrimitives::ApplyPlacement(Impl->SceneDesc, Placement, Impl->OwnerObject.Get(), world,
        world.TransformBy(Impl->SceneDesc.RenderMatrix.Inverse()), Impl->SceneDesc.RenderMatrix);
    if (!moved && Impl->SceneDesc.Bounds.Origin.Equals(previousOrigin, 0.01) && Impl->SceneDesc.Bounds.BoxExtent.Equals(previousExtent, 0.01))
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
    const auto drawn = Impl ? LiberaNativeRenderPrimitives::LastDrawnTime(Impl->SceneData, Impl->CreatedTime) : -1000.0f;
    return Mirrored ? FMath::Max(drawn, Mirrored->GetLastDrawnTime()) : drawn;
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
    bVisible = visible;
    if (Mirrored) Mirrored->SetVisible(visible);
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
    if (Mirrored) Mirrored->Remove();
    if (Impl && Impl->bAdded && Impl->Scene)
    {
        if (Impl->bVelocity) FLiberaMovingModels::Get().Remove(this);
        Impl->SlotHandle.Reset();
        Impl->MaterialRefresh.Reset();
        // #553: a scene keeps the last write of each primitive until a view draws it, also of a removed one, with the particles that
        // the write holds. An empty write takes its place.
        if (Impl->GpuCapacity > 0)
        {
            PRAGMA_DISABLE_DEPRECATION_WARNINGS // as FLiberaGpuCpuSprites::Write
            Impl->Scene->UpdatePrimitiveInstancesFromCompute(&Impl->SceneDesc,
                FGPUSceneWriteDelegate::CreateLambda([](FRDGBuilder&, const FGPUSceneWriteDelegateParams&) {}));
            PRAGMA_ENABLE_DEPRECATION_WARNINGS
        }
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

void FLiberaNativeInstancedMeshPrimitive::SetViews(const FLiberaViewFilter& views)
{
    if (Mirrored) Mirrored->SetViews(views);
    SetProxyViews<FLiberaInstancedStaticMeshSceneProxy>(Impl->SceneDesc, Placement, views);
}

void FLiberaNativeInstancedMeshPrimitive::SetLodFade(const FVector3f& stored)
{
    LodFade = stored;
    if (Mirrored) Mirrored->SetLodFade(stored);
    SetLodFadeData(Impl->SceneDesc, Impl->CustomPrimitiveData, Impl->Scene, stored);
}
