// FLiberaEffectPlay (private): shared includes, frame-input helpers and the execution
// debugger state. Methods: LiberaEffectPlay.cpp (lifecycle, playback, frames, events),
// LiberaEffectPlayControl.cpp, LiberaEffectPlayInspection.cpp.
#pragma once
#include "LiberaEffectComponent.h"
#include "Render/LiberaCameraProjection.h"
#include <string>
#include "LiberaProceduralMaterial.h"
#include "Materials/MaterialInterface.h"
#include "LiberaLivePreviewParts.h"
#include "LiberaTaskScheduler.h"
#include "LiberaSharedEffectWorld.h"
#include "liberafx/engine/Live/LbSpawnableDebugJob.h"
#include "liberafx/engine/Host/LbFrameInputs.h"

#include "LiberaHostAccess.h"
#include "LiberaNativeState.h"
#include "LiberaNativeNodesInternal.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableRenderState.h"
#include "Render/LiberaRenderCamera.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaProceduralScope.h"
#include "LiberaQualityContext.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TextureResource.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "EngineGlobals.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Misc/EngineVersionComparison.h"
#include "SceneInterface.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProperties.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/Package.h"

#include <array>
#include <limits>
#include <memory>

namespace LiberaSpawnableComponentDetail {
inline auto PublishLiberaQuality(liberafx::SpawnableHost& host, int32 previewTier) -> liberafx::Result
{
    auto snapshot = liberafx::HostQualitySnapshot{};
    auto result = ReadLiberaQualitySnapshot(GFrameCounter, snapshot, previewTier);
    if (result == liberafx::Result::Busy) return result;
    return host.setHostQuality(snapshot);
}

// Named camera views (#94, docs/design/camera-views.md). Per view the package may declare the world transform
// (Matrix in effect space, columns Right, Up, Forward, Position), Valid, Projection (mode 0 perspective /
// 1 orthographic, vertical FOV in radians or orthographic height in metres, aspect, near) and Cut. The Game view
// uses the base names; another view V appends ".V".
struct FLiberaCameraViewSample
{
    FTransform Transform = FTransform::Identity;
    bool bValid = false, bOrthographic = false, bCut = false;
    double Fov = 0, OrthoHeight = 0, Aspect = 0, Near = 0;
    uint64 Camera = 0; // which one it is: Core makes a cut of another one (#647); 0: not known
};

inline FLiberaCameraViewSample SampleLiberaCameraComponent(const UCameraComponent* Camera)
{
    auto Sample = FLiberaCameraViewSample{};
    if (!IsValid(Camera)) return Sample;
    Sample.Transform = FTransform(Camera->GetComponentQuat(), Camera->GetComponentLocation());
    Sample.bValid = true;
    Sample.Camera = Camera->GetUniqueID();
    Sample.bOrthographic = Camera->ProjectionMode == ECameraProjectionMode::Orthographic;
    // Unreal's field of view is horizontal; the Projection is vertical (#124).
    Sample.Fov = LiberaHostProjection(false, Camera->FieldOfView, 0, Camera->AspectRatio, 0).Y;
    Sample.Aspect = Camera->AspectRatio;
    Sample.OrthoHeight = Camera->AspectRatio > 0 ? Camera->OrthoWidth / Camera->AspectRatio : Camera->OrthoWidth;
    Sample.Near = Sample.bOrthographic ? Camera->OrthoNearClipPlane : GNearClippingPlane;
    return Sample;
}

inline FLiberaCameraViewSample SampleLiberaGameView(const FLiberaEffectPlay& effect)
{
    if (auto* overrideCamera = effect.Effect().EffectCameraOverride.Get(); IsValid(overrideCamera))
        return SampleLiberaCameraComponent(overrideCamera);
    auto Sample = FLiberaCameraViewSample{};
    // #580: an effect shown to chosen cameras only reads the first of them.
    auto Location = FVector::ZeroVector;
    auto Rotation = FQuat::Identity;
    auto Projection = FVector4d{};
    if (const auto* eye = LiberaReadViewCamera(effect, effect.PlayView, Location, Rotation, Projection))
    {
        Sample.Transform = FTransform(Rotation, Location);
        Sample.bValid = true;
        Sample.Camera = eye->GetUniqueID();
        Sample.bOrthographic = Projection.X > 0.5;
        (Sample.bOrthographic ? Sample.OrthoHeight : Sample.Fov) = Projection.Y;
        Sample.Aspect = Projection.Z;
        Sample.Near = Projection.W;
        return Sample;
    }
    auto* world = effect.GetWorld();
    if (!world || !world->IsGameWorld()) return Sample;
    auto* owner = effect.GetOwner();
    auto* player = Cast<APlayerController>(owner);
    if (!player && owner) player = Cast<APlayerController>(owner->GetInstigatorController());
    if (!player || !player->IsLocalController())
    {
        player = nullptr;
        for (auto iter = world->GetPlayerControllerIterator(); iter; ++iter)
        {
            if (auto* candidate = iter->Get(); candidate && candidate->IsLocalController())
            {
                player = candidate;
                break;
            }
        }
    }
    if (!player || !player->PlayerCameraManager || !player->GetViewTarget()) return Sample;
    auto* manager = player->PlayerCameraManager.Get();
    const auto& pov = manager->GetCameraCacheView();
    Sample.Transform = FTransform(manager->GetCameraRotation(), manager->GetCameraLocation());
    Sample.bValid = true;
    Sample.bOrthographic = pov.ProjectionMode == ECameraProjectionMode::Orthographic;
    Sample.Fov = LiberaHostProjection(false, manager->GetFOVAngle(), 0, pov.AspectRatio, 0).Y;
    Sample.Aspect = pov.AspectRatio;
    Sample.OrthoHeight = pov.AspectRatio > 0 ? pov.OrthoWidth / pov.AspectRatio : pov.OrthoWidth;
    Sample.Near = Sample.bOrthographic ? pov.OrthoNearClipPlane : GNearClippingPlane;
    Sample.bCut = manager->bGameCameraCutThisFrame;
    // The engine reports no cut for a view target that is set at once. One that is blended to is none.
    const auto* target = manager->PendingViewTarget.Target ? nullptr : manager->ViewTarget.Target.Get();
    Sample.Camera = target ? target->GetUniqueID() : 0;
    return Sample;
}

// FMatrix is row-vector (row = axis); effect matrices are row-major column-vector (translation in the 4th column).
inline auto LiberaMatrixLanes(const FMatrix& matrix) -> std::array<double, 16>
{
    auto lanes = std::array<double, 16>{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column)
            lanes[row * 4 + column] = matrix.M[column][row];
    return lanes;
}

// A camera for Core's frame inputs (#139): its unscaled transform and projection in host units.
inline auto ToCoreCameraSample(const FLiberaCameraViewSample& sample) -> liberafx::host::CameraSample
{
    auto out = liberafx::host::CameraSample{};
    if (!sample.bValid) return out;
    out.valid = true;
    out.engineCut = sample.bCut;
    out.camera = sample.Camera;
    out.transform = LiberaMatrixLanes(sample.Transform.ToMatrixNoScale());
    out.projection = {sample.bOrthographic ? 1.0 : 0.0, sample.bOrthographic ? sample.OrthoHeight : sample.Fov,
        sample.Aspect, sample.Near};
    return out;
}

// Before every advance: the frame inputs (#139: Core decides camera cuts, the Owner Matrix and owner
// discontinuities), the Skeletal Mesh poses and the host quality.
inline auto PublishLiberaFrameInputs(liberafx::SpawnableHost& host, FLiberaEffectPlay& effect)
    -> liberafx::Result
{
    if (const auto result = effect.PublishFrameInputs(host); result != liberafx::Result::Ok) return result;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Advance_Poses);
        if (const auto result = effect.PublishPointSetPoses(host); result != liberafx::Result::Ok) return result;
    }
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Advance_Quality);
    return PublishLiberaQuality(host, effect.Effect().PreviewQualityTier);
}

inline auto LiberaGuid(const uint8 bytes[16]) -> FGuid
{
    auto words = std::array<uint32, 4>{};
    for (auto index = 0; index < 4; ++index)
        for (auto byte = 0; byte < 4; ++byte)
            words[index] = (words[index] << 8) | bytes[index * 4 + byte];
    return FGuid(words[0], words[1], words[2], words[3]);
}

inline auto LiberaIoEventKind(liberafx::NamedIoKind kind) -> ELiberaGameIoEventKind
{
    return static_cast<ELiberaGameIoEventKind>(kind);
}
}
using namespace LiberaSpawnableComponentDetail;
