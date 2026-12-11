// ULiberaSpawnableComponent (private): shared includes, frame-input helpers and the execution
// debugger state. Methods: LiberaSpawnableComponent.cpp (lifecycle, playback, frames, events),
// LiberaSpawnableComponentControl.cpp, LiberaSpawnableComponentInspection.cpp.
#pragma once
#include "LiberaSpawnableComponent.h"
#include "Render/LiberaCameraProjection.h"
#include <string>
#include "LiberaProceduralMaterial.h"
#include "Materials/MaterialInterface.h"
#include "LiberaExecutionDebugAdapter.h"
#include "LiberaTaskScheduler.h"
#include "LiberaSharedEffectWorld.h"
#include "liberafx/host/LbSpawnableDebugJob.h"

#include "LiberaNativeState.h"
#include "LiberaNativeNodesInternal.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableRenderState.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaProceduralScope.h"
#include "LiberaSkeletalPoseRuntime.h"
#include "LiberaQualityContext.h"
#include "liberafx/procedural/LbParticleMaterial.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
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
#include "liberafx/LbSpawnableHost.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/host/LbPackagePreviewContract.h"
#include "liberafx/LbCpuParticles.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/Package.h"

#include <array>
#include <limits>
#include <memory>

#if WITH_EDITOR
#include "Engine/GameViewportClient.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#endif

