// What the native scene primitives share (LiberaNativeRenderPrimitives.cpp, LiberaNativeRibbonPrimitive.cpp): which views
// draw a primitive, its LOD Fade lanes, its placement and its sort keys.
#pragma once

#include "LiberaNativeRenderPrimitives.h"
#include "LiberaDrawViews.h"
#include "LiberaMaterialLodFade.h"
#include "LiberaSpawnableComponent.h"
#include "Render/LiberaRenderViewTokens.h"
#include "PrimitiveSceneInfo.h"
#include "PrimitiveSceneProxyDesc.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneView.h"

// #249 / #285: whether a view draws the primitive's variant: the copy built for it while the draw is split per view, else
// the copy built with its LOD Fade.
inline bool DrawsVariant(const FSceneView& view, const FLiberaViewFilter& views, FPrimitiveComponentId fadeToken)
{
    return views.IsSplit() ? views.Shows(LiberaDrawViews::Key(view)) : LiberaRenderViews::Draws(view, fadeToken);
}

template <typename TProxy>
inline void SetProxyViews(FPrimitiveSceneDesc& scene, FLiberaDrawPlacement& placement, const FLiberaViewFilter& views)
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
inline void SetLodFadeData(FPrimitiveSceneDesc& scene, FCustomPrimitiveData& data, FSceneInterface* target, const FVector3f& stored)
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

namespace LiberaNativeRenderPrimitives
{
// #135: the renderer stamps a primitive it draws in a view with the view family's world time: the scene info's
// LastRenderTime for every view where it passed frustum and occlusion culling, the component data's on-screen time
// only where its occlusion state was definite (not in one-off scene captures).
// #570: created is the world time of the frame that made the primitive. Until the render thread has finished that frame nobody
// knows whether a view sees it, so a new primitive counts as drawn then, not as one that no view has ever drawn.
inline float LastDrawnTime(const FPrimitiveSceneInfoData& data, float created)
{
    const auto time = FMath::Max(created, data.GetLastRenderTimeOnScreen());
    const auto* info = data.SceneProxy ? data.SceneProxy->GetPrimitiveSceneInfo() : nullptr;
    return info ? FMath::Max(time, info->LastRenderTime) : time;
}

// The scene bounds of a primitive (#130, #133): the measured ones, or the placement's (anchored and padded).
inline void ApplyPlacement(FPrimitiveSceneDesc& sceneDesc, const FLiberaDrawPlacement& placement, const UObject* owner,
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

inline void SetSortKeys(FPrimitiveSceneProxyDesc& proxyDesc, const FLiberaDrawPlacement& placement)
{
    proxyDesc.TranslucencySortPriority = placement.SortPriority();
    proxyDesc.TranslucencySortDistanceOffset = placement.SortDistanceOffset();
}

inline bool SortInfo(const FPrimitiveSceneDesc& sceneDesc, const FBoxSphereBounds& measured, FLiberaPrimitiveSortInfo& info)
{
    const auto* proxy = sceneDesc.GetSceneProxy();
    info.SceneBounds = sceneDesc.Bounds;
    info.MeasuredBounds = measured;
    info.bHasProxy = proxy != nullptr;
    info.SortPriority = proxy ? proxy->GetTranslucencySortPriority() : 0;
    info.SortDistanceOffset = proxy ? proxy->GetTranslucencySortDistanceOffset() : 0;
    return info.bHasProxy;
}

inline void SetInitialSceneState(FPrimitiveSceneDesc& sceneDesc, FPrimitiveSceneInfoData& sceneData,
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
