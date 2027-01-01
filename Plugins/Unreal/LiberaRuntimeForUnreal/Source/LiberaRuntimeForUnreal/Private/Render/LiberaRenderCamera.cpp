// The drawing camera of an effect, shared by the Render Graph view, ribbons, GPU draws and Camera bounds (#128).
#include "LiberaRenderCamera.h"
#include "LiberaDrawViews.h"

#include "LiberaEffectComponent.h"
#include "Components/LiberaEffectPlay.h"
#include "Render/LiberaCameraProjection.h"
#include "Camera/CameraComponent.h"
#include "Components/LiberaRenderViewsComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "LiberaEditorServices.h"

namespace
{
bool ReadCameraComponent(const UCameraComponent& camera, FVector& location, FQuat& rotation, FVector4d& projection)
{
    location = camera.GetComponentLocation();
    rotation = camera.GetComponentQuat();
    const auto orthographic = camera.ProjectionMode == ECameraProjectionMode::Orthographic;
    projection = LiberaHostProjection(orthographic, camera.FieldOfView, camera.OrthoWidth, camera.AspectRatio,
        orthographic ? camera.OrthoNearClipPlane : GNearClippingPlane);
    return true;
}

// #128: a Scene Capture 2D (minimap, mirror) as a view camera; its aspect is its render target's.
bool ReadSceneCapture(const USceneCaptureComponent2D& capture, FVector& location, FQuat& rotation, FVector4d& projection)
{
    location = capture.GetComponentLocation();
    rotation = capture.GetComponentQuat();
    const auto* target = capture.TextureTarget.Get();
    const auto aspect = target && target->SizeX > 0 && target->SizeY > 0 ? double(target->SizeX) / double(target->SizeY) : 1.0;
    const auto orthographic = capture.ProjectionType == ECameraProjectionMode::Orthographic;
    projection = LiberaHostProjection(orthographic, capture.FOVAngle, capture.OrthoWidth, aspect, GNearClippingPlane);
    return true;
}
}

bool LiberaReadRenderCamera(const FLiberaEffectPlay& owner, FVector& location, FQuat& rotation,
    FVector4d& projection, FName view)
{
    projection = LiberaDefaultHostProjection();
    // #285: render data built for one view of several: that view's camera.
    if (const auto* drawing = IsInGameThread() ? LiberaDrawViews::Current() : nullptr)
    {
        location = drawing->Location;
        rotation = drawing->Rotation;
        projection = drawing->Projection;
        return true;
    }
    if (!view.IsNone() && view != FName(TEXT("Game")))
    {
        const auto* found = owner.CameraViews.Find(view);
        if (const UCameraComponent* mapped = found ? found->Get() : nullptr; IsValid(mapped)) return ReadCameraComponent(*mapped, location, rotation, projection);
        if (auto* tagged = LiberaRenderViewSetup::TaggedCamera(owner.GetWorld(), view))
        {
            if (const auto* camera = Cast<UCameraComponent>(tagged)) return ReadCameraComponent(*camera, location, rotation, projection);
            if (const auto* capture = Cast<USceneCaptureComponent2D>(tagged)) return ReadSceneCapture(*capture, location, rotation, projection);
            location = tagged->GetComponentLocation();
            rotation = tagged->GetComponentQuat();
            return true;
        }
    }
    if (auto* overrideCamera = owner.Effect().EffectCameraOverride.Get(); IsValid(overrideCamera))
        return ReadCameraComponent(*overrideCamera, location, rotation, projection);
    auto* world = owner.GetWorld();
    auto* controller = world ? world->GetFirstPlayerController() : nullptr;
    if (auto* camera = controller ? controller->PlayerCameraManager.Get() : nullptr)
    {
        location = camera->GetCameraLocation();
        rotation = camera->GetCameraRotation().Quaternion();
        // The drawn aspect is the game viewport's unless the camera constrains it.
        const auto& pov = camera->GetCameraCacheView();
        auto aspect = double(pov.AspectRatio);
        const auto* viewport = world->GetGameViewport() ? world->GetGameViewport()->Viewport : nullptr;
        if (!pov.bConstrainAspectRatio && viewport && viewport->GetSizeXY().X > 0 && viewport->GetSizeXY().Y > 0)
            aspect = double(viewport->GetSizeXY().X) / double(viewport->GetSizeXY().Y);
        const auto orthographic = pov.ProjectionMode == ECameraProjectionMode::Orthographic;
        projection = LiberaHostProjection(orthographic, camera->GetFOVAngle(), pov.OrthoWidth, aspect,
            orthographic ? pov.OrthoNearClipPlane : GNearClippingPlane);
        return true;
    }
    auto* editor = ILiberaEditorServices::Get();
    return editor && editor->ReadCamera(world, location, rotation, projection);
}
