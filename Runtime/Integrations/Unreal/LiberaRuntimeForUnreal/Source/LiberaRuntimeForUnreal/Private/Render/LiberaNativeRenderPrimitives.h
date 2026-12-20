#pragma once

#include "CoreMinimal.h"
#include "DynamicMeshBuilder.h"
#include "PrimitiveSceneInfoData.h"
#include "PrimitiveSceneDesc.h"
#include "RenderCommandFence.h"
#include "SceneTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/LbProceduralPixel.h"
#include "LiberaCompiledMaterialRefresh.h"
#include "LiberaDrawPlacement.h"
// Complete type: the primitives own a TUniquePtr<FLiberaRenderTargetHandle>, and their implicit constructors need its
// destructor in every translation unit that builds one (unity builds group files differently).
#include "Render/LiberaRenderTargetRegistry.h"
#include <atomic>
#include <memory>

class ULiberaSpawnableComponent;
class UStaticMesh;
class UMaterialInterface;
class FLiberaProceduralGeometry;
class FLiberaGpuMetaballSurface;
class FSceneInterface;

struct FLiberaNativePrimitiveSortInfo;
struct FPrimitiveSceneProxyDesc;

// Draw order and bounds of a primitive (#130, #133): set Placement before Create (the proxy takes the sort keys);
// every bounds update then gives the scene Placement.Resolve(owner, measured bounds). WorldBounds stays the measured
// (true) box, which framing reads. GetSortInfo reads back what the scene got (tests).
using FLiberaPrimitiveSortInfo = FLiberaNativePrimitiveSortInfo;

class FLiberaNativeInstancedMeshPrimitive final
{
public:
    FLiberaNativeInstancedMeshPrimitive();
    bool Create(ULiberaSpawnableComponent& owner, UStaticMesh* mesh,
        TArrayView<TObjectPtr<UMaterialInterface>> materials, const FTransform& primitiveTransform);
    bool CreateWithInstances(ULiberaSpawnableComponent& owner, UStaticMesh* mesh,
        TArrayView<TObjectPtr<UMaterialInterface>> materials,
        TConstArrayView<FTransform> worldTransforms, TConstArrayView<FLinearColor> customData,
        const FTransform& primitiveTransform, TConstArrayView<LiberaParticleMaterialValues> particleValues = {},
        TConstArrayView<float> extraCustom = {}, int32 extraStride = 0);
    // Instance matrices (Unreal row-vector convention) instead of transforms: sprite parts may shear.
    bool CreateWithMatrices(ULiberaSpawnableComponent& owner, UStaticMesh* mesh,
        TArrayView<TObjectPtr<UMaterialInterface>> materials,
        TConstArrayView<FMatrix> worldTransforms, TConstArrayView<FLinearColor> customData,
        const FTransform& primitiveTransform, TConstArrayView<LiberaParticleMaterialValues> particleValues = {},
        TConstArrayView<float> extraCustom = {}, int32 extraStride = 0);
    bool UpdateMatrices(TConstArrayView<FMatrix> worldTransforms,
        TConstArrayView<FLinearColor> customData, const FTransform& primitiveTransform,
        TConstArrayView<LiberaParticleMaterialValues> particleValues = {},
        TConstArrayView<float> extraCustom = {});
    // #300: up to the last material parameter channel (159); the engine's limit is 255 custom data floats.
    static constexpr int32 kLbMaxExtraFloats = 156;
    // extraCustom: extraStride more custom data floats per instance after the colour (sprites: the
    // system channels 4-19, docs/design/sprite-materials.md); a particle index follows them when
    // particleValues is given (procedural materials).
    bool Update(TConstArrayView<FTransform> worldTransforms,
        TConstArrayView<FLinearColor> customData, const FTransform& primitiveTransform,
        TConstArrayView<LiberaParticleMaterialValues> particleValues = {},
        TConstArrayView<float> extraCustom = {});
    // GPU-written instances (GPU Model Renderer): capacity empty instances and 4 custom data floats,
    // whose transforms and colours a compute shader writes into the GPU Scene each frame. The
    // primitive bounds cover the world: the instances are culled one by one on the GPU.
    // #335: the instances exist on the GPU only (docs/design/gpu-children.md §10). The engine hides them
    // until the first write; Update and UpdateMatrices refuse such a primitive.
    bool CreateForCompute(ULiberaSpawnableComponent& owner, UStaticMesh* mesh,
        TArrayView<TObjectPtr<UMaterialInterface>> materials, int32 capacity, int32 extraStride = 0);
    int32 GetCustomDataFloats() const;
    FSceneInterface* GetScene() const;
    FPrimitiveSceneDesc* GetSceneDesc() const;
    // Re-resolves the scene bounds against the owner's current position (draws whose geometry the CPU does not
    // measure: GPU-written instances); updates the scene only when they changed.
    void RefreshBounds();
    // GPU-written instances whose box the game thread knows (#151 CPU sprites on the GPU): the measured world box
    // (WorldBounds), resolved by the placement (Fixed box, Auto padding); updates the scene only when it changed.
    void SetComputeBounds(const FBoxSphereBounds& world);
    static FBoxSphereBounds SceneWideBounds();
    bool GetSortInfo(FLiberaPrimitiveSortInfo& info) const;
    void SetVisible(bool visible);
    // #285: the views this primitive was built for, from the next rendered frame on (Placement.Views before Create).
    void SetViews(const FLiberaViewFilter& views);
    // #285: the LOD Fade this primitive's material reads (LiberaMaterialLodFade::Stored), from the next rendered frame on.
    void SetLodFade(const FVector3f& stored);
    void Remove();
    ~FLiberaNativeInstancedMeshPrimitive();
    int32 GetAllocatedInstanceCapacity() const; // CreateForCompute: its capacity, held on the GPU only
    bool HasSceneProxy() const;
    // #135: the world time of the last frame a view drew this primitive (frustum and occlusion passed; negative =
    // never); written by the renderer, read on the game thread.
    float GetLastDrawnTime() const;

