#pragma once

#include "CoreMinimal.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneInfoData.h"
#include "RenderCommandFence.h"
#include "SceneTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/LbRenderGraph.h"
#include <memory>

class ULiberaSpawnableComponent;
class UMaterialInterface;
class FSceneInterface;

// Optional per-particle Sprite cell: offset and scale in billboard units, an
// in-plane rotation (radians) and the atlas UV rectangle (u0, v0, u1, v1).
struct FLiberaRenderGraphSpriteCell
{
    float OffsetX = 0, OffsetY = 0, ScaleX = 1, ScaleY = 1, Rotation = 0;
    float U0 = 0, V0 = 0, U1 = 1, V1 = 1;
};

// One frame of Render Graph inputs, captured on the game thread and moved to
// the render thread. The scene proxy evaluates the renderer's Render Graph once
// per view, so every camera gets its own orientation without re-simulating.
struct FLiberaRenderGraphSpriteFrame
{
    TArray<liberafx::RenderParticle> Particles;
    TArray<double> Custom;
    int32 CustomStride = 0;
    TArray<FLiberaRenderGraphSpriteCell> Cells;
    double Draw[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    double DrawScale = 1;
};

// Engine glue for any Sprite-contract renderer (position, right, up, size,
// color). Geometry is a camera-independent quad per particle built in
// GetDynamicMeshElements. Material contract: UV0 = sprite UV (atlas applied),
// UV1.x = particle index (procedural materials), VertexColor = LDR colour,
// UV2/UV3 = linear HDR colour (RG, BA).
class FLiberaRenderGraphSpritePrimitive final
{
public:
    bool Create(ULiberaSpawnableComponent& owner, UMaterialInterface* material,
        std::shared_ptr<const liberafx::RenderGraphProgram> program, const liberafx::CoordinateBasis& basis,
        FString& error);
    // Moves the frame to the render thread. bounds are world space (host units).
    void Submit(FLiberaRenderGraphSpriteFrame&& frame, const FBox& worldBounds);
    void SetVisible(bool visible);
    void Remove();
    ~FLiberaRenderGraphSpritePrimitive();

    int32 LiveCount = 0;
    uint64 SubmittedBytes = 0;
    FBoxSphereBounds WorldBounds;

private:
    FPrimitiveSceneDesc SceneDesc;
    FPrimitiveSceneInfoData SceneData;
    FCustomPrimitiveData CustomPrimitiveData;
    FSceneInterface* Scene = nullptr;
    FRenderCommandFence RemovalFence;
    TStrongObjectPtr<UObject> OwnerObject;
    TStrongObjectPtr<UMaterialInterface> MaterialObject;
    bool bAdded = false;
    bool bRemovalPending = false;
};
