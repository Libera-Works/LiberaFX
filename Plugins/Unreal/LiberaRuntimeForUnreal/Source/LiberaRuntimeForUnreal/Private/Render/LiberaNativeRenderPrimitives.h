#pragma once

#include "CoreMinimal.h"
#include "DynamicMeshBuilder.h"
#include "Materials/MaterialInterface.h"
#include "PrimitiveSceneInfoData.h"
#include "PrimitiveSceneDesc.h"
#include "RenderCommandFence.h"
#include "SceneTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/LiberaFX.h"
#include "LiberaEditorServices.h"
#include "LiberaCpuMetaballSurface.h"
#include "LiberaDrawPlacement.h"
#include "Gpu/LiberaGpuModelShare.h"
// Complete type: the primitives own a TUniquePtr<FLiberaRenderTargetHandle>, and their implicit constructors need its
// destructor in every translation unit that builds one (unity builds group files differently).
#include "Render/LiberaRenderTargetRegistry.h"
#include <atomic>
#include <memory>

class FLiberaEffectPlay;
class ULiberaEffectComponent;
class UStaticMesh;
class FLiberaGpuMetaballSurface;
class FSceneInterface;

struct FLiberaNativePrimitiveSortInfo;
struct FPrimitiveSceneProxyDesc;

// Draw order and bounds of a primitive (#130, #133): set Placement before Create (the proxy takes the sort keys);
// every bounds update then gives the scene Placement.Resolve(owner, measured bounds). WorldBounds stays the measured
// (true) box, which framing reads. GetSortInfo reads back what the scene got (tests).
using FLiberaPrimitiveSortInfo = FLiberaNativePrimitiveSortInfo;

