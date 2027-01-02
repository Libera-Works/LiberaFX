// Render targets R4 (docs/design/post-process.md §1.4, #132): native primitives under a Render Texture target
// (LiberaNativeRenderTargets.h).
#include "LiberaNativeRenderTargets.h"

#include "Engine/World.h"
#include "LiberaDrawPlacement.h"
#include "LiberaRenderTargetRegistry.h"
#include "MeshElementCollector.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveSceneProxyDesc.h"
#include "Render/LiberaRenderTargets.h"
#include "SceneManagement.h"
#include "SceneView.h"

namespace
{
// The collector keeps each view's gathered batches in a protected array; a pointer to that member formed through a
// derived class reads it without changing the collector.
struct FCollectorAccess final : FMeshElementCollector
{
    static auto Batches() { return &FCollectorAccess::MeshBatches; }
};

// Each view render gets a new stamp before it gathers meshes (PreRenderView), so a capture never outlives the render
// that made it, even when a later render reuses the view's address and this proxy is culled there.
FCriticalSection StampLock;
TMap<const FSceneView*, uint64> Stamps;
uint64 LastStamp = 0;

uint64 Stamp(const FSceneView& view)
{
    FScopeLock lock(&StampLock);
    const auto* stamp = Stamps.Find(&view);
    return stamp ? *stamp : 0;
}
}

void LiberaNativeRenderTargets::BeginView(const FSceneView& View)
{
    FScopeLock lock(&StampLock);
    if (Stamps.Num() > 1024) Stamps.Reset();
    Stamps.Add(&View, ++LastStamp);
}

void LiberaNativeRenderTargets::HideFromScenePasses(FPrimitiveSceneProxyDesc& Desc, const FLiberaDrawPlacement& Placement)
{
    if (Placement.Slot.IsNone()) return;
    Desc.bRenderInMainPass = false;
    Desc.bRenderInDepthPass = false;
    Desc.CastShadow = false;
    Desc.bVisibleInReflectionCaptures = false;
    Desc.bVisibleInRealTimeSkyCaptures = false;
    Desc.bVisibleInRayTracing = false;
    Desc.bAffectDynamicIndirectLighting = false;
    Desc.bAffectIndirectLightingWhileHidden = false;
    Desc.bAffectDistanceFieldLighting = false;
    Desc.bRenderCustomDepth = false;
    Desc.bReceivesDecals = false;
}

TUniquePtr<FLiberaRenderTargetHandle> LiberaNativeRenderTargets::Register(UWorld* World, const FLiberaDrawPlacement& Placement,
    FLiberaRenderTargetMeshSource Source)
{
    if (Placement.Slot.IsNone()) return nullptr;
    const auto* subsystem = ULiberaRenderTargetSubsystem::Find(World);
    const auto registry = subsystem ? subsystem->GetRegistry() : nullptr;
    if (!registry) return nullptr;
    auto handle = MakeUnique<FLiberaRenderTargetHandle>(registry.ToSharedRef(), Placement.Slot, Placement.SlotBlend, Placement.Order,
        Placement.ViewToken);
    handle->SubmitMeshes(MoveTemp(Source));
    return handle;
}

TUniquePtr<FLiberaRenderTargetHandle> LiberaNativeRenderTargets::RegisterStatic(UWorld* World, const FLiberaDrawPlacement& Placement,
    const FPrimitiveSceneProxy* Proxy)
{
    if (!Proxy) return nullptr;
    return Register(World, Placement, [Proxy](const FSceneView& view, FLiberaRenderTargetMeshes& out)
    {
        // Hidden owners and views that do not show the primitive draw nothing.
        if (!Proxy->GetViewRelevance(&view).bDrawRelevance) return;
        out.Proxy = Proxy;
        out.bStaticMeshes = true;
    });
}

int32 FLiberaRenderTargetCapture::Begin(const FMeshElementCollector& Collector, int32 ViewIndex)
{
    return int32(Collector.GetMeshBatchCount(ViewIndex));
}

void FLiberaRenderTargetCapture::End(const FSceneView& View, FMeshElementCollector& Collector, int32 ViewIndex, int32 Begun)
{
    const auto* batches = (Collector.*FCollectorAccess::Batches())[ViewIndex];
    const auto stamp = Stamp(View);
    FScopeLock lock(&Lock);
    // One capture per view; older renders' captures never match their stamp again, so only a few are kept.
    Views.RemoveAll([&](const FView& item) { return item.View == &View; });
    if (Views.Num() >= 8) Views.RemoveAt(0);
    if (!batches || stamp == 0) return;
    auto& captured = Views.AddDefaulted_GetRef();
    captured.View = &View;
    captured.Stamp = stamp;
    for (auto index = Begun; index < batches->Num(); ++index) captured.Batches.Add((*batches)[index].Mesh);
}

void FLiberaRenderTargetCapture::Gather(const FPrimitiveSceneProxy& Proxy, const FSceneView& View, FLiberaRenderTargetMeshes& Out) const
{
    const auto stamp = Stamp(View);
    FScopeLock lock(&Lock);
    for (const auto& item : Views)
    {
        if (item.View != &View || item.Stamp != stamp || stamp == 0) continue;
        Out.Proxy = &Proxy;
        Out.Batches.Append(item.Batches);
        return;
    }
}