    int32 LiveInstanceCount = 0;
    uint64 SubmittedBytes = 0;
    FBoxSphereBounds WorldBounds;
    FLiberaDrawPlacement Placement;

private:
    // gpuCapacity > 0: that many instances without data on the CPU, instead of worldTransforms.
    bool CreateInstanced(ULiberaSpawnableComponent& owner, UStaticMesh* mesh,
        TArrayView<TObjectPtr<UMaterialInterface>> materials,
        TConstArrayView<FMatrix> worldTransforms, TConstArrayView<FLinearColor> customData,
        const FTransform& primitiveTransform, TConstArrayView<LiberaParticleMaterialValues> particleValues,
        TConstArrayView<float> extraCustom, int32 extraStride, int32 gpuCapacity);
    struct FImpl;
    TUniquePtr<FImpl> Impl;
};

class FLiberaNativeMeshPrimitive final
{
public:
    bool Create(ULiberaSpawnableComponent& owner, UStaticMesh* mesh,
        TArrayView<TObjectPtr<UMaterialInterface>> materials, const FTransform& worldTransform,
        int32 translucentSortPriority, FGuid drawId, FGuid containerId, int64 instanceId);
    void SetTransform(const FTransform& worldTransform);
    void SetVisible(bool visible);
    void Remove();
    bool HasSceneProxy() const;
    bool GetSortInfo(FLiberaPrimitiveSortInfo& info) const;
    // #135: the world time of the last frame a view drew this primitive (frustum and occlusion passed; negative =
    // never); written by the renderer, read on the game thread.
    float GetLastDrawnTime() const;
    ~FLiberaNativeMeshPrimitive();

    FTransform WorldTransform = FTransform::Identity;
    FBoxSphereBounds WorldBounds;
    FLiberaDrawPlacement Placement;
    uint64 SubmittedBytes = 0;
    FGuid DrawId;
    FGuid ContainerId;
    int64 InstanceId = 0;

private:
    FPrimitiveSceneDesc SceneDesc;
    FPrimitiveSceneInfoData SceneData;
    FCustomPrimitiveData CustomPrimitiveData;
    FBoxSphereBounds LocalBounds;
    FSceneInterface* Scene = nullptr;
    FRenderCommandFence RemovalFence;
    TStrongObjectPtr<UObject> OwnerObject;
    TStrongObjectPtr<UStaticMesh> MeshObject;
    TArray<TStrongObjectPtr<UMaterialInterface>> MaterialObjects;
    FLiberaCompiledMaterialRefresh MaterialRefresh; // #308
    // #132: the slot entry under a Render Texture target (LiberaNativeRenderTargets.h).
    TUniquePtr<FLiberaRenderTargetHandle> SlotHandle;
    bool bAdded = false;
    bool bRemovalPending = false;
};

