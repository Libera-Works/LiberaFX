// #128 per-view drawing: which Render Views a view draws (LiberaRenderViewsComponent.h, LiberaRenderViewTokens.h).
#include "Components/LiberaRenderViewsComponent.h"

#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneCaptureComponentCube.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTargetCube.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableComponent.h"
#include "Render/LiberaRenderViewTokens.h"
#include "SceneView.h"
#include "TextureResource.h"
#include "UObject/UObjectIterator.h"

#include "liberafx/engine/Renderer/LbRenderViews.h"
#include <string_view>

DEFINE_LOG_CATEGORY_STATIC(LogLiberaRenderViews, Log, All);

namespace
{
TArray<TWeakObjectPtr<ULiberaRenderViewsComponent>>& Tagged()
{
    static TArray<TWeakObjectPtr<ULiberaRenderViewsComponent>> components;
    return components;
}

// Seconds of frames without a view drawing a Render View before it is logged.
constexpr uint64 UnseenFramesBeforeLog = 300;

struct FViewUse
{
    uint64 FirstFrame = 0;
    uint64 LastDrawnFrame = 0;
    bool bReported = false;
};

TMap<FName, FViewUse>& Uses()
{
    static TMap<FName, FViewUse> uses;
    return uses;
}

void Append(FString& list, FName name)
{
    if (!list.IsEmpty()) list += TEXT(",");
    list += name.ToString();
}

// The render target a scene capture renders into (the view family's RenderTarget when it captures), or null.
const FRenderTarget* TargetOf(const USceneCaptureComponent* capture)
{
    UTextureRenderTarget* texture = nullptr;
    if (const auto* flat = Cast<USceneCaptureComponent2D>(capture)) texture = flat->TextureTarget.Get();
    else if (const auto* cube = Cast<USceneCaptureComponentCube>(capture)) texture = cube->TextureTarget.Get();
    return texture ? texture->GameThread_GetRenderTargetResource() : nullptr;
}

// True when a scene capture of World (tagged or not) renders into Target.
bool IsCaptureTarget(const UWorld* world, const FRenderTarget* target)
{
    if (!target) return false;
    for (TObjectIterator<USceneCaptureComponent> it; it; ++it)
        if (it->GetWorld() == world && it->IsRegistered() && TargetOf(*it) == target) return true;
    return false;
}

bool AtViewLocation(const USceneCaptureComponent* capture, const FSceneView& view)
{
    return FVector::DistSquared(capture->GetComponentLocation(), view.ViewLocation) < 1.0;
}

// The tagged component of the actor a view looks through: its view actor, or for a scene capture the tagged actor
// whose capture component renders into the view family's render target.
// Scene captures carry no view actor in 5.7 (USceneCaptureComponent::GetViewOwner returns null) and their view state
// is null unless they capture every frame, so the identity of a capture view is its render target: the capture passes
// its TextureTarget's resource as the family's RenderTarget (2D, main-view resolution, orthographic tiling and the
// per-face cube path). Location is no identity (two captures at one place, a mirror at the camera): it is used only to
// tell apart tagged captures that share one render target, and for the cube path that renders the faces into a
// temporary target first.
const ULiberaRenderViewsComponent* TagOf(const UWorld* world, const FSceneView& view, const AActor*& actor)
{
#if !WITH_STATE_STREAM
    actor = view.ViewActor.Get();
#else
    actor = nullptr;
#endif
    const auto* target = view.bIsSceneCapture && view.Family ? view.Family->RenderTarget : nullptr;
    const ULiberaRenderViewsComponent* byTarget = nullptr;
    const AActor* byTargetOwner = nullptr;
    auto byTargetAtLocation = false;
    const ULiberaRenderViewsComponent* cubeAtLocation = nullptr;
    const AActor* cubeOwner = nullptr;
    for (const auto& weak : Tagged())
    {
        const auto* tag = weak.Get();
        const auto* owner = tag ? tag->GetOwner() : nullptr;
        if (!owner || owner->GetWorld() != world) continue;
        if (actor && owner == actor) return tag;
        if (!view.bIsSceneCapture) continue;
        TInlineComponentArray<USceneCaptureComponent*> captures(owner);
        for (const auto* capture : captures)
        {
            if (!capture) continue;
            if (target && TargetOf(capture) == target)
            {
                // Tagged captures sharing one target: prefer the one at the view's location.
                const auto atLocation = AtViewLocation(capture, view);
                if (!byTarget || (atLocation && !byTargetAtLocation))
                {
                    byTarget = tag;
                    byTargetOwner = owner;
                    byTargetAtLocation = atLocation;
                }
            }
            else if (view.bIsSceneCaptureCube && !cubeAtLocation && capture->IsA<USceneCaptureComponentCube>()
                && AtViewLocation(capture, view))
            {
                cubeAtLocation = tag;
                cubeOwner = owner;
            }
        }
    }
    if (byTarget)
    {
        actor = byTargetOwner;
        return byTarget;
    }
    // The cube path that renders into a temporary face target: no capture of the world owns the family's target.
    if (cubeAtLocation && !IsCaptureTarget(world, target))
    {
        actor = cubeOwner;
        return cubeAtLocation;
    }
    return nullptr;
}
}