class LIBERARUNTIMEFORUNREAL_API FLiberaNativeInstancedMeshPrimitive final
{
public:
    FLiberaNativeInstancedMeshPrimitive();
    bool Create(FLiberaEffectPlay& owner, UStaticMesh* mesh,
        TArrayView<TObjectPtr<UMaterialInterface>> materials, const FTransform& primitiveTransform);
    bool CreateWithInstances(FLiberaEffectPlay& owner, UStaticMesh* mesh,
        TArrayView<TObjectPtr<UMaterialInterface>> materials,
        TConstArrayView<FTransform> worldTransforms, TConstArrayView<FLinearColor> customData,
        const FTransform& primitiveTransform, TConstArrayView<LiberaParticleMaterialValues> particleValues = {},
        TConstArrayView<float> extraCustom = {}, int32 extraStride = 0);
    // Instance matrices (Unreal row-vector convention) instead of transforms: sprite parts may shear.
    bool CreateWithMatrices(FLiberaEffectPlay& owner, UStaticMesh* mesh,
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
    bool CreateForCompute(FLiberaEffectPlay& owner, UStaticMesh* mesh,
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
    // #135: the world time of the last frame a view drew this primitive (frustum and occlusion passed), at least the time
    // it was made (#570); written by the renderer, read on the game thread.
    float GetLastDrawnTime() const;

    int32 LiveInstanceCount = 0;
    uint64 SubmittedBytes = 0;
    FBoxSphereBounds WorldBounds;
    FLiberaDrawPlacement Placement;
    // #375: the material may move the vertices by World Offset (set before Create). The engine tests each instance by the
    // mesh's own box, for the views and for the pages of a shadow map; such a primitive's instances always pass.
    bool bVertexOffset = false;
    // How far, in host units: Create and Update grow the measured box by it. Compute-written instances: SetComputeBounds.
    double VertexReach = 0;
    // #625, models (set before Create): the engine picks the front side once for a whole primitive, from the sign of its own
    // transform, so an instance that mirrors the mesh would be drawn inside out. Such instances get a second primitive with a
    // mirrored transform. It is made with the first of them and then follows this one in everything. For Create,
    // CreateWithInstances and Update without particleValues, and for CreateForCompute with WriteShares.
    bool bSplitMirrored = false;
    // Of CreateForCompute: calls write(primitive, its share of the instances) for this primitive and, when there is one, for the second.
    void WriteShares(TFunctionRef<void(FLiberaNativeInstancedMeshPrimitive&, const FLiberaGpuModelShare&)> write);
    // The CPU knows that an instance of CreateForCompute is mirrored; else the GPU says so some frames after it drew one.
    void ExpectMirrored();
    bool HasMirrored() const { return Mirrored.IsValid(); }
    // #573 (docs/design/model-velocity.md): a model (bSplitMirrored) with an opaque or masked material tells the engine where each
    // instance was in the frame before. Known after Create; whether a list of materials asks for it is HasSolid.
    bool HasVelocity() const;
    static bool HasSolid(TConstArrayView<TStrongObjectPtr<UMaterialInterface>> materials);
    // Of CreateForCompute, before WriteShares: the number of the tables of places for at least rows slots; 0: no view asks for a velocity.
    uint32 ReservePlaces(uint32 rows);
    bool bPutElsewhere = false; // the game did that with the particles of the next WriteShares (GPU particles)
    // Of Update: where the instances of worldTransforms were in the frame before, in the same order; empty: where they are now. Used once.
    TArray<FTransform> Before;

private:
    // Makes the second primitive: create(primitive, owner, materials) puts it into the scene.
    bool MakeMirrored(TFunctionRef<bool(FLiberaNativeInstancedMeshPrimitive&, FLiberaEffectPlay&, TArrayView<TObjectPtr<UMaterialInterface>>)> create);
    // Counts and measures the second one's instances as this one's.
    void AddMirrored(bool upright);
    TUniquePtr<FLiberaNativeInstancedMeshPrimitive> Mirrored;
    bool bMirroredFrame = false; // it is the second one
    // The end of a frame: an instance that was not written again stands still.
    void Rest(uint64 frame);
    friend struct FLiberaMovingModels;
    bool bVisible = true;
    TOptional<FVector3f> LodFade; // the last SetLodFade
    TSharedPtr<FLiberaGpuMirrorWatch, ESPMode::ThreadSafe> MirrorWatch; // CreateForCompute with bSplitMirrored
    // gpuCapacity > 0: that many instances without data on the CPU, instead of worldTransforms.
    bool CreateInstanced(FLiberaEffectPlay& owner, UStaticMesh* mesh,
        TArrayView<TObjectPtr<UMaterialInterface>> materials,
        TConstArrayView<FMatrix> worldTransforms, TConstArrayView<FLinearColor> customData,
        const FTransform& primitiveTransform, TConstArrayView<LiberaParticleMaterialValues> particleValues,
        TConstArrayView<float> extraCustom, int32 extraStride, int32 gpuCapacity);
    // #394: the vertices of the mesh have moved (LiberaProceduralMesh.h): the scene takes the mesh's new box for each instance.
    // False when the box is the same.
    bool FollowMesh();
    struct FImpl;
    TUniquePtr<FImpl> Impl;
};

// #223 a ribbon vertex carries its exact (HDR) colour in two float UV channels: UV2 = (r, g), UV3 = (b, a). UV0 is the
// ribbon UV; UV1 (#341) the value row its segment starts at and the place along it, for a Procedural Material; the 8-bit vertex colour is the same colour clamped to [0,1]. A Procedural Material reads UV2 and UV3.
constexpr int32 kLbRibbonColorUV = 2;
constexpr uint32 kLbRibbonTexCoords = kLbRibbonColorUV + 2;

class LIBERARUNTIMEFORUNREAL_API FLiberaNativeRibbonPrimitive final
{
public:
    bool Create(FLiberaEffectPlay& owner, UMaterialInterface* material,
        const FTransform& worldTransform,
        std::shared_ptr<std::atomic<bool>> exactMaterialFailure = {},
        // A GPU Metaball surface: drawn from the buffers its compute writes instead of CPU geometry.
        TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe> gpuSurface = nullptr,
        // A CPU Metaball surface: SetSurface fills it.
        TSharedPtr<FLiberaCpuMetaballSurface, ESPMode::ThreadSafe> cpuSurface = nullptr);
    void SetLocalBounds(const FBoxSphereBounds& bounds);
    /// SetGeometry of a CPU Metaball surface, whose bounds are SetLocalBounds.
    bool SetSurface(const FLiberaCpuMetaballSurface::FVertices& vertices, FRenderCommandFence& uploadFence, const FTransform& worldTransform);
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
    // #135: the world time of the last frame a view drew this primitive (frustum and occlusion passed), at least the time
    // it was made (#570); written by the renderer, read on the game thread.
    float GetLastDrawnTime() const;
    ~FLiberaNativeRibbonPrimitive();

    FTransform WorldTransform = FTransform::Identity;
    FBoxSphereBounds WorldBounds;
    FLiberaDrawPlacement Placement;
    uint64 SubmittedBytes = 0;

private:
    FPrimitiveSceneDesc SceneDesc;
    FPrimitiveSceneInfoData SceneData;
    float CreatedTime = -1000.0f; // world time, #570
    FCustomPrimitiveData CustomPrimitiveData;
    FBoxSphereBounds LocalBounds;
    FSceneInterface* Scene = nullptr;
    FRenderCommandFence RemovalFence;
    TWeakObjectPtr<ULiberaEffectComponent> OwnerObject;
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