namespace LiberaSpawnableComponentDetail {
inline auto PublishLiberaQuality(liberafx::SpawnableHost& host) -> liberafx::Result
{
    auto snapshot = liberafx::HostQualitySnapshot{};
    auto result = ReadLiberaQualitySnapshot(GFrameCounter, snapshot);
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
};

inline FLiberaCameraViewSample SampleLiberaCameraComponent(const UCameraComponent* Camera)
{
    auto Sample = FLiberaCameraViewSample{};
    if (!IsValid(Camera)) return Sample;
    Sample.Transform = FTransform(Camera->GetComponentQuat(), Camera->GetComponentLocation());
    Sample.bValid = true;
    Sample.bOrthographic = Camera->ProjectionMode == ECameraProjectionMode::Orthographic;
    // Unreal's field of view is horizontal; the Projection is vertical (#124).
    Sample.Fov = LiberaHostProjection(false, Camera->FieldOfView, 0, Camera->AspectRatio, 0).Y;
    Sample.Aspect = Camera->AspectRatio;
    Sample.OrthoHeight = Camera->AspectRatio > 0 ? Camera->OrthoWidth / Camera->AspectRatio : Camera->OrthoWidth;
    Sample.Near = Sample.bOrthographic ? Camera->OrthoNearClipPlane : GNearClippingPlane;
    return Sample;
}

inline FLiberaCameraViewSample SampleLiberaGameView(const ULiberaSpawnableComponent& effect)
{
    if (auto* overrideCamera = effect.EffectCameraOverride.Get(); IsValid(overrideCamera))
        return SampleLiberaCameraComponent(overrideCamera);
    auto Sample = FLiberaCameraViewSample{};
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

// A host world transform as an effect-space Matrix property value (the conversion setOwnerMatrix applies).
inline auto LiberaEffectMatrixLanes(const liberafx::SpawnableHost& host, const FMatrix& matrix,
    std::array<double, 16>& lanes) -> liberafx::Result
{
    lanes = LiberaMatrixLanes(matrix);
    return liberafx::convertCoordinates(host.coordinateBasis(), liberafx::SpatialValueKind::Transform,
        false, lanes.data(), lanes.size(), lanes.data());
}

inline auto PublishLiberaFrameInputs(liberafx::SpawnableHost& host, ULiberaSpawnableComponent& effect)
    -> liberafx::Result
{
    static const std::string prefix = "__LFX_CAMERA";
    auto usesOwner = false;
    FString sampledView;
    auto sample = FLiberaCameraViewSample{};
    TSet<FString> seenViews;
    const auto unitsPerMetre = host.coordinateBasis().unitsPerMetre > 0 ? host.coordinateBasis().unitsPerMetre : 1.0;
    for (const auto& port : host.package().gameIoPorts)
    {
        // Post Process Screens (#112) measure their falloffs from the owner, so they need it too.
        usesOwner = usesOwner || port.kind == static_cast<uint8>(liberafx::NamedIoKind::OwnerMatrix) ||
            port.kind == static_cast<uint8>(liberafx::NamedIoKind::PostProcess);
        if (port.kind != static_cast<uint8>(liberafx::NamedIoKind::InputProperty)) continue;
        if (port.name.compare(0, prefix.size(), prefix) != 0) continue;
        const auto dot = port.name.find('.');
        const auto base = port.name.substr(0, dot);
        const auto view = dot == std::string::npos ? FString(TEXT("Game")) : FString(UTF8_TO_TCHAR(port.name.substr(dot + 1).c_str()));
        if (view != sampledView)
        {
            sampledView = view;
            if (view == TEXT("Game")) sample = SampleLiberaGameView(effect);
            else if (view == TEXT("Menu") && IsValid(effect.MenuCamera.Get())) sample = SampleLiberaCameraComponent(effect.MenuCamera.Get());
            else if (const auto* named = effect.CameraViews.Find(view)) sample = SampleLiberaCameraComponent(named->Get());
            else sample = FLiberaCameraViewSample{};
            if (sample.bValid)
            {
                const auto location = sample.Transform.GetLocation();
                if (const auto* last = effect.LastViewPositions.Find(view);
                    last && FVector::Distance(*last, location) / unitsPerMetre > effect.CameraCutDistance)
                    sample.bCut = true;
                if (!seenViews.Contains(view)) effect.LastViewPositions.Add(view, location);
            }
            else
            {
                effect.LastViewPositions.Remove(view);
            }
            seenViews.Add(view);
        }
        auto result = liberafx::Result::Ok;
        if (base == prefix)
        {
            // No camera = all zero.
            auto lanes = std::array<double, 16>{};
            if (sample.bValid)
            {
                result = LiberaEffectMatrixLanes(host, sample.Transform.ToMatrixNoScale(), lanes);
                if (result != liberafx::Result::Ok) return result;
            }
            result = host.setGameProperty(port.name.c_str(), lanes.data(), lanes.size());
        }
        else if (base == prefix + "_PROJECTION")
        {
            const double values[4] = { sample.bOrthographic ? 1.0 : 0.0,
                sample.bOrthographic ? sample.OrthoHeight / unitsPerMetre : sample.Fov, sample.Aspect, sample.Near / unitsPerMetre };
            result = host.setGameProperty(port.name.c_str(), values, 4);
        }
        else if (base == prefix + "_VALID" || base == prefix + "_CUT")
        {
            const auto value = (base == prefix + "_VALID" ? sample.bValid : sample.bCut) ? 1.0 : 0.0;
            result = host.setGameProperty(port.name.c_str(), &value, 1);
        }
        if (result != liberafx::Result::Ok) return result;
    }
    // Owner Matrix: the owning actor's transform, written before every advance (#92). It is the only
    // way an effect follows its actor; nothing applies the actor transform implicitly.
    if (usesOwner)
    {
        if (auto* owner = effect.GetOwner())
        {
            auto* root = owner->GetRootComponent();
            const auto lanes = LiberaMatrixLanes((root ? root->GetComponentTransform() : owner->GetActorTransform()).ToMatrixWithScale());
            // A Forced (finished) root no longer reads inputs.
            const auto result = host.setOwnerMatrix(lanes.data(), lanes.size());
            // NodeNotFound: only Post Process reads the owner (the host keeps it for the falloffs).
            if (result != liberafx::Result::Ok && result != liberafx::Result::NotReady &&
                result != liberafx::Result::NodeNotFound) return result;
        }
    }
    // #128: after the camera and owner, so a detected jump compares this frame's values with the last frame's.
    if (const auto result = effect.PublishOwnerDiscontinuity(host); result != liberafx::Result::Ok) return result;
    if (const auto result = effect.PublishPointSetPoses(host); result != liberafx::Result::Ok) return result;
    return PublishLiberaQuality(host);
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

class FLiberaSpawnableDebugState final
{
public:
#if PLATFORM_WINDOWS
    FLiberaSpawnableDebugState(liberafx::SpawnableHost& owner, liberafx::SpawnableDebugTarget selected, uint64 identity)
        : host(owner), target(selected), job(owner),
          client(identity, selected.hostGeneration, selected.scope.containerId, selected.scope.instanceId) {}
    ~FLiberaSpawnableDebugState()
    {
        client.stop();
        scheduler.Wait();
        if (hooked) host.setDebugHooks(target, {});
    }
    auto Submit(liberafx::host::SpawnableDebugJob::Request request) -> liberafx::Result
    {
        auto result = job.submit(request, scheduler.GetScheduler());
        if (result == liberafx::Result::Ok) last = request;
        return result;
    }
    liberafx::SpawnableHost& host;
    liberafx::SpawnableDebugTarget target;
    liberafx::host::SpawnableDebugJob job;
    liberafx::host::WindowsExecutionDebugClient client;
    FLiberaTaskScheduler scheduler;
    liberafx::host::SpawnableDebugJob::Request last{};
    int32 attempts = 0;
    bool hooked = false;
#endif
};
