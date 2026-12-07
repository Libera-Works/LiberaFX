// ULibraSpawnableComponent (private): shared includes, frame-input helpers and the execution
// debugger state. Methods: LibraSpawnableComponent.cpp (lifecycle, playback, frames, events),
// LibraSpawnableComponentControl.cpp, LibraSpawnableComponentInspection.cpp.
#pragma once
#include "LibraSpawnableComponent.h"
#include <string>
#include "LibraProceduralMaterial.h"
#include "Materials/MaterialInterface.h"
#include "LibraExecutionDebugAdapter.h"
#include "LibraTaskScheduler.h"
#include "LibraSharedEffectWorld.h"
#include "liberafx/host/LbSpawnableDebugJob.h"

#include "LibraNativeState.h"
#include "LibraNativeNodesInternal.h"
#include "LibraSpawnableAsset.h"
#include "LibraSpawnableRenderState.h"
#include "LibraProceduralMaterial.h"
#include "LibraProceduralScope.h"
#include "LibraSkeletalPoseRuntime.h"
#include "LibraQualityContext.h"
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

namespace LibraSpawnableComponentDetail {
inline auto PublishLibraQuality(liberafx::SpawnableHost& host) -> liberafx::Result
{
    auto snapshot = liberafx::HostQualitySnapshot{};
    auto result = ReadLibraQualitySnapshot(GFrameCounter, snapshot);
    if (result == liberafx::Result::Busy) return result;
    return host.setHostQuality(snapshot);
}

// Current Camera (Game I/O V2): the effect camera as a Matrix in effect space
// (columns Right, Up, Forward, Position) plus a separate Valid value.
inline auto PublishLibraFrameInputs(liberafx::SpawnableHost& host, const ULibraSpawnableComponent& effect)
    -> liberafx::Result
{
    constexpr auto matrixName = "__LFX_CAMERA";
    constexpr auto validName = "__LFX_CAMERA_VALID";
    auto usesMatrix = false, usesValid = false;
    for (const auto& port : host.package().gameIoPorts)
    {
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
    return PublishLibraQuality(host);
}

inline auto LibraGuid(const uint8 bytes[16]) -> FGuid
{
    auto words = std::array<uint32, 4>{};
    for (auto index = 0; index < 4; ++index)
        for (auto byte = 0; byte < 4; ++byte)
            words[index] = (words[index] << 8) | bytes[index * 4 + byte];
    return FGuid(words[0], words[1], words[2], words[3]);
}

inline auto LibraIoEventKind(liberafx::NamedIoKind kind) -> ELibraGameIoEventKind
{
    return static_cast<ELibraGameIoEventKind>(kind);
}
}
using namespace LibraSpawnableComponentDetail;

class FLibraSpawnableDebugState final
{
public:
#if PLATFORM_WINDOWS
    FLibraSpawnableDebugState(liberafx::SpawnableHost& owner, liberafx::SpawnableDebugTarget selected, uint64 identity)
        : host(owner), target(selected), job(owner),
          client(identity, selected.hostGeneration, selected.scope.containerId, selected.scope.instanceId) {}
    ~FLibraSpawnableDebugState()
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
    FLibraTaskScheduler scheduler;
    liberafx::host::SpawnableDebugJob::Request last{};
    int32 attempts = 0;
    bool hooked = false;
#endif
};
