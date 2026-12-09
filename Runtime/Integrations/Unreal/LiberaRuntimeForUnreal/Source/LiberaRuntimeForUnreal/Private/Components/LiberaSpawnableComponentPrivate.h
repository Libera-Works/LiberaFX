// ULiberaSpawnableComponent (private): shared includes, frame-input helpers and the execution
// debugger state. Methods: LiberaSpawnableComponent.cpp (lifecycle, playback, frames, events),
// LiberaSpawnableComponentControl.cpp, LiberaSpawnableComponentInspection.cpp.
#pragma once
#include "LiberaSpawnableComponent.h"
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

// Current Camera (Game I/O V2): the effect camera as a Matrix in effect space
// (columns Right, Up, Forward, Position) plus a separate Valid value.
inline auto PublishLiberaFrameInputs(liberafx::SpawnableHost& host, const ULiberaSpawnableComponent& effect)
    -> liberafx::Result
{
    constexpr auto matrixName = "__LFX_CAMERA";
    constexpr auto validName = "__LFX_CAMERA_VALID";
    auto usesMatrix = false, usesValid = false, usesOwner = false;
    for (const auto& port : host.package().gameIoPorts)
    {
        usesOwner = usesOwner || port.kind == static_cast<uint8>(liberafx::NamedIoKind::OwnerMatrix);
        if (port.kind != static_cast<uint8>(liberafx::NamedIoKind::InputProperty)) continue;
        usesMatrix = usesMatrix || port.name == matrixName;
        usesValid = usesValid || port.name == validName;
    }
    if (usesMatrix || usesValid)
    {
        auto camera = FTransform::Identity;
        auto valid = false;
        if (auto* overrideCamera = effect.EffectCameraOverride.Get(); IsValid(overrideCamera))
        {
            camera = FTransform(overrideCamera->GetComponentQuat(), overrideCamera->GetComponentLocation());
            valid = true;
        }
        else if (auto* world = effect.GetWorld(); world && world->IsGameWorld())
        {
            auto* owner = effect.GetOwner();
            auto* player = Cast<APlayerController>(owner);
            if (!player && owner)
            {
                player = Cast<APlayerController>(owner->GetInstigatorController());
            }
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
            if (player && player->PlayerCameraManager && player->GetViewTarget())
            {
                camera = FTransform(player->PlayerCameraManager->GetCameraRotation(),
                    player->PlayerCameraManager->GetCameraLocation());
                valid = true;
            }
        }
        if (usesMatrix)
        {
            // FMatrix is row-vector (row = axis); effect matrices are row-major column-vector.
            const auto matrix = camera.ToMatrixNoScale();
            auto lanes = std::array<double, 16>{};
            for (auto row = 0; row < 4; ++row)
                for (auto column = 0; column < 4; ++column)
                    lanes[row * 4 + column] = matrix.M[column][row];
            const auto converted = liberafx::convertCoordinates(host.coordinateBasis(), liberafx::SpatialValueKind::Transform,
                false, lanes.data(), lanes.size(), lanes.data());
            if (converted != liberafx::Result::Ok) return converted;
            const auto result = host.setGameProperty(matrixName, lanes.data(), lanes.size());
            if (result != liberafx::Result::Ok) return result;
        }
        if (usesValid)
        {
            const auto value = valid ? 1.0 : 0.0;
            const auto result = host.setGameProperty(validName, &value, 1);
            if (result != liberafx::Result::Ok) return result;
        }
    }
    // Owner Matrix: the owning actor's transform, written before every advance (#92). It is the only
    // way an effect follows its actor; nothing applies the actor transform implicitly.
    if (usesOwner)
    {
        if (auto* owner = effect.GetOwner())
        {
            auto* root = owner->GetRootComponent();
            const auto matrix = (root ? root->GetComponentTransform() : owner->GetActorTransform()).ToMatrixWithScale();
            auto lanes = std::array<double, 16>{};
            for (auto row = 0; row < 4; ++row)
                for (auto column = 0; column < 4; ++column)
                    lanes[row * 4 + column] = matrix.M[column][row];
            // A Forced (finished) root no longer reads inputs.
            const auto result = host.setOwnerMatrix(lanes.data(), lanes.size());
            if (result != liberafx::Result::Ok && result != liberafx::Result::NotReady) return result;
        }
    }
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
