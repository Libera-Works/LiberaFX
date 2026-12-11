// The drawing camera of an effect, shared by the Render Graph view, ribbons, GPU draws and Camera bounds (#128).
#include "LiberaRenderCamera.h"

#include "LiberaSpawnableComponent.h"
#include "Render/LiberaCameraProjection.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#if WITH_EDITOR
#include "LevelEditorViewport.h"
#endif

bool LiberaReadRenderCamera(const ULiberaSpawnableComponent& owner, FVector& location, FQuat& rotation,
    FVector4d& projection)
{
    projection = LiberaDefaultHostProjection();
    if (auto* overrideCamera = owner.EffectCameraOverride.Get(); IsValid(overrideCamera))
    {
        location = overrideCamera->GetComponentLocation();
        rotation = overrideCamera->GetComponentQuat();
        const auto orthographic = overrideCamera->ProjectionMode == ECameraProjectionMode::Orthographic;
        projection = LiberaHostProjection(orthographic, overrideCamera->FieldOfView, overrideCamera->OrthoWidth,
            overrideCamera->AspectRatio, orthographic ? overrideCamera->OrthoNearClipPlane : GNearClippingPlane);
        return true;
    }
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
#if WITH_EDITOR
    if (auto* client = GCurrentLevelEditingViewportClient;
        client && (!world || world->WorldType == EWorldType::Editor || world->WorldType == EWorldType::EditorPreview))
    {
        location = client->GetViewLocation();
        rotation = client->GetViewRotation().Quaternion();
        const auto size = client->Viewport ? client->Viewport->GetSizeXY() : FIntPoint(16, 9);
        const auto aspect = size.X > 0 && size.Y > 0 ? double(size.X) / double(size.Y) : 16.0 / 9.0;
        // Orthographic editor views (Top, Front, ...) keep the default: their rotation is not the drawn one.
        if (client->IsPerspective())
            projection = LiberaHostProjection(false, client->ViewFOV, 0, aspect, GNearClippingPlane);
        return true;
    }
#endif
    return false;
}