void ULiberaRenderViewsComponent::OnRegister()
{
    Super::OnRegister();
    Tagged().AddUnique(this);
}

void ULiberaRenderViewsComponent::OnUnregister()
{
    Tagged().RemoveAll([this](const TWeakObjectPtr<ULiberaRenderViewsComponent>& item)
        { return !item.IsValid() || item.Get() == this; });
    Super::OnUnregister();
}

FString LiberaRenderViewSetup::NamesOf(const UWorld* world, const FSceneView& view)
{
    auto list = FString{};
    const AActor* actor = nullptr;
    if (const auto* tag = TagOf(world, view, actor))
        for (const auto& name : tag->Views) Append(list, name);
    if (!actor) return list;
    // Cameras an effect maps to a view draw that view.
    for (TObjectIterator<ULiberaSpawnableComponent> it; it; ++it)
    {
        if (it->GetWorld() != world || !it->IsRegistered()) continue;
        if (const auto* menu = it->MenuCamera.Get(); menu && menu->GetOwner() == actor) Append(list, FName(TEXT("Menu")));
        for (const auto& [name, camera] : it->CameraViews)
            if (camera && camera->GetOwner() == actor) Append(list, FName(*name));
    }
    return list;
}

void LiberaRenderViewSetup::Apply(const UWorld* world, FSceneView& view)
{
    const auto names = FTCHARToUTF8(*NamesOf(world, view));
    const auto cameraViews = std::string_view(names.Get(), names.Length());
    const auto frame = GFrameCounter;
    LiberaRenderViews::ForEachToken([&](FName name, FPrimitiveComponentId token)
    {
        const auto scope = FTCHARToUTF8(*name.ToString());
        auto& use = Uses().FindOrAdd(name);
        if (use.FirstFrame == 0) use.FirstFrame = frame;
        if (liberafx::render_views::cameraDraws(std::string_view(scope.Get(), scope.Length()), cameraViews))
        {
            use.LastDrawnFrame = frame;
            use.bReported = false;
            return;
        }
        view.HiddenPrimitives.Add(token);
        if (!use.bReported && frame - FMath::Max(use.FirstFrame, use.LastDrawnFrame) > UnseenFramesBeforeLog)
        {
            use.bReported = true;
            UE_LOG(LogLiberaRenderViews, Warning,
                TEXT("Render View '%s' has no camera: no view drew it for %llu frames. Add a Libera Render Views ")
                TEXT("component listing it to the camera's actor (or a Scene Capture actor), or map a camera with ")
                TEXT("SetCameraView."), *name.ToString(), UnseenFramesBeforeLog);
        }
    });
}

USceneComponent* LiberaRenderViewSetup::TaggedCamera(const UWorld* world, FName view)
{
    for (const auto& weak : Tagged())
    {
        const auto* tag = weak.Get();
        auto* owner = tag ? tag->GetOwner() : nullptr;
        if (!owner || owner->GetWorld() != world || !tag->Views.Contains(view)) continue;
        if (auto* capture = owner->FindComponentByClass<USceneCaptureComponent>()) return capture;
        if (auto* camera = owner->FindComponentByClass<UCameraComponent>()) return camera;
    }
    return nullptr;
}
