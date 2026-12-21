// Render targets R4 (docs/design/post-process.md §1.4, #132): native primitives under a Render Texture target. A
// primitive whose placement names a slot stays in the scene (the GPU Scene keeps its instances and its proxy still
// gathers meshes) but out of every scene pass; its meshes are registered with the world's render target registry,
// which draws them into the slot with their materials (LiberaGpuRenderTargetMeshes.cpp).
#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Render/LiberaRenderTargetPass.h"

class FLiberaRenderTargetHandle;
class FMeshElementCollector;
class FPrimitiveSceneProxy;
class FSceneView;
class UWorld;
struct FLiberaDrawPlacement;
struct FPrimitiveSceneProxyDesc;

namespace LiberaNativeRenderTargets
{
/** Render thread, at the start of each view's render (the post-process view extension's PreRenderView): a new stamp
    for the view, so mesh captures of earlier renders that reused its address never match. */
void BeginView(const FSceneView& View);

/** A slot primitive renders in no scene pass (main, depth, shadows, captures, ray tracing, indirect lighting). */
void HideFromScenePasses(FPrimitiveSceneProxyDesc& Desc, const FLiberaDrawPlacement& Placement);

/** Game thread, after the primitive is added: registers Source with the world's registry under the placement's slot,
    blend override and order. Null when the placement has no slot or the world has no render targets (then the
    primitive draws nothing anywhere). Reset the handle before removing the primitive from the scene. */
TUniquePtr<FLiberaRenderTargetHandle> Register(UWorld* World, const FLiberaDrawPlacement& Placement, FLiberaRenderTargetMeshSource Source);

/** Instanced and static mesh proxies: their LOD 0 static batches, when the proxy is drawn in the view. */
TUniquePtr<FLiberaRenderTargetHandle> RegisterStatic(UWorld* World, const FLiberaDrawPlacement& Placement,
    const FPrimitiveSceneProxy* Proxy);
}

/** The mesh batches a dynamic proxy submitted for each view of the frame being rendered (render thread). The proxy
    still adds them to the collector (so their GPU Scene data and one-frame resources exist); being out of every pass,
    only the slot pass draws them. */
class FLiberaRenderTargetCapture final
{
public:
    /** In GetDynamicMeshElements, before the proxy adds a view's meshes. */
    static int32 Begin(const FMeshElementCollector& Collector, int32 ViewIndex);
    /** After the proxy added them: keeps the batches added since Begin for View. */
    void End(const FSceneView& View, FMeshElementCollector& Collector, int32 ViewIndex, int32 Begun);
    /** The slot pass: this view's batches of its frame (empty when the proxy gathered none). */
    void Gather(const FPrimitiveSceneProxy& Proxy, const FSceneView& View, FLiberaRenderTargetMeshes& Out) const;

private:
    struct FView
    {
        const FSceneView* View = nullptr;
        uint64 Stamp = 0;
        TArray<const FMeshBatch*, TInlineAllocator<2>> Batches;
    };
    mutable FCriticalSection Lock;
    TArray<FView, TInlineAllocator<2>> Views;
};
