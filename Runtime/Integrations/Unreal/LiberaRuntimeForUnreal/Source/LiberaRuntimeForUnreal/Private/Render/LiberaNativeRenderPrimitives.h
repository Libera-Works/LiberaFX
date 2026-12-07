#pragma once

#include "CoreMinimal.h"
#include "DynamicMeshBuilder.h"
#include "PrimitiveSceneInfoData.h"
#include "PrimitiveSceneDesc.h"
#include "RenderCommandFence.h"
#include "SceneTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/LbProceduralPixel.h"
#include <atomic>
#include <memory>

class ULiberaSpawnableComponent;
class UStaticMesh;
class UMaterialInterface;
class FLiberaProceduralGeometry;
class FSceneInterface;

class FLiberaNativeInstancedMeshPrimitive final
{
public:
    FLiberaNativeInstancedMeshPrimitive();
    bool Create(ULiberaSpawnableComponent& owner, UStaticMesh* mesh,
        TArrayView<TObjectPtr<UMaterialInterface>> materials, const FTransform& primitiveTransform);
    bool CreateWithInstances(ULiberaSpawnableComponent& owner, UStaticMesh* mesh,
        TArrayView<TObjectPtr<UMaterialInterface>> materials,
        TConstArrayView<FTransform> worldTransforms, TConstArrayView<FLinearColor> customData,
        const FTransform& primitiveTransform, TConstArrayView<LiberaParticleMaterialValues> particleValues = {});
    bool Update(TConstArrayView<FTransform> worldTransforms,
        TConstArrayView<FLinearColor> customData, const FTransform& primitiveTransform,
        TConstArrayView<LiberaParticleMaterialValues> particleValues = {});
    void SetVisible(bool visible);
    void Remove();
    ~FLiberaNativeInstancedMeshPrimitive();
    int32 GetAllocatedInstanceCapacity() const;
    bool HasSceneProxy() const;

    int32 LiveInstanceCount = 0;
    uint64 SubmittedBytes = 0;
    FBoxSphereBounds WorldBounds;

private:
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
    ~FLiberaNativeMeshPrimitive();

    FTransform WorldTransform = FTransform::Identity;
    FBoxSphereBounds WorldBounds;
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
    bool bAdded = false;
    bool bRemovalPending = false;
};

class FLiberaNativeRibbonPrimitive final
{
public:
    bool Create(ULiberaSpawnableComponent& owner, UMaterialInterface* material,
        const FTransform& worldTransform,
        TSharedPtr<FLiberaProceduralGeometry, ESPMode::ThreadSafe> proceduralGeometry = nullptr,
        std::shared_ptr<std::atomic<bool>> exactMaterialFailure = {});
    void SetLocalBounds(const FBoxSphereBounds& bounds);
    // Success means the CPU array swap was enqueued, not that it ran or that
    // any draw completed. Arrays remain owned by the caller through the fence;
    // an already-busy upload fence is rejected without waiting.
    bool SetGeometry(TArray<FDynamicMeshVertex>& vertices, TArray<uint32>& indices,
        FRenderCommandFence& uploadFence, const FTransform& worldTransform);
    void SetTransform(const FTransform& worldTransform);
    void SetVisible(bool visible);
    void Remove();
    ~FLiberaNativeRibbonPrimitive();

    FTransform WorldTransform = FTransform::Identity;
    FBoxSphereBounds WorldBounds;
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
    bool bAdded = false;
    bool bRemovalPending = false;
};
