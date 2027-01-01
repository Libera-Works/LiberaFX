// #285 render data per view (LiberaDrawViews.h).
#include "LiberaDrawViews.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/LocalPlayer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "LiberaLodViews.h"
#include "LiberaEffectPlay.h"
#include "Render/LiberaCameraProjection.h"
#include "Render/LiberaRenderViewTokens.h"
#include "SceneView.h"
#include "TextureResource.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaDrawViews, Log, All);

namespace LiberaDrawViews
{
namespace Registry
{
struct FNoted
{
    FView View;
    // The Render View tokens the view does not draw.
    TArray<FPrimitiveComponentId> Hidden;
    // Where the camera is now (a view sets up after the build that draws in it); null: as last rendered.
    TWeakObjectPtr<APlayerController> Player;
    TWeakObjectPtr<USceneCaptureComponent2D> Capture;
    uint64 Round = 0;
};

TMap<TWeakObjectPtr<const UWorld>, TArray<FNoted>>& Worlds()
{
    static TMap<TWeakObjectPtr<const UWorld>, TArray<FNoted>> worlds;
    return worlds;
}

// Round counts up at the first view after a build.
uint64 Round = 1;
bool bBuilt = false;
int32 DecalWarnings = 0;
const FView* Current = nullptr;
FLiberaViewFilter Filter;

APlayerController* PlayerOf(const UWorld* world, const FSceneView& view)
{
    if (view.bIsSceneCapture || view.PlayerIndex == INDEX_NONE) return nullptr;
    for (auto it = world->GetPlayerControllerIterator(); it; ++it)
    {
        auto* controller = it->Get();
        const auto* player = controller ? controller->GetLocalPlayer() : nullptr;
        if (player && player->GetControllerId() == view.PlayerIndex) return controller;
    }
    return nullptr;
}

// The scene capture that renders into the view family's target (LiberaRenderViewsComponent.cpp says why that is its identity).
USceneCaptureComponent2D* CaptureOf(const UWorld* world, const FSceneView& view)
{
    const auto* target = view.bIsSceneCapture && view.Family ? view.Family->RenderTarget : nullptr;
    if (!target) return nullptr;
    for (TObjectIterator<USceneCaptureComponent2D> it; it; ++it)
        if (it->GetWorld() == world && it->IsRegistered() && it->TextureTarget &&
            it->TextureTarget->GameThread_GetRenderTargetResource() == target)
            return *it;
    return nullptr;
}

// The view's camera as of now: the player's camera manager or the capture component, else as it last rendered.
FView Live(const FNoted& noted)
{
    auto view = noted.View;
    if (const auto* player = noted.Player.Get())
    {
        if (const auto* camera = player->PlayerCameraManager.Get())
        {
            const auto& pov = camera->GetCameraCacheView();
            const auto orthographic = pov.ProjectionMode == ECameraProjectionMode::Orthographic;
            view.Location = camera->GetCameraLocation();
            view.Rotation = camera->GetCameraRotation().Quaternion();
            // The view's own aspect: a split screen's is not the viewport's.
            view.Projection = LiberaHostProjection(orthographic, camera->GetFOVAngle(), pov.OrthoWidth,
                pov.bConstrainAspectRatio ? double(pov.AspectRatio) : noted.View.Projection.Z,
                orthographic ? pov.OrthoNearClipPlane : GNearClippingPlane);
        }
    }
    else if (const auto* capture = noted.Capture.Get())
    {
        view.Location = capture->GetComponentLocation();
        view.Rotation = capture->GetComponentQuat();
    }
    return view;
}
}

uint64 Key(const FSceneView& view)
{
    if (view.StereoPass == EStereoscopicPass::eSSP_FULL || LiberaRenderViews::StereoFacing() == 1) return LiberaGpuLodViewKey(view);
    return (uint64{3} << 40) | uint64(uint32(view.PlayerIndex) & 0xffff);
}

void Note(const UWorld* world, const FSceneView& view)
{
    check(IsInGameThread());
    if (!world) return;
    if (Registry::bBuilt)
    {
        Registry::bBuilt = false;
        ++Registry::Round;
        for (auto it = Registry::Worlds().CreateIterator(); it; ++it)
            if (!it.Key().IsValid()) it.RemoveCurrent();
    }
    auto& views = Registry::Worlds().FindOrAdd(world);
    views.RemoveAll([](const Registry::FNoted& item)
    {
        return Registry::Round - item.Round > liberafx::levels::kLbForgetViewFrames;
    });
    const auto key = Key(view);
    auto* noted = views.FindByPredicate([key](const Registry::FNoted& item) { return item.View.Key == key; });
    if (!noted)
    {
        noted = &views.AddDefaulted_GetRef();
        noted->View.Key = key;
        noted->View.LodKey = LiberaLodViews::ViewKey(view);
    }
    noted->Round = Registry::Round;
    auto inverseView = FMatrix::Identity;
    LiberaRenderViews::FacingCamera(view, inverseView, noted->View.Location);
    // Unreal view axes: X right, Y up, Z forward.
    noted->View.Rotation = FQuat(FRotationMatrix::MakeFromXZ(inverseView.GetUnitAxis(EAxis::Z), inverseView.GetUnitAxis(EAxis::Y)));
    noted->View.Projection = LiberaHostProjection(view.ViewMatrices.GetViewToClip(), view.NearClippingDistance);
    noted->Player = Registry::PlayerOf(world, view);
    if (!noted->Capture.IsValid() || (view.Family && noted->Capture->TextureTarget &&
            noted->Capture->TextureTarget->GameThread_GetRenderTargetResource() != view.Family->RenderTarget))
        noted->Capture = Registry::CaptureOf(world, view);
    noted->Hidden.Reset();
    LiberaRenderViews::ForEachToken([&](FName, FPrimitiveComponentId token)
    {
        if (view.HiddenPrimitives.Contains(token)) noted->Hidden.Add(token);
    });
}

void BeginBuild()
{
    check(IsInGameThread());
    Registry::bBuilt = true;
}

TArray<FView> Of(const FLiberaEffectPlay& owner, FPrimitiveComponentId renderView,
    const TSharedPtr<LiberaLodViews::FScope>& lod, int32 lodEntry)
{
    check(IsInGameThread());
    auto result = TArray<FView>{};
    const auto* views = Registry::Worlds().Find(owner.GetWorld());
    if (!views || views->Num() < 2) return result;
    for (const auto& noted : *views)
    {
        // This round's views have not set up yet: the last round's count, and the older ones until they are forgotten
        // (a capture on demand).
        if (noted.Hidden.Contains(renderView) || !LiberaLodViews::DrawnIn(lod, lodEntry, noted.View.LodKey)) continue;
        if (result.Num() == kLbMaxViews)
        {
            static auto logged = false;
            if (!logged) UE_LOG(LogLiberaDrawViews, Warning, TEXT("More than %d views draw one effect: the others draw ")
                TEXT("the first view's camera-facing render data."), kLbMaxViews);
            logged = true;
            break;
        }
        result.Add(Registry::Live(noted));
    }
    if (result.Num() < 2) result.Reset();
    return result;
}

TArray<FVector> Captures(const UWorld* world)
{
    check(IsInGameThread());
    auto result = TArray<FVector>{};
    if (const auto* views = Registry::Worlds().Find(world))
        for (const auto& noted : *views)
            if (const auto* capture = noted.Capture.Get()) result.Add(capture->GetComponentLocation());
    return result;
}

void WarnDecal(const FLiberaEffectPlay& owner, FPrimitiveComponentId renderView,
    const TSharedPtr<LiberaLodViews::FScope>& lod, int32 lodEntry)
{
    if (Registry::DecalWarnings > 0) return;
    const auto* noted = Registry::Worlds().Find(owner.GetWorld());
    if (!noted) return;
    // Only the views of the last round: Of remembers the ones before it too, so a capture that takes over from another would
    // count beside it.
    auto views = 0;
    for (const auto& item : *noted)
        if (item.Round == Registry::Round && !item.Hidden.Contains(renderView) && LiberaLodViews::DrawnIn(lod, lodEntry, item.View.LodKey))
            ++views;
    if (views < 2) return;
    ++Registry::DecalWarnings;
    UE_LOG(LogLiberaDrawViews, Warning, TEXT("A Decal Renderer of '%s' reads the camera, and %d views draw it. A decal follows ")
        TEXT("one camera: every view shows it as placed for that one."), *GetNameSafe(owner.GetOwner()), views);
}

int32 DecalWarnings() { return Registry::DecalWarnings; }

FScopedView::FScopedView(const TArray<FView>& views, int32 index) : PreviousView(Registry::Current), PreviousFilter(Registry::Filter)
{
    if (!views.IsValidIndex(index)) return;
    Registry::Current = &views[index];
    auto keys = TArray<uint64>{};
    keys.Reserve(views.Num());
    for (const auto& view : views) keys.Add(view.Key);
    Registry::Filter = FLiberaViewFilter{MoveTemp(keys), index};
}

FScopedView::~FScopedView()
{
    Registry::Current = PreviousView;
    Registry::Filter = MoveTemp(PreviousFilter);
}

const FView* Current() { return Registry::Current; }
const FLiberaViewFilter& Filter() { return Registry::Filter; }
}