// #223 a ribbon vertex carries its exact (HDR) colour in two float UV channels: UV2 = (r, g), UV3 = (b, a). UV0 is the
// ribbon UV; UV1 (#341) the value row its segment starts at and the place along it, for a Procedural Material; the 8-bit vertex colour is the same colour clamped to [0,1]. M_LiberaRibbon reads UV2 and UV3.
constexpr int32 kLbRibbonColorUV = 2;
constexpr uint32 kLbRibbonTexCoords = kLbRibbonColorUV + 2;

class FLiberaNativeRibbonPrimitive final
{
public:
    bool Create(ULiberaSpawnableComponent& owner, UMaterialInterface* material,
        const FTransform& worldTransform,
        TSharedPtr<FLiberaProceduralGeometry, ESPMode::ThreadSafe> proceduralGeometry = nullptr,
        std::shared_ptr<std::atomic<bool>> exactMaterialFailure = {},
        // A GPU Metaball surface: drawn from the buffers its compute writes instead of CPU geometry.
        TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe> gpuSurface = nullptr);
    void SetLocalBounds(const FBoxSphereBounds& bounds);
    // Success means the CPU array swap was enqueued, not that it ran or that
    // any draw completed. Arrays remain owned by the caller through the fence;
    // an already-busy upload fence is rejected without waiting.
    bool SetGeometry(TArray<FDynamicMeshVertex>& vertices, TArray<uint32>& indices,
        FRenderCommandFence& uploadFence, const FTransform& worldTransform);
    void SetTransform(const FTransform& worldTransform);
    /// SetTransform when it is another place than now.
    void MoveTo(const FTransform& worldTransform);
    void SetVisible(bool visible);
    void SetViews(const FLiberaViewFilter& views); // #285, as FLiberaNativeInstancedMeshPrimitive
    void SetLodFade(const FVector3f& stored);      // #285, likewise
    void Remove();
    // As FLiberaNativeInstancedMeshPrimitive::RefreshBounds (GPU metaball surfaces).
    void RefreshBounds();
    bool GetSortInfo(FLiberaPrimitiveSortInfo& info) const;
    // #135: the world time of the last frame a view drew this primitive (frustum and occlusion passed; negative =
    // never); written by the renderer, read on the game thread.
    float GetLastDrawnTime() const;
    ~FLiberaNativeRibbonPrimitive();

    FTransform WorldTransform = FTransform::Identity;
    FBoxSphereBounds WorldBounds;
    FLiberaDrawPlacement Placement;
    uint64 SubmittedBytes = 0;

private:
    FPrimitiveSceneDesc SceneDesc;
    FPrimitiveSceneInfoData SceneData;
    FCustomPrimitiveData CustomPrimitiveData;
    FBoxSphereBounds LocalBounds;
    FSceneInterface* Scene = nullptr;
    FRenderCommandFence RemovalFence;
    TStrongObjectPtr<UObject> OwnerObject;
    TStrongObjectPtr<UMaterialInterface> MaterialObject;
    TUniquePtr<FLiberaRenderTargetHandle> SlotHandle;
    bool bAdded = false;
    bool bRemovalPending = false;
};

// Helpers the primitives share (LiberaNativeRenderPrimitives.cpp).
namespace LiberaNativeRenderPrimitives
{
float LastDrawnTime(const FPrimitiveSceneInfoData& data);
void ApplyPlacement(FPrimitiveSceneDesc& sceneDesc, const FLiberaDrawPlacement& placement, const UObject* owner,
    const FBoxSphereBounds& measuredWorld, const FBoxSphereBounds& measuredLocal, const FMatrix& renderMatrix);
void SetSortKeys(FPrimitiveSceneProxyDesc& proxyDesc, const FLiberaDrawPlacement& placement);
bool SortInfo(const FPrimitiveSceneDesc& sceneDesc, const FBoxSphereBounds& measured, FLiberaPrimitiveSortInfo& info);
void SetInitialSceneState(FPrimitiveSceneDesc& sceneDesc, FPrimitiveSceneInfoData& sceneData,
    FCustomPrimitiveData& customPrimitiveData, UObject& ownerObject, FSceneInterface& scene,
    const FTransform& worldTransform, const FBoxSphereBounds& localBounds,
    FBoxSphereBounds& worldBounds, const FLiberaDrawPlacement& placement);
}
