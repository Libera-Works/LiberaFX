// #285 stage 2: a CPU Model Renderer's vertex-expansion primitive (Render/LiberaGpuModelExpansion.h): one dynamic
// primitive that draws each section of the expanded copies with the model's own material for that slot, as it is.
// Used when a material lacks the instanced-static-mesh usage flag; the plugin never sets the flag.
#pragma once

#include "LiberaNativeRenderPrimitives.h"

class FLiberaGpuModelExpansion;

class FLiberaNativeExpandedModelPrimitive final
{
public:
    // origin: the primitive's frame, a translation (the copies are relative to it). Set Placement first.
    bool Create(ULiberaSpawnableComponent& owner, TSharedRef<FLiberaGpuModelExpansion, ESPMode::ThreadSafe> expansion,
        TArrayView<UMaterialInterface* const> materials, const FVector& origin);
    // The copies' host-world box (measured), or the scene-wide box when not known.
    void SetBounds(const FBoxSphereBounds& world, const FVector& origin);
    void SetVisible(bool visible);
    void RefreshBounds();
    bool GetSortInfo(FLiberaPrimitiveSortInfo& info) const;
    float GetLastDrawnTime() const;
    void Remove();
    ~FLiberaNativeExpandedModelPrimitive();

    FBoxSphereBounds WorldBounds;
    FLiberaDrawPlacement Placement;

private:
    FPrimitiveSceneDesc SceneDesc;
    FPrimitiveSceneInfoData SceneData;
    FCustomPrimitiveData CustomPrimitiveData;
    FBoxSphereBounds LocalBounds;
    FSceneInterface* Scene = nullptr;
    FRenderCommandFence RemovalFence;
    TStrongObjectPtr<UObject> OwnerObject;
    TArray<TStrongObjectPtr<UMaterialInterface>> MaterialObjects;
    TUniquePtr<FLiberaRenderTargetHandle> SlotHandle;
    bool bAdded = false;
    bool bRemovalPending = false;
};
