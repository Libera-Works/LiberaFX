#include "LibraSpawnableComponent.h"
#include "LibraProceduralMaterial.h"
#include "Materials/MaterialInterface.h"
#include "LibraExecutionDebugAdapter.h"
#include "LibraTaskScheduler.h"
#include "LibraSharedEffectWorld.h"
#include "liberafx/host/LbSpawnableDebugJob.h"

#include "LibraNativeState.h"
#include "LibraNativeNodesInternal.h"
#include "LibraSpawnableAsset.h"
#include "LibraCpuSpriteTopologyPackage.h"
#include "LibraRibbonProjectAuthority.h"
#include "LibraSpawnableRenderState.h"
#include "LibraCpuRibbonSceneRenderer.h"
#include "LibraSkeletalPoseRuntime.h"
#include "LibraQualityContext.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "EngineGlobals.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Misc/EngineVersionComparison.h"
#include "SceneInterface.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProperties.h"
#include "liberafx/LbSpawnableHost.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/host/LbPackagePreviewContract.h"
#include "liberafx/LbCpuParticles.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"
#include "liberafx/internal/LbCpuSpriteTopologyFrameInternal.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/Package.h"

#include <array>
#include <memory>

#if WITH_EDITOR
#include "Engine/GameViewportClient.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#endif

namespace {
auto PublishLibraQuality(liberafx::SpawnableHost& host) -> liberafx::Result
{
    auto snapshot = liberafx::HostQualitySnapshot{};
    auto result = ReadLibraQualitySnapshot(GFrameCounter, snapshot);
    if (result == liberafx::Result::Busy) return result;
    return host.setHostQuality(snapshot);
}

auto PublishLibraFrameInputs(liberafx::SpawnableHost& host, const ULibraSpawnableComponent& effect)
    -> liberafx::Result
{
    constexpr auto portName = "__LFX_CAMERA_V1";
    for (const auto& port : host.package().gameIoPorts)
    {
        if (port.name != portName || port.kind != static_cast<uint8>(liberafx::NamedIoKind::InputProperty))
        {
            continue;
        }
        auto position = FVector::ZeroVector;
        auto valid = false;
        if (auto* camera = effect.EffectCameraOverride.Get(); IsValid(camera))
        {
            position = camera->GetComponentLocation();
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
                position = player->PlayerCameraManager->GetCameraLocation();
                valid = true;
            }
        }
        auto values = std::array<double, 4>{position.X, position.Y, position.Z, valid ? 1.0 : 0.0};
        const auto converted = liberafx::convertCoordinates(host.coordinateBasis(), liberafx::SpatialValueKind::Position,
            false, values.data(), 3, values.data());
        if (converted != liberafx::Result::Ok) return converted;
        auto result = host.setGameProperty(portName, values.data(), values.size());
        if (result != liberafx::Result::Ok)
        {
            return result;
        }
        break;
    }
    return PublishLibraQuality(host);
}

auto LibraGuid(const uint8 bytes[16]) -> FGuid
{
    auto words = std::array<uint32, 4>{};
    for (auto index = 0; index < 4; ++index)
        for (auto byte = 0; byte < 4; ++byte)
            words[index] = (words[index] << 8) | bytes[index * 4 + byte];
    return FGuid(words[0], words[1], words[2], words[3]);
}

auto LibraIoEventKind(liberafx::NamedIoKind kind) -> ELibraGameIoEventKind
{
    return static_cast<ELibraGameIoEventKind>(kind);
}
}

class FLibraCpuRibbonComponentState final
{
public:
    ~FLibraCpuRibbonComponentState()
    {
        if (Scene)
        {
            Scene->Remove();
        }
        // Both consumers of the same particle epoch leave the scene before the
        // Core Host is torn down; neither outlives the other.
        if (SharedSprite)
        {
            SharedSprite->RetirePrivateSharedCpuSprites();
        }
#if WITH_EDITOR
        if (auto* viewport = PreviewViewport.Get(); viewport && PreviewBadge.IsValid())
        {
            viewport->RemoveViewportWidgetContent(PreviewBadge.ToSharedRef());
        }
        PreviewBadge.Reset();
#endif
        if (Consumer)
        {
            auto shutdownStatus = liberafx::Result::NotReady;
            // Only detached tickets are ever issued by this component. A
            // pre-frame failure has no self-retention and needs no discard.
            const auto retirement = Consumer->discardDetachedForTeardown(shutdownStatus);
            if (retirement != liberafx::Result::Ok || shutdownStatus != liberafx::Result::Ok)
            {
                UE_LOG(LogTemp, Error, TEXT("Private CPU Ribbon Host retirement failed (%d, %d)."),
                    static_cast<int32>(retirement), static_cast<int32>(shutdownStatus));
            }
        }
        Scene.Reset();
        SharedSprite.Reset();
        Consumer.reset();
    }

    std::shared_ptr<liberafx::topology::CpuRibbonCpuConsumer> Consumer;
    TUniquePtr<FLibraCpuRibbonSceneRenderer> Scene;
    TUniquePtr<FLibraSpawnableRenderState> MaterialResolver;
    // LFRD 16 only: the explicitly selected billboard Sprite renderer (builtin
    // or its own slot-0 material, builtin:white texture) fed
    // from the same Host and particle epoch as Scene. Cooked Game, or the
    // explicit PIE material preview (mesh Ribbon + normal Sprite primitive).
    TUniquePtr<FLibraSpawnableRenderState> SharedSprite;
    liberafx::topology::internal::CpuRibbonPackageDescriptor Descriptor;
    TWeakObjectPtr<ULibraSpawnableAsset> Source;
    TWeakObjectPtr<ULibraRibbonProjectAuthority> ProjectAuthority;
    TWeakObjectPtr<UMaterialInterface> Material;
    TWeakObjectPtr<UWorld> World;
    FString PackageSha256;
    FString MaterialBinding;
    liberafx::DrawCommand Draw;
    double PendingDelta = 0;
    double PendingRate = 1;
    bool InitialPending = true;
    int32 EventCapacity = 1;
    FIntVector Axes;
    double Units = 0;
    bool ColorPreview = false;
    bool MaterialPreview = false;
#if WITH_EDITOR
    TWeakObjectPtr<UGameViewportClient> PreviewViewport;
    TSharedPtr<SWidget> PreviewBadge;
#endif
};

class FLibraCpuSpriteTopologyState final
{
public:
    ~FLibraCpuSpriteTopologyState()
    {
        if (Playback)
        {
            const auto status = Playback->shutdown();
            if (status != liberafx::Result::Ok)
            {
                UE_LOG(LogTemp, Error, TEXT("CPU Sprite topology Host retirement failed (%d)."),
                    static_cast<int32>(status));
            }
        }
    }

    std::unique_ptr<liberafx::topology::CpuRibbonPlayback> Playback;
    std::unique_ptr<liberafx::topology::internal::CpuSpriteTopologyFrame> Frame;
    liberafx::topology::internal::CpuSpriteTopologyDescriptor Descriptor;
    TWeakObjectPtr<ULibraSpawnableAsset> Source;
    TWeakObjectPtr<UWorld> World;
    uint64 SourceRevision = 0;
    FIntVector Axes;
    double Units = 0;
    double PendingDelta = 0;
    double PendingRate = 1;
    int32 EventCapacity = 0;
    TArray<FLibraSpawnableHostEvent> StagedEvents;
};

namespace {
bool PrivateRibbonTransform(const ULibraSpawnableComponent& effect, FMatrix& output, bool& visible)
{
    const auto* actor = effect.GetOwner();
    const auto basis = liberafx::CoordinateBasis{
        {effect.EffectAxes.X, effect.EffectAxes.Y, effect.EffectAxes.Z}, effect.HostUnitsPerMetre};
    if (!actor || !liberafx::validCoordinateBasis(basis))
    {
        return false;
    }
    const auto* root = actor->GetRootComponent();
    const auto parent = root ? root->GetComponentTransform() : actor->GetActorTransform();
    const auto matrix = effect.EffectToHostMatrix() * parent.ToMatrixWithScale();
    if (parent.ContainsNaN() || !FLibraCpuRibbonSceneRenderer::IsSupportedDirectTransform(matrix))
    {
        return false;
    }
    output = matrix;
    visible = !actor->IsHidden() && (!root || root->IsVisible());
    return true;
}

bool PrivateRibbonMaterialReady(ULibraSpawnableComponent& effect, UMaterialInterface& material)
{
    auto* world = effect.GetWorld();
    auto* base = material.GetMaterial();
    if (!world || !world->Scene || !base || base->MaterialDomain != MD_Surface)
    {
        return false;
    }
#if UE_VERSION_OLDER_THAN(5, 7, 0)
    auto* resource = material.GetMaterialResource(world->Scene->GetFeatureLevel());
#else
    auto* resource = material.GetMaterialResource(world->Scene->GetShaderPlatform());
#endif
    auto* shaderMap = resource ? resource->GetGameThreadShaderMap() : nullptr;
    return shaderMap && shaderMap->IsValidForRendering();
}

bool PrivateRibbonBindingCurrent(ULibraSpawnableComponent& effect,
    const FLibraCpuRibbonComponentState& state, FString& error)
{
    auto* material = state.Material.Get();
    if (!effect.Package || effect.Package != state.Source.Get() ||
        !state.Scene || !effect.PrivateRibbonProjectAuthority ||
        effect.PrivateRibbonProjectAuthority != state.ProjectAuthority.Get() ||
        !effect.GetWorld() || effect.GetWorld() != state.World.Get())
    {
        error = TEXT("CPU Ribbon source, project authority, material or registered world changed.");
        return false;
    }
    if (state.Scene && state.Scene->HasMaterialFailure())
    {
        error = state.Scene->GetDirectError();
        if (error.IsEmpty())
        {
            error = TEXT("CPU Ribbon render-thread material or shader map is unavailable; drawing stopped.");
        }
        return false;
    }
#if WITH_EDITOR
    if (state.ColorPreview)
    {
        if (!effect.bExperimentalCpuRibbonColorPreview ||
            effect.Package->GetPrivateRibbonSha256() != state.PackageSha256 ||
            effect.PrivateRibbonProjectAuthority->ProjectId != LibraGuid(state.Descriptor.projectId.data()) ||
            !state.PreviewViewport.IsValid() ||
            effect.GetWorld()->GetGameViewport() != state.PreviewViewport.Get() ||
            !state.PreviewBadge.IsValid() || !state.PreviewBadge->GetParentWidget().IsValid())
        {
            error = TEXT("CPU Ribbon color-only preview source, project, mode or diagnostic banner changed.");
            return false;
        }
        return true;
    }
#endif
    if (!material)
    {
        error = TEXT("CPU Ribbon authored material is no longer available.");
        return false;
    }
    auto approvedDigest = FString{};
    if (effect.Package->GetPrivateRibbonContract() !=
            ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1)
    {
        error = TEXT("CPU Ribbon material contract changed.");
        return false;
    }
#if WITH_EDITOR
    if (state.MaterialPreview)
    {
        if (!effect.bExperimentalCpuRibbonMaterialPreview ||
            effect.GetWorld()->WorldType != EWorldType::PIE ||
            !state.Scene->IsMaterialPreviewCurrent(*material))
        {
            error = TEXT("CPU Ribbon PIE material preview was disabled, unregistered, or its mesh material changed.");
            return false;
        }
    }
    else
#endif
    if (!effect.PrivateRibbonProjectAuthority->AuthorizesCpuDirectArtifact(
            LibraGuid(state.Descriptor.projectId.data()), LibraGuid(state.Descriptor.systemId.data()),
            LibraGuid(state.Descriptor.rendererId.data()), LibraGuid(state.Descriptor.materialResourceId.data()),
            effect.Package, state.PackageSha256, approvedDigest, error))
    {
        return false;
    }
    if (effect.Package->GetPrivateRibbonSha256() != state.PackageSha256 ||
        !effect.Package->IsPrivateRibbonAuthorizedBy(effect.PrivateRibbonProjectAuthority, error) ||
        !effect.Package->IsPrivateRibbonAuthorityCurrent(material, error) ||
        !PrivateRibbonMaterialReady(effect, *material))
    {
        return false;
    }
    auto* resolved = static_cast<UMaterialInterface*>(nullptr);
    if (!state.MaterialResolver || !state.MaterialResolver->ResolvePrivateRibbonMaterial(state.MaterialBinding, resolved, material))
    {
        error = effect.LastError;
        return false;
    }
    if (resolved != material)
    {
        error = TEXT("CPU Ribbon material binding no longer resolves to the approved material.");
        return false;
    }
    if (state.Descriptor.sharedSprite != state.SharedSprite.IsValid())
    {
        error = TEXT("CPU Ribbon shared Sprite consumer does not match its package.");
        return false;
    }
    if (state.SharedSprite)
    {
        auto* world = effect.GetWorld();
        // Exactly one host mode: an immutable cooked Game, or the explicitly
        // enabled PIE material preview. Disabling the preview fails closed.
        auto cookedGame = !state.MaterialPreview && !GIsEditor &&
            FPlatformProperties::RequiresCookedData() && world->WorldType == EWorldType::Game;
        auto piePreview = false;
#if WITH_EDITOR
        piePreview = state.MaterialPreview && effect.bExperimentalCpuRibbonMaterialPreview &&
            GIsEditor && world->WorldType == EWorldType::PIE;
#endif
        if (state.ColorPreview || (!cookedGame && !piePreview) ||
            !state.Scene->SharedBindingCurrent(*state.SharedSprite) ||
            !state.SharedSprite->PrivateCpuSpriteMaterialCurrent())
        {
            error = TEXT("CPU Ribbon shared Sprite requires a cooked Game or the explicit PIE material preview, and its unchanged Sprite material binding.");
            return false;
        }
    }
    return true;
}
}

ULibraSpawnableComponent::ULibraSpawnableComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    bAutoActivate = true;
    for (const auto* domain : {TEXT("Mesh"), TEXT("Particle")})
    {
        for (const auto* blend : {TEXT("Alpha"), TEXT("Additive")})
        {
            for (const auto* side : {TEXT("Double"), TEXT("Single")})
            {
                const auto name = FString::Printf(TEXT("M_Procedural_v4_%s_%s_%s"), domain, blend, side);
                const auto path = FString::Printf(TEXT("/LibraRuntimeForUnreal/Materials/%s.%s"), *name, *name);
                if (auto* material = LoadObject<UMaterialInterface>(nullptr, *path, nullptr, LOAD_NoWarn))
                {
                    ProceduralMaterialMasters.Add(material);
                }
            }
        }
    }
}

bool ULibraSpawnableComponent::EnsureProceduralMaterialMasters(FString& error)
{
    auto* defaults = GetMutableDefault<ULibraSpawnableComponent>();
    for (auto particle : {false, true})
    {
        for (auto blend = 0; blend < 2; ++blend)
        {
            for (auto side = 0; side < 2; ++side)
            {
                auto* material = LibraProceduralMaterial::Resolve(blend != 0, side == 0, error, particle);
                if (!material)
                {
                    return false;
                }
                defaults->ProceduralMaterialMasters.AddUnique(material);
            }
        }
    }
    return true;
}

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

void FLibraSpawnableHostDeleter::operator()(liberafx::SpawnableHost* value) const
{
    if (Pool) { Pool->release({LeaseSlot,LeaseGeneration}); }
    else { delete value; }
}

void FLibraSpawnableRenderStateDeleter::operator()(FLibraSpawnableRenderState* value) const
{
    delete value;
}

void FLibraSpawnableDebugStateDeleter::operator()(FLibraSpawnableDebugState* value) const
{
    delete value;
}

void FLibraSkeletalPoseRuntimeDeleter::operator()(FLibraSkeletalPoseRuntime* value) const
{
    delete value;
}

void FLibraCpuRibbonComponentStateDeleter::operator()(FLibraCpuRibbonComponentState* value) const
{
    delete value;
}
void FLibraCpuSpriteTopologyStateDeleter::operator()(FLibraCpuSpriteTopologyState* value) const
{
    delete value;
}

bool ULibraSpawnableComponent::IsPrivateCpuRibbonMaterialPreviewActive() const
{
    return PrivateRibbon && PrivateRibbon->MaterialPreview;
}

bool ULibraSpawnableComponent::IsPrivateCpuRibbonSharedSpriteActive() const
{
    return PrivateRibbon && PrivateRibbon->SharedSprite;
}

ULibraSpawnableComponent::~ULibraSpawnableComponent() = default;

int64 ULibraSpawnableComponent::GetDebuggerGeneration() const
{
    check(IsInGameThread());
    return NativeHost && !DebugJobPending() ? static_cast<int64>(NativeHost->debugGeneration()) : 0;
}

auto ULibraSpawnableComponent::AttachExecutionDebugger(int64 generation, FGuid containerId,
    int64 instanceId, const FString& invitation) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (PrivateSpriteTopology) return ELibraRuntimeResult::UnsupportedBinary;
#if PLATFORM_WINDOWS
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (bSourceInitialAdvancePending) return ELibraRuntimeResult::Busy;
    if (DebugState || EventDrainDepth) return ELibraRuntimeResult::Busy;
    if (generation <= 0 || static_cast<uint64>(generation) != NativeHost->debugGeneration())
        return ELibraRuntimeResult::InvalidHandle;
    if (instanceId < 0 || containerId.IsValid() != (instanceId > 0)) return ELibraRuntimeResult::InvalidArgument;
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LibraNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<uint64>(instanceId);
    }
    auto target = liberafx::SpawnableDebugTarget{};
    auto result = NativeHost->debugTarget(scope, target);
    if (result != liberafx::Result::Ok) return ToLibraResult(result);
    auto candidate = FLibraSpawnableDebugStatePtr(
        new FLibraSpawnableDebugState(*NativeHost, target, DebugPackageIdentity));
    result = NativeHost->setDebugHooks(target, candidate->client.hooks());
    if (result != liberafx::Result::Ok) return ToLibraResult(result);
    candidate->hooked = true;
    if (!candidate->client.start(TCHAR_TO_UTF8(*invitation))) return ELibraRuntimeResult::InvalidArgument;
    DebugState = MoveTemp(candidate);
    SetComponentTickEnabled(true);
    return ELibraRuntimeResult::Ok;
#else
    return ELibraRuntimeResult::UnsupportedBinary;
#endif
}

void ULibraSpawnableComponent::AttachLocalDebugger()
{
#if WITH_EDITORONLY_DATA
    auto invitation = MoveTemp(LocalDebuggerInvitation);
    LocalDebuggerInvitation.Reset();
    Report(AttachExecutionDebugger(GetDebuggerGeneration(), DebugContainerId, DebugInstanceId, invitation.TrimStartAndEnd()));
#endif
}

bool ULibraSpawnableComponent::DebugJobPending() const
{
#if PLATFORM_WINDOWS
    return DebugState && DebugState->job.pending();
#else
    return false;
#endif
}

void ULibraSpawnableComponent::ReleaseDebugger()
{
#if PLATFORM_WINDOWS
    if (DebugJobPending() && DebugState->last.operation == liberafx::host::SpawnableDebugOperation::Advance)
        RealTimeSeconds = DebugState->last.time;
#endif
    DebugState.Reset(); // Disconnect, then join, then remove hooks.
    if (NativeHost) TimeSeconds = NativeHost->timeSnapshot().effectTime;
}

void ULibraSpawnableComponent::DetachExecutionDebugger()
{
    check(IsInGameThread());
    if (!DebugState) return;
    auto generation = HostGeneration;
    ReleaseDebugger();
    DrainEvents();
    if (HostGeneration == generation) RefreshRendering();
    if (HostGeneration == generation && !bIsPlaying) SetComponentTickEnabled(false);
}

void ULibraSpawnableComponent::BeginPlay()
{
    Super::BeginPlay();
    if (bUsePreparedHosts && Package)
    {
        const auto bytes = Package->GetPackageBytes();
        const auto isPrivate = bytes.Num() >= 6 &&
            FMemory::Memcmp(bytes.GetData(), "LFXP", 4) == 0 &&
            (bytes[4] == 7 || bytes[4] == 16) && bytes[5] == 0;
        if (!isPrivate)
        {
            PrewarmEffect();
        }
    }
    if (bAutoPlay) Play();
}

void ULibraSpawnableComponent::EndPlay(const EEndPlayReason::Type endPlayReason)
{
    const auto stopResult = Stop();
    if (stopResult != ELibraRuntimeResult::Ok && (PrivateRibbon || PrivateSpriteTopology))
    {
        // Even a reentrant/failed normal stop must revoke scene admission
        // before the owning component's world is torn down.
        ReleaseHost();
    }
    Super::EndPlay(endPlayReason);
}

void ULibraSpawnableComponent::BeginDestroy()
{
    ReleaseHost();
    Super::BeginDestroy();
}

void ULibraSpawnableComponent::OnUnregister()
{
    if (PrivateRibbon && (PrivateRibbon->MaterialPreview || PrivateRibbon->SharedSprite))
    {
        // Retire the scene, its shared Sprite primitives and the Host without
        // events. ReleaseHost advances HostGeneration, so an event drain or
        // frame on the stack (an unregister from a callback) stops safely.
        ReleaseHost();
    }
    Super::OnUnregister();
}

void ULibraSpawnableComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    if (HasPrivateCpuSpriteEventBatch())
    {
        UE_LOG(LogTemp, Warning, TEXT("CPU Sprite topology component destroyed with an unaccepted event batch; events were lost."));
    }
    ReleaseHost();
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}

auto ULibraSpawnableComponent::Play(bool bRestart) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (bPrivateSpriteOperation || HasPrivateCpuSpriteEventBatch() || PrivateCpuSpriteLossId())
    {
        return ELibraRuntimeResult::Busy;
    }
    const auto coordinates = liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre};
    if (!liberafx::validCoordinateBasis(coordinates)) return Report(ELibraRuntimeResult::InvalidArgument);
    if (!IsRegistered()) return Report(ELibraRuntimeResult::NotReady);
    if (!Package) return Report(ELibraRuntimeResult::InvalidArgument);
    if (bStopping) return Report(ELibraRuntimeResult::Busy);
    if ((NativeHost || PrivateRibbon || PrivateSpriteTopology) && !bRestart)
    {
        if (bRootFinished) return Report(ELibraRuntimeResult::NotReady);
        if (PrivateRibbon)
        {
            auto error = FString{};
            // Camera, transform or visibility changes since Pause re-present
            // the retained frame; material or resource changes fail closed.
            if (!PrivateRibbonBindingCurrent(*this, *PrivateRibbon, error) ||
                (PrivateRibbon->SharedSprite && !PrivateRibbon->SharedSprite->RefreshPausedPrivateSharedCpuSprite()))
            {
                LastError = error.IsEmpty() ? TEXT("CPU Ribbon direct playback is no longer authorized, or its shared Sprite presentation changed.") : error;
                ReleaseHost();
                return Report(ELibraRuntimeResult::NotReady);
            }
        }
        if (PrivateSpriteTopology &&
            (!IsValid(Package) || Package != PrivateSpriteTopology->Source.Get() ||
             Package->GetPrivateSpriteTopologyRevision() != PrivateSpriteTopology->SourceRevision ||
             GetWorld() != PrivateSpriteTopology->World.Get() ||
             EffectAxes != PrivateSpriteTopology->Axes || HostUnitsPerMetre != PrivateSpriteTopology->Units ||
             !RenderState || !RenderState->PrivateCpuSpriteMaterialCurrent()))
        {
            LastError = TEXT("CPU Sprite topology package or material changed while paused.");
            ReleaseHost();
            return Report(ELibraRuntimeResult::NotReady);
        }
        bIsPlaying = true;
        SetComponentTickEnabled(true);
        return ELibraRuntimeResult::Ok;
    }
    if (NativeHost || PrivateRibbon || PrivateSpriteTopology)
    {
        auto stopResult = Stop();
        if (stopResult != ELibraRuntimeResult::Ok) return stopResult;
        if (HasPrivateCpuSpriteEventBatch())
        {
            return ELibraRuntimeResult::Busy;
        }
    }

    auto package = liberafx::SpawnablePackage{};
    auto packageBytes = Package->GetPackageBytes();
    if (Package->IsPrivateRibbonColorPreviewOnly() &&
        !(packageBytes.Num() >= 6 && FMemory::Memcmp(packageBytes.GetData(), "LFXP", 4) == 0 &&
          packageBytes[4] == 7 && packageBytes[5] == 0))
    {
        LastError = TEXT("Preview-only CPU Ribbon asset cannot be used for ordinary playback.");
        return Report(ELibraRuntimeResult::UnsupportedBinary);
    }
    if (packageBytes.Num() >= 6 && FMemory::Memcmp(packageBytes.GetData(), "LFXP", 4) == 0 &&
        packageBytes[4] == 7 && packageBytes[5] == 0)
    {
        auto colorPreview = false;
#if WITH_EDITOR
        // The preview toggle permits a preview-only asset; it must not
        // redirect an authored-material package to the diagnostic reader.
        colorPreview = Package->IsPrivateRibbonColorPreviewOnly() && bExperimentalCpuRibbonColorPreview;
#endif
        return PlayPrivateRibbon(colorPreview);
    }
    if (packageBytes.Num() >= 6 && FMemory::Memcmp(packageBytes.GetData(), "LFXP", 4) == 0 &&
        packageBytes[4] == 16 && packageBytes[5] == 0)
    {
        return PlayPrivateCpuSpriteTopology();
    }
    auto result = liberafx::loadSpawnablePackage(packageBytes.GetData(), packageBytes.Num(), package);
    if (result != liberafx::Result::Ok) return Report(ToLibraResult(result));
    LastError.Reset();
    auto rendering = FLibraSpawnableRenderStatePtr(new FLibraSpawnableRenderState(*this));
    if (!rendering->Prepare(package)) return Report(ELibraRuntimeResult::UnsupportedBinary);
    auto options = liberafx::SpawnableHostOptions{};
    options.maxActivePerTemplate = static_cast<std::size_t>(FMath::Max(1, MaxActivePerTemplate));
    options.memoryBudgetBytesPerTemplate = static_cast<std::size_t>(FMath::Max<int64>(1024, MemoryBudgetBytesPerTemplate));
    options.eventCapacity = static_cast<std::size_t>(FMath::Max(1, EventCapacity));
    options.instructionBudget = static_cast<std::size_t>(FMath::Max(1, InstructionBudget));
    auto host = liberafx::host::PlaybackHost{};
    const auto registry = LibraNativeNodeSnapshot();
    const auto projectNodes = registry->ProjectDescriptors();
    if (!registry->policies.IsEmpty())
    {
        options.customNodePolicies.assign(registry->policies.GetData(),
                                          registry->policies.GetData() + registry->policies.Num());
    }
    auto preparedOptions = liberafx::SpawnableHostPoolOptions{};
    preparedOptions.capacity=static_cast<std::size_t>(FMath::Clamp(PreparedHostCapacity,1,1024));
    preparedOptions.preparationWorkers=static_cast<std::size_t>(FMath::Clamp(PreparationWorkers,1,16));
    preparedOptions.host=options;
    preparedOptions.registry = projectNodes.GetData();
    preparedOptions.registryCount = projectNodes.Num();
    result = bUsePreparedHosts ? LibraSharedEffects::Acquire(GetWorld(), packageBytes.GetData(), packageBytes.Num(),
                                                             preparedOptions, host)
                               : liberafx::Result::NotReady;
    if (result==liberafx::Result::NotReady) {
        auto ordinary=std::unique_ptr<liberafx::SpawnableHost>{};
        result=liberafx::SpawnableHost::create(MoveTemp(package),options,projectNodes.GetData(),projectNodes.Num(),ordinary);
        if (result==liberafx::Result::Ok) { host.reset(ordinary.release()); }
    }
    if (result == liberafx::Result::Ok) result = host->setCoordinateBasis(coordinates);
    if (result == liberafx::Result::Ok) result = host->setTimeScale(PlayRate);
    if (result != liberafx::Result::Ok) return Report(ToLibraResult(result));
    NativeHost.Reset(host.release());
    NativeHost.GetDeleter().Pool=host.get_deleter().pool;
    NativeHost.GetDeleter().LeaseSlot=host.get_deleter().lease.slot;
    NativeHost.GetDeleter().LeaseGeneration=host.get_deleter().lease.generation;
#if PLATFORM_WINDOWS
    DebugPackageIdentity = liberafx::host::ExecutionDebugProtocol::programIdentity(packageBytes.GetData(), packageBytes.Num());
#endif
    ++HostGeneration;
    RenderState = MoveTemp(rendering);
    SkeletalPoseState = FLibraSkeletalPoseRuntimePtr(new FLibraSkeletalPoseRuntime());
    if (!SkeletalPoseState->Initialize(*NativeHost, *this))
    {
        ReleaseHost();
        return Report(ELibraRuntimeResult::InvalidArgument);
    }
    bSourceInitialAdvancePending = SkeletalPoseState->HasSources();
    if (bSourceInitialAdvancePending || !NativeHost->package().cpuPrograms.empty())
    {
        PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
    }
    if (!RenderState->Spawn(FGuid{}, 0, 0, 0))
    {
        ReleaseHost();
        return Report(ELibraRuntimeResult::UnsupportedBinary);
    }
    TimeSeconds = 0;
    bRootFinished = false;
    RealTimeSeconds = 0;
    bForceTerminated = false;
    CancelledBatchScopes.Reset();
    bIsPlaying = true;
    SetComponentTickEnabled(true);

    auto* current = NativeHost.Get();
    auto generation = HostGeneration;
    if (bSourceInitialAdvancePending)
    {
        LastResult = ELibraRuntimeResult::Ok;
        return LastResult;
    }
    result = PublishLibraFrameInputs(*current, *this);
    if (result == liberafx::Result::Ok) result = current->advance(0, 0);
    DrainEvents();
    if (HostGeneration != generation) return LastResult;
    if (bForceTerminated) return Report(ELibraRuntimeResult::Ok);
    for (auto attempt = 0; result == liberafx::Result::QueueRejected && attempt < 16; ++attempt)
    {
        result = current->advance(0, 0);
        DrainEvents();
        if (HostGeneration != generation) return LastResult;
        if (bForceTerminated) return Report(ELibraRuntimeResult::Ok);
    }
    if (result != liberafx::Result::Ok)
    {
        if (result != liberafx::Result::QueueRejected)
        {
            ReleaseHost();
        }
        return Report(ToLibraResult(result));
    }
    if (!RefreshRendering()) return LastResult;
    LastResult = ELibraRuntimeResult::Ok;
    return LastResult;
}

auto ULibraSpawnableComponent::PlayPrivateCpuSpriteTopology() -> ELibraRuntimeResult
{
    auto package = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuSpriteTopologyDescriptor{};
    auto error = FString{};
    if (!LibraReadCpuSpriteTopologyPackage(Package->GetPackageBytes(), package, descriptor, error))
    {
        LastError = error;
        return Report(ELibraRuntimeResult::InvalidBinary);
    }
    if (!FMath::IsFinite(PlayRate) || PlayRate < 0 || PlayRate > 1000000 ||
        EventCapacity < 1 || EventCapacity > 4096)
    {
        LastError = TEXT("CPU Sprite topology rate or event capacity is outside its supported bound.");
        return Report(ELibraRuntimeResult::InvalidArgument);
    }
    auto rendering = FLibraSpawnableRenderStatePtr(new FLibraSpawnableRenderState(*this));
    if (!rendering->PreparePrivateCpuSpriteTopology(package) ||
        !rendering->Spawn(FGuid{}, 0, 0, 0))
    {
        return Report(rendering->FailureResult());
    }
    const auto& cpuBytes = package.cpuPrograms;
    const auto particleCapacity = static_cast<std::size_t>(cpuBytes[24]) |
        (static_cast<std::size_t>(cpuBytes[25]) << 8) |
        (static_cast<std::size_t>(cpuBytes[26]) << 16) |
        (static_cast<std::size_t>(cpuBytes[27]) << 24);
    const auto journalCapacity = particleCapacity * 2;
    const auto topologyCapacity = particleCapacity + journalCapacity;
    auto options = liberafx::SpawnableHostOptions{};
    options.maxActivePerTemplate = static_cast<std::size_t>(FMath::Max(1, MaxActivePerTemplate));
    options.memoryBudgetBytesPerTemplate = static_cast<std::size_t>(FMath::Max<int64>(1024, MemoryBudgetBytesPerTemplate));
    options.eventCapacity = static_cast<std::size_t>(EventCapacity);
    options.instructionBudget = static_cast<std::size_t>(FMath::Max(1, InstructionBudget));
    options.cpuTopologyJournal = true;
    options.cpuTopologyJournalCapacityPerSystem = journalCapacity;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyMaxStreamsPerEpoch = 1;
    auto descriptorCount = std::size_t{};
    const auto* descriptors = liberafx::cpuEmitterNodes(descriptorCount);
    auto raw = std::unique_ptr<liberafx::SpawnableHost>{};
    auto status = liberafx::SpawnableHost::create(MoveTemp(package), options, descriptors, descriptorCount, raw);
    const auto basis = liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre};
    if (status == liberafx::Result::Ok)
    {
        status = raw->setCoordinateBasis(basis);
    }
    auto state = FLibraCpuSpriteTopologyStatePtr(new FLibraCpuSpriteTopologyState());
    if (status == liberafx::Result::Ok)
    {
        auto prepared = liberafx::host::PlaybackHost{};
        prepared.reset(raw.release());
        const auto limits = liberafx::topology::CpuRibbonLimits{
            journalCapacity, topologyCapacity, topologyCapacity, 1, 0, 0, 0, 0, 0};
        status = liberafx::topology::CpuRibbonPlayback::createForPreparedHost(prepared, 1, limits, 1, state->Playback);
    }
    if (status != liberafx::Result::Ok)
    {
        LastError = TEXT("CPU Sprite topology shared Host creation failed.");
        return Report(ToLibraResult(status));
    }
    state->Frame = std::make_unique<liberafx::topology::internal::CpuSpriteTopologyFrame>();
    state->Descriptor = descriptor;
    state->Source = Package;
    state->SourceRevision = Package->GetPrivateSpriteTopologyRevision();
    state->World = GetWorld();
    state->Axes = EffectAxes;
    state->Units = HostUnitsPerMetre;
    state->EventCapacity = EventCapacity;
    state->StagedEvents.Reserve(EventCapacity);
    ++HostGeneration;
    LastError.Reset();
    PrivateSpriteTopologyPinnedSource = Package;
    PrivateSpriteTopology = MoveTemp(state);
    RenderState = MoveTemp(rendering);
    TimeSeconds = RealTimeSeconds = 0;
    bRootFinished = bForceTerminated = false;
    bIsPlaying = true;
    LastSimulationBatchSize = 1;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
    SetComponentTickEnabled(true);
    const auto result = AdvancePrivateCpuSpriteTopology(0, 0);
    if (result == ELibraRuntimeResult::Busy && PrivateSpriteTopology)
    {
        LastError = TEXT("CPU Sprite topology initial frame was not admitted.");
        ReleaseHost();
        return Report(result);
    }
    return result;
}

auto ULibraSpawnableComponent::ConfigurePrivateCpuSpriteEventConsumer(UObject* consumer) -> ELibraRuntimeResult
{
    if (!IsInGameThread() || bPrivateSpriteOperation)
    {
        return ELibraRuntimeResult::Busy;
    }
    if (consumer && !IsValid(consumer))
    {
        return ELibraRuntimeResult::InvalidArgument;
    }
    if (bPrivateSpritePullEvents && consumer && PrivateSpriteEventConsumer.Get() != consumer)
    {
        return ELibraRuntimeResult::Busy;
    }
    if (HasPrivateCpuSpriteEventBatch() || PrivateCpuSpriteLossId() || PrivateSpriteTopology || NativeHost || PrivateRibbon)
    {
        return ELibraRuntimeResult::Busy;
    }
    bPrivateSpritePullEvents = consumer != nullptr;
    PrivateSpriteEventConsumer = consumer;
    return ELibraRuntimeResult::Ok;
}

auto ULibraSpawnableComponent::TakePrivateCpuSpriteEventBatch(UObject* consumer,
    FLibraPrivateCpuSpriteEventBatch& batch, bool& hasBatch) -> ELibraRuntimeResult
{
    hasBatch = false;
    if (!IsInGameThread() || bPrivateSpriteOperation)
    {
        return ELibraRuntimeResult::Busy;
    }
    if (!bPrivateSpritePullEvents || !IsValid(consumer) || PrivateSpriteEventConsumer.Get() != consumer)
    {
        return ELibraRuntimeResult::InvalidArgument;
    }
    if (HasPrivateCpuSpriteEventBatch())
    {
        auto* source = PrivateSpriteBatchSource.Get();
        if (bPrivateSpriteBatchInvalid || !IsValid(source) || source != Package ||
            source->GetPrivateSpriteTopologyRevision() != PrivateSpriteBatchSourceRevision ||
            !PrivateSpriteBatchWorld.IsValid() || GetWorld() != PrivateSpriteBatchWorld.Get() ||
            EffectAxes != PrivateSpriteBatchAxes || HostUnitsPerMetre != PrivateSpriteBatchUnits ||
            (PrivateSpriteTopology &&
                (GetWorld() != PrivateSpriteTopology->World.Get() ||
                 EffectAxes != PrivateSpriteTopology->Axes || HostUnitsPerMetre != PrivateSpriteTopology->Units ||
                 !RenderState || !RenderState->PrivateCpuSpriteMaterialCurrent())))
        {
            LastError = TEXT("CPU Sprite topology event batch source or presentation is stale; abandon it explicitly.");
            bPrivateSpriteBatchInvalid = true;
            ReleaseHost();
            LastResult = ELibraRuntimeResult::NotReady;
            return ELibraRuntimeResult::NotReady;
        }
        batch = MoveTemp(PrivateSpriteEventBatch);
        PrivateSpriteEventBatch = {};
        PrivateSpriteBatchSource.Reset();
        PrivateSpriteBatchWorld.Reset();
        PrivateSpriteBatchSourceRevision = 0;
        hasBatch = true;
    }
    return ELibraRuntimeResult::Ok;
}

auto ULibraSpawnableComponent::AbandonPrivateCpuSpriteEventBatch() -> ELibraRuntimeResult
{
    if (!IsInGameThread() || bPrivateSpriteOperation)
    {
        return ELibraRuntimeResult::Busy;
    }
    if (!bPrivateSpritePullEvents)
    {
        return ELibraRuntimeResult::InvalidArgument;
    }
    if (!PrivateSpriteTopology && !HasPrivateCpuSpriteEventBatch() && (NativeHost || PrivateRibbon))
    {
        return ELibraRuntimeResult::UnsupportedBinary;
    }
    const auto hadBatch = HasPrivateCpuSpriteEventBatch();
    if (hadBatch && PrivateCpuSpriteLossId())
    {
        return ELibraRuntimeResult::Busy;
    }
    if (hadBatch)
    {
        RecordPrivateCpuSpriteEventLoss(ELibraPrivateCpuSpriteEventLossReason::Abandoned,
            PrivateSpriteEventBatch.Operation, PrivateSpriteEventBatch.HostGeneration,
            PrivateSpriteEventBatch.BatchId, PrivateSpriteEventBatch.Events.Num(), true);
    }
    ReleaseHost();
    PrivateSpriteEventBatch = {};
    PrivateSpriteBatchSource.Reset();
    PrivateSpriteBatchWorld.Reset();
    PrivateSpriteBatchSourceRevision = 0;
    PrivateSpriteEventConsumer.Reset();
    bPrivateSpritePullEvents = false;
    bPrivateSpriteBatchInvalid = false;
    LastError = hadBatch ? TEXT("CPU Sprite topology event batch was explicitly abandoned, not accepted.")
        : TEXT("CPU Sprite topology pull event profile was explicitly disabled.");
    LastResult = ELibraRuntimeResult::Ok;
    return LastResult;
}

auto ULibraSpawnableComponent::TakePrivateCpuSpriteEventLoss(
    FLibraPrivateCpuSpriteEventLoss& loss, bool& hasLoss) -> ELibraRuntimeResult
{
    hasLoss = false;
    if (!IsInGameThread() || bPrivateSpriteOperation)
    {
        return ELibraRuntimeResult::Busy;
    }
    if (PrivateCpuSpriteLossId())
    {
        loss = PrivateSpriteEventLoss;
        PrivateSpriteEventLoss = {};
        hasLoss = true;
    }
    return ELibraRuntimeResult::Ok;
}

auto ULibraSpawnableComponent::RetirePrivateCpuSpriteEventBatchForTeardown() -> ELibraRuntimeResult
{
    if (!IsInGameThread() || bPrivateSpriteOperation)
    {
        return ELibraRuntimeResult::Busy;
    }
    if (!HasPrivateCpuSpriteEventBatch())
    {
        return ELibraRuntimeResult::Ok;
    }
    if (PrivateCpuSpriteLossId())
    {
        return ELibraRuntimeResult::Busy;
    }
    RecordPrivateCpuSpriteEventLoss(ELibraPrivateCpuSpriteEventLossReason::Teardown,
        PrivateSpriteEventBatch.Operation, PrivateSpriteEventBatch.HostGeneration,
        PrivateSpriteEventBatch.BatchId, PrivateSpriteEventBatch.Events.Num(), true);
    ReleaseHost();
    PrivateSpriteEventBatch = {};
    PrivateSpriteBatchSource.Reset();
    PrivateSpriteBatchWorld.Reset();
    PrivateSpriteBatchSourceRevision = 0;
    return ELibraRuntimeResult::Ok;
}

void ULibraSpawnableComponent::RecordPrivateCpuSpriteEventLoss(
    ELibraPrivateCpuSpriteEventLossReason reason, ELibraPrivateCpuSpriteEventOperation operation,
    uint64 generation, uint64 batchId, int32 knownCount, bool countExact)
{
    if (!bPrivateSpritePullEvents || PrivateSpriteEventLoss.LossId != 0)
    {
        return;
    }
    PrivateSpriteEventLoss.LossId = PrivateSpriteNextLossId++;
    PrivateSpriteEventLoss.HostGeneration = generation;
    PrivateSpriteEventLoss.BatchId = batchId;
    PrivateSpriteEventLoss.Reason = reason;
    PrivateSpriteEventLoss.Operation = operation;
    PrivateSpriteEventLoss.KnownEventCount = knownCount;
    PrivateSpriteEventLoss.bCountExact = countExact;
}

void ULibraSpawnableComponent::InvalidatePrivateCpuSpritePlayback()
{
    check(IsInGameThread());
    if (bPrivateSpriteOperation)
    {
        return;
    }
    if (HasPrivateCpuSpriteEventBatch())
    {
        bPrivateSpriteBatchInvalid = true;
    }
    ReleaseHost();
    LastError = TEXT("CPU Sprite topology playback was invalidated; any pending batch is quarantined.");
    LastResult = ELibraRuntimeResult::NotReady;
}

auto ULibraSpawnableComponent::PreparePrivateCpuSpriteBatch() -> ELibraRuntimeResult
{
    if (!bPrivateSpritePullEvents)
    {
        return ELibraRuntimeResult::Ok;
    }
    if (!PrivateSpriteEventConsumer.IsValid() || PrivateSpriteNextBatchId == MAX_uint64 ||
        PrivateSpriteNextLossId == MAX_uint64)
    {
        LastError = TEXT("CPU Sprite topology batch consumer or batch identity is invalid.");
        return ELibraRuntimeResult::NotReady;
    }
    if (HasPrivateCpuSpriteEventBatch())
    {
        LastError = TEXT("CPU Sprite topology event batch must be taken before playback can continue.");
        return ELibraRuntimeResult::Busy;
    }
    PrivateSpriteEventBatch.Events.Reserve(PrivateSpriteTopology->EventCapacity);
    return ELibraRuntimeResult::Ok;
}

void ULibraSpawnableComponent::CommitPrivateCpuSpriteBatch(TArray<FLibraSpawnableHostEvent>& events,
    ELibraPrivateCpuSpriteEventOperation operation, uint64 generation, uint64 epoch, bool hasEpoch)
{
    if (events.IsEmpty())
    {
        return;
    }
    check(bPrivateSpritePullEvents && !HasPrivateCpuSpriteEventBatch());
    PrivateSpriteEventBatch.HostGeneration = generation;
    PrivateSpriteEventBatch.BatchId = PrivateSpriteNextBatchId++;
    PrivateSpriteEventBatch.TopologyEpoch = epoch;
    PrivateSpriteEventBatch.bHasTopologyEpoch = hasEpoch;
    PrivateSpriteEventBatch.Operation = operation;
    bPrivateSpriteBatchInvalid = false;
    PrivateSpriteBatchSource = PrivateSpriteTopology->Source;
    PrivateSpriteBatchWorld = PrivateSpriteTopology->World;
    PrivateSpriteBatchAxes = PrivateSpriteTopology->Axes;
    PrivateSpriteBatchUnits = PrivateSpriteTopology->Units;
    PrivateSpriteBatchSourceRevision = PrivateSpriteTopology->SourceRevision;
    Swap(PrivateSpriteEventBatch.Events, events);
}

bool ULibraSpawnableComponent::CollectPrivateCpuSpriteEvents(TArray<FLibraSpawnableHostEvent>& events)
{
    if (!PrivateSpriteTopology)
    {
        return false;
    }
    events.Reset();
    for (auto index = 0; index <= PrivateSpriteTopology->EventCapacity; ++index)
    {
        auto source = liberafx::SpawnableHostEvent{};
        auto available = false;
        const auto status = PrivateSpriteTopology->Playback->popEvent(source, available);
        if (status != liberafx::Result::Ok || (available && index == PrivateSpriteTopology->EventCapacity))
        {
            LastError = TEXT("CPU Sprite topology Host events could not be collected atomically.");
            return false;
        }
        if (!available)
        {
            break;
        }
        auto event = FLibraSpawnableHostEvent{};
        event.Kind = static_cast<ELibraSpawnableHostEventKind>(source.kind);
        event.ContainerId = LibraGuid(source.containerId);
        event.InstanceId = static_cast<int64>(source.instanceId);
        event.TimeSeconds = source.time;
        event.Seed = static_cast<int64>(source.seed);
        event.SignalNodeId = LibraGuid(source.signalNodeId);
        if (source.kind < liberafx::SpawnableHostEventKind::Spawn ||
            source.kind > liberafx::SpawnableHostEventKind::ForceTerminated ||
            event.ContainerId.IsValid() || event.InstanceId != 0 ||
            !FMath::IsFinite(event.TimeSeconds))
        {
            LastError = TEXT("CPU Sprite topology produced an unsupported scoped event.");
            return false;
        }
        events.Add(MoveTemp(event));
    }
    auto io = liberafx::NamedIoEvent{};
    auto available = false;
    const auto status = PrivateSpriteTopology->Playback->popGameIoEvent(io, available);
    if (status != liberafx::Result::Ok || available)
    {
        LastError = TEXT("CPU Sprite topology produced an unsupported Game IO event.");
        return false;
    }
    // The existing delegate publishes one event at a time and may destroy or
    // restart the component from a callback. It cannot atomically publish a
    // multi-event frame, so reject it before broadcasting any of its events.
    if (!bPrivateSpritePullEvents && events.Num() > 1)
    {
        LastError = TEXT("CPU Sprite topology cannot atomically publish multiple Host events in one frame.");
        return false;
    }
    return true;
}

auto ULibraSpawnableComponent::AdvancePrivateCpuSpriteTopology(double at, double delta) -> ELibraRuntimeResult
{
    if (bPrivateSpriteOperation)
    {
        return ELibraRuntimeResult::Busy;
    }
    TGuardValue<bool> operationGuard(bPrivateSpriteOperation, true);
    if (!PrivateSpriteTopology || !RenderState)
    {
        return Report(ELibraRuntimeResult::NotReady);
    }
    const auto admission = PreparePrivateCpuSpriteBatch();
    if (admission != ELibraRuntimeResult::Ok)
    {
        if (admission != ELibraRuntimeResult::Busy)
        {
            ReleaseHost();
            return Report(admission);
        }
        LastResult = admission;
        return admission;
    }
    auto& state = *PrivateSpriteTopology;
    if (!IsValid(Package) || Package != state.Source.Get() ||
        Package->GetPrivateSpriteTopologyRevision() != state.SourceRevision ||
        GetWorld() != state.World.Get() || EffectAxes != state.Axes || HostUnitsPerMetre != state.Units ||
        !RenderState->PrivateCpuSpriteMaterialCurrent())
    {
        LastError = TEXT("CPU Sprite topology package, material, world or coordinate basis changed.");
        ReleaseHost();
        return Report(ELibraRuntimeResult::NotReady);
    }
    auto inputs = liberafx::topology::CpuRibbonFrameInputs{};
    inputs.hasTimeScale = true;
    inputs.timeScale = PlayRate;
    inputs.hasQuality = true;
    const auto quality = ReadLibraQualitySnapshot(GFrameCounter, inputs.quality);
    if (quality == liberafx::Result::Busy)
    {
        return ELibraRuntimeResult::Busy;
    }
    if (quality != liberafx::Result::Ok)
    {
        LastError = TEXT("CPU Sprite topology quality snapshot is invalid.");
        ReleaseHost();
        return Report(ToLibraResult(quality));
    }
    state.Frame->valid = false;
    LastError.Reset();
    auto status = state.Playback->advanceWithInputs(at, delta, inputs);
    auto time = liberafx::EffectTimeSnapshot{};
    auto finished = false;
    if (status == liberafx::Result::Ok)
    {
        status = state.Playback->timeSnapshot(time, finished);
    }
    auto legacyEvents = TArray<FLibraSpawnableHostEvent>{};
    auto& events = bPrivateSpritePullEvents ? state.StagedEvents : legacyEvents;
    if (status == liberafx::Result::Ok && !CollectPrivateCpuSpriteEvents(events))
    {
        status = liberafx::Result::UnsupportedBinary;
    }
    if (status == liberafx::Result::Ok && !finished)
    {
        auto stream = liberafx::SpawnableCpuTopologyStream{};
        auto written = std::size_t{}, required = std::size_t{};
        status = state.Playback->copyStreams(&stream, 1, written, required);
        if (status == liberafx::Result::Ok &&
            (written != 1 || required != 1 ||
             FMemory::Memcmp(stream.systemId, state.Descriptor.systemId.data(), 16) != 0))
        {
            status = liberafx::Result::InvalidHandle;
        }
        if (status == liberafx::Result::Ok)
        {
            status = liberafx::topology::internal::captureCpuSpriteTopologyFrame(
                *state.Playback, stream, state.Descriptor.operation, *state.Frame);
        }
        if (status == liberafx::Result::Ok &&
            !RenderState->UpdatePrivateCpuSpriteTopology(time.effectTime, *state.Frame,
                LibraGuid(state.Descriptor.systemId.data())))
        {
            status = liberafx::Result::NotReady;
        }
    }
    if (status != liberafx::Result::Ok)
    {
        RecordPrivateCpuSpriteEventLoss(ELibraPrivateCpuSpriteEventLossReason::OperationFailed,
            ELibraPrivateCpuSpriteEventOperation::Advance, HostGeneration, 0, 0, false);
        if (LastError.IsEmpty())
        {
            LastError = TEXT("CPU Sprite topology frame failed; playback was retired without event publication.");
        }
        ReleaseHost();
        return Report(ToLibraResult(status));
    }
    if (bPrivateSpritePullEvents &&
        (!PrivateSpriteEventConsumer.IsValid() || !IsValid(Package) || Package != state.Source.Get() ||
         Package->GetPrivateSpriteTopologyRevision() != state.SourceRevision ||
         GetWorld() != state.World.Get() || EffectAxes != state.Axes || HostUnitsPerMetre != state.Units ||
         !RenderState || !RenderState->PrivateCpuSpriteMaterialCurrent()))
    {
        LastError = TEXT("CPU Sprite topology consumer or presentation changed before frame commit.");
        RecordPrivateCpuSpriteEventLoss(ELibraPrivateCpuSpriteEventLossReason::OperationFailed,
            ELibraPrivateCpuSpriteEventOperation::Advance, HostGeneration, 0, 0, false);
        ReleaseHost();
        return Report(ELibraRuntimeResult::NotReady);
    }
    state.PendingDelta = 0;
    TimeSeconds = time.effectTime;
    RealTimeSeconds = time.realTime;
    bRootFinished = finished;
    if (bPrivateSpritePullEvents)
    {
        CommitPrivateCpuSpriteBatch(events, ELibraPrivateCpuSpriteEventOperation::Advance,
            HostGeneration, finished ? 0 : state.Frame->epoch, !finished);
    }
    if (finished)
    {
        ReleaseHost();
        bRootFinished = true;
    }
    const auto generation = HostGeneration;
    if (bPrivateSpritePullEvents)
    {
        LastError.Reset();
        LastResult = ELibraRuntimeResult::Ok;
        return LastResult;
    }
    ++EventDrainDepth;
    ON_SCOPE_EXIT { --EventDrainDepth; };
    for (const auto& event : events)
    {
        if (generation != HostGeneration)
        {
            return LastResult;
        }
        OnHostEvent.Broadcast(event);
    }
    if (generation != HostGeneration)
    {
        return LastResult;
    }
    LastError.Reset();
    LastResult = ELibraRuntimeResult::Ok;
    return LastResult;
}

auto ULibraSpawnableComponent::StopPrivateCpuSpriteTopology(bool force) -> ELibraRuntimeResult
{
    if (bPrivateSpriteOperation)
    {
        return ELibraRuntimeResult::Busy;
    }
    TGuardValue<bool> operationGuard(bPrivateSpriteOperation, true);
    if (!PrivateSpriteTopology)
    {
        return ELibraRuntimeResult::NotReady;
    }
    if (bStopping)
    {
        return ELibraRuntimeResult::Busy;
    }
    if (!IsValid(Package) || Package != PrivateSpriteTopology->Source.Get() ||
        Package->GetPrivateSpriteTopologyRevision() != PrivateSpriteTopology->SourceRevision ||
        GetWorld() != PrivateSpriteTopology->World.Get() ||
        EffectAxes != PrivateSpriteTopology->Axes || HostUnitsPerMetre != PrivateSpriteTopology->Units ||
        !RenderState || !RenderState->PrivateCpuSpriteMaterialCurrent())
    {
        LastError = TEXT("CPU Sprite topology stop refused a stale source or presentation.");
        ReleaseHost();
        return Report(ELibraRuntimeResult::NotReady);
    }
    const auto admission = PreparePrivateCpuSpriteBatch();
    if (admission != ELibraRuntimeResult::Ok)
    {
        if (admission != ELibraRuntimeResult::Busy)
        {
            ReleaseHost();
            return Report(admission);
        }
        LastResult = admission;
        return admission;
    }
    TGuardValue<bool> stopping(bStopping, true);
    RenderState.Reset();
    PrivateSpriteTopology->Frame->valid = false;
    const auto status = force ? PrivateSpriteTopology->Playback->forceForPrivateFrame({})
        : PrivateSpriteTopology->Playback->stopForPrivateFrame();
    auto legacyEvents = TArray<FLibraSpawnableHostEvent>{};
    auto& events = bPrivateSpritePullEvents ? PrivateSpriteTopology->StagedEvents : legacyEvents;
    if (status != liberafx::Result::Ok || !CollectPrivateCpuSpriteEvents(events))
    {
        LastError = TEXT("CPU Sprite topology stop failed; the Host was retired without event publication.");
        RecordPrivateCpuSpriteEventLoss(ELibraPrivateCpuSpriteEventLossReason::OperationFailed,
            force ? ELibraPrivateCpuSpriteEventOperation::Force : ELibraPrivateCpuSpriteEventOperation::Stop,
            HostGeneration, 0, 0, false);
        ReleaseHost();
        return Report(status == liberafx::Result::Ok ? ELibraRuntimeResult::UnsupportedBinary : ToLibraResult(status));
    }
    if (bPrivateSpritePullEvents &&
        (!PrivateSpriteEventConsumer.IsValid() || !IsValid(Package) ||
         Package != PrivateSpriteTopology->Source.Get() ||
         Package->GetPrivateSpriteTopologyRevision() != PrivateSpriteTopology->SourceRevision ||
         GetWorld() != PrivateSpriteTopology->World.Get() ||
         EffectAxes != PrivateSpriteTopology->Axes || HostUnitsPerMetre != PrivateSpriteTopology->Units))
    {
        LastError = TEXT("CPU Sprite topology consumer or source changed before stop commit.");
        RecordPrivateCpuSpriteEventLoss(ELibraPrivateCpuSpriteEventLossReason::OperationFailed,
            force ? ELibraPrivateCpuSpriteEventOperation::Force : ELibraPrivateCpuSpriteEventOperation::Stop,
            HostGeneration, 0, 0, false);
        ReleaseHost();
        return Report(ELibraRuntimeResult::NotReady);
    }
    if (bPrivateSpritePullEvents)
    {
        CommitPrivateCpuSpriteBatch(events,
            force ? ELibraPrivateCpuSpriteEventOperation::Force : ELibraPrivateCpuSpriteEventOperation::Stop,
            HostGeneration, 0, false);
    }
    ReleaseHost();
    bRootFinished = force;
    bForceTerminated = force;
    TimeSeconds = RealTimeSeconds = 0;
    const auto generation = HostGeneration;
    if (bPrivateSpritePullEvents)
    {
        LastError.Reset();
        return Report(ELibraRuntimeResult::Ok);
    }
    ++EventDrainDepth;
    ON_SCOPE_EXIT { --EventDrainDepth; };
    for (const auto& event : events)
    {
        if (generation != HostGeneration)
        {
            return LastResult;
        }
        OnHostEvent.Broadcast(event);
    }
    if (generation != HostGeneration)
    {
        return LastResult;
    }
    LastError.Reset();
    return Report(ELibraRuntimeResult::Ok);
}

auto ULibraSpawnableComponent::PlayPrivateRibbon(bool colorPreview) -> ELibraRuntimeResult
{
    auto materialPreview = false;
#if WITH_EDITOR
    materialPreview = !colorPreview && bExperimentalCpuRibbonMaterialPreview &&
        GetWorld() && GetWorld()->WorldType == EWorldType::PIE;
#endif
    if (Package->IsPrivateRibbonColorPreviewOnly() && !colorPreview)
    {
        LastError = TEXT("This CPU Ribbon asset is color-only preview, not authored material. Enable the experimental PIE preview explicitly.");
        return Report(ELibraRuntimeResult::UnsupportedBinary);
    }
    auto package = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    auto* material = static_cast<UMaterialInterface*>(nullptr);
    auto error = FString{};
    if (colorPreview)
    {
#if WITH_EDITOR
        if (!IsValid(PrivateRibbonProjectAuthority) || !GetWorld() ||
            GetWorld()->WorldType != EWorldType::PIE ||
            !Package->LoadPrivateCpuRibbonColorPreview(PrivateRibbonProjectAuthority->ProjectId,
                package, descriptor, error))
        {
            LastError = error.IsEmpty() ? TEXT("CPU Ribbon color-only preview requires a matching PIE project.") : error;
            return Report(ELibraRuntimeResult::UnsupportedBinary);
        }
#else
        LastError = TEXT("CPU Ribbon color-only preview is not available in this build.");
        return Report(ELibraRuntimeResult::UnsupportedBinary);
#endif
    }
    else if (!Package->LoadPrivateCpuRibbon(package, descriptor, material, error) ||
        !Package->IsPrivateRibbonAuthorizedBy(PrivateRibbonProjectAuthority, error))
    {
        LastError = error;
        return Report(ELibraRuntimeResult::UnsupportedBinary);
    }
    if (!package.gameIoPorts.empty() || !package.templates.empty() ||
        !package.destroyRoutes.empty() || !package.signalRoutes.empty() || package.hasChildDeferredSignals)
    {
        LastError = TEXT("Private CPU Ribbon supports one root and no Game IO, child or routed scopes.");
        return Report(ELibraRuntimeResult::UnsupportedBinary);
    }
    if (descriptor.sharedSprite && (colorPreview || descriptor.trailEnabled ||
        descriptor.mode != liberafx::topology::RibbonMode::Single || !descriptor.profileKeys.empty()))
    {
        LastError = TEXT("CPU Ribbon with a shared Sprite plays only in a cooked Game or the explicit PIE material preview; color preview, trail, Cross and profiles are unsupported.");
        return Report(ELibraRuntimeResult::UnsupportedBinary);
    }
    // Prepared before the package is moved into Core. The Sprite consumer
    // reads the same CPU programs with the Sprite-only render scene and never
    // simulates; it only receives the Ribbon frame's particle snapshot.
    auto sharedSprite = TUniquePtr<FLibraSpawnableRenderState>{};
    if (descriptor.sharedSprite)
    {
        auto spritePackage = package;
        spritePackage.rootRenderConfiguration.assign(descriptor.spriteScene.begin(), descriptor.spriteScene.end());
        sharedSprite = MakeUnique<FLibraSpawnableRenderState>(*this);
        if (materialPreview)
        {
            sharedSprite->AllowPrivateSharedCpuSpritePiePreview();
        }
        LastError.Reset();
        if (!sharedSprite->PreparePrivateSharedCpuSprite(spritePackage) ||
            !sharedSprite->Spawn(FGuid{}, 0, 0, 0))
        {
            const auto failure = sharedSprite->FailureResult();
            LastError = TEXT("CPU Ribbon shared Sprite renderer or material could not be prepared: ") + LastError;
            return Report(failure == ELibraRuntimeResult::Ok ? ELibraRuntimeResult::UnsupportedBinary : failure);
        }
    }
    const auto converted = FUTF8ToTCHAR(descriptor.materialBinding.data(),
        static_cast<int32>(descriptor.materialBinding.size()));
    const auto binding = FString(converted.Length(), converted.Get());
    auto* materialAuthority = Package->GetPrivateRibbonAuthority();
    auto approvedDigest = FString{};
    auto materialResolver = TUniquePtr<FLibraSpawnableRenderState>{};
    if (!colorPreview)
    {
        materialResolver = MakeUnique<FLibraSpawnableRenderState>(*this);
        auto* resolved = static_cast<UMaterialInterface*>(nullptr);
        if (!materialResolver->ResolvePrivateRibbonMaterial(binding, resolved, material) || resolved != material)
        {
            LastError = TEXT("CPU Ribbon resolved material differs from its approved import authority.");
            return Report(ELibraRuntimeResult::InvalidValueType);
        }
        if (!PrivateRibbonMaterialReady(*this, *material))
        {
            LastError = TEXT("CPU Ribbon material shader is not ready or its domain is unsupported.");
            return Report(ELibraRuntimeResult::NotReady);
        }
        // PIE may still be compiling the Sprite material; never start one half.
        auto* spriteMaterial = sharedSprite ? sharedSprite->GetPrivateCpuSpriteMaterial() : nullptr;
        if (sharedSprite && (!spriteMaterial || !PrivateRibbonMaterialReady(*this, *spriteMaterial)))
        {
            LastError = TEXT("CPU Ribbon shared Sprite material shader is not ready.");
            return Report(ELibraRuntimeResult::NotReady);
        }
        if (Package->GetPrivateRibbonContract() !=
            ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1 ||
            !IsValid(materialAuthority))
        {
            LastError = TEXT("CPU Ribbon direct material mapping is missing.");
            return Report(ELibraRuntimeResult::UnsupportedBinary);
        }
        if (!materialPreview && !PrivateRibbonProjectAuthority->AuthorizesCpuDirectArtifact(
                LibraGuid(descriptor.projectId.data()), LibraGuid(descriptor.systemId.data()),
                LibraGuid(descriptor.rendererId.data()), LibraGuid(descriptor.materialResourceId.data()),
                Package, Package->GetPrivateRibbonSha256(), approvedDigest, error))
        {
            LastError = error.IsEmpty() ? TEXT("CPU Ribbon direct material or independent artifact approval is missing.") : error;
            return Report(ELibraRuntimeResult::UnsupportedBinary);
        }
        if (!materialPreview && (GIsEditor || !FPlatformProperties::RequiresCookedData() ||
            !Package->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
            !PrivateRibbonProjectAuthority->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
            !materialAuthority->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
            !material->GetOutermost()->HasAnyPackageFlags(PKG_Cooked)))
        {
            LastError = TEXT("CPU Ribbon direct playback requires an explicitly approved immutable cooked host.");
            return Report(ELibraRuntimeResult::NotReady);
        }
    }

    auto transform = FMatrix::Identity;
    auto visible = false;
    if (!PrivateRibbonTransform(*this, transform, visible) ||
        !FMath::IsFinite(PlayRate) || PlayRate < 0 || PlayRate > 1000000)
    {
        LastError = TEXT("CPU Ribbon transform or playback rate is invalid.");
        return Report(ELibraRuntimeResult::InvalidArgument);
    }
    auto state = FLibraCpuRibbonComponentStatePtr(new FLibraCpuRibbonComponentState());
    state->MaterialResolver = MoveTemp(materialResolver);
#if WITH_EDITOR
    if (colorPreview)
    {
        auto* viewport = GetWorld()->GetGameViewport();
        if (!viewport || !viewport->GetGameViewportWidget().IsValid())
        {
            LastError = TEXT("CPU Ribbon color-only preview requires a PIE viewport for its diagnostic banner.");
            return Report(ELibraRuntimeResult::NotReady);
        }
        state->PreviewViewport = viewport;
        state->PreviewBadge = SNew(SOverlay)
            .Visibility(EVisibility::HitTestInvisible)
            + SOverlay::Slot()
            .HAlign(HAlign_Center)
            .VAlign(VAlign_Top)
            [
                SNew(SBorder)
                .Padding(FMargin(12.0f, 6.0f))
                .BorderBackgroundColor(FLinearColor(0.06f, 0.06f, 0.06f, 0.95f))
                [
                    SNew(STextBlock)
                    .ColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.85f, 0.15f, 1.0f)))
                    .Text(NSLOCTEXT("LibraFx", "CpuRibbonColorPreviewBanner",
                        "CPU RIBBON: VERTEX COLOR ONLY - NOT AUTHOR MATERIAL\n"
                        "\u9802\u70b9\u8272\u306e\u307f\u30fb\u5b9f\u7d20\u6750\u3067\u306f\u3042\u308a\u307e\u305b\u3093"))
                ]
            ];
        viewport->AddViewportWidgetContent(state->PreviewBadge.ToSharedRef(), MAX_int32);
        if (!state->PreviewBadge->GetParentWidget().IsValid())
        {
            LastError = TEXT("CPU Ribbon color-only preview diagnostic banner could not be attached.");
            return Report(ELibraRuntimeResult::NotReady);
        }
    }
#endif
    auto options = liberafx::SpawnableHostOptions{};
    options.maxActivePerTemplate = static_cast<std::size_t>(FMath::Max(1, MaxActivePerTemplate));
    options.memoryBudgetBytesPerTemplate = static_cast<std::size_t>(FMath::Max<int64>(1024, MemoryBudgetBytesPerTemplate));
    options.eventCapacity = static_cast<std::size_t>(FMath::Max(1, EventCapacity));
    options.instructionBudget = static_cast<std::size_t>(FMath::Max(1, InstructionBudget));
    options.cpuTopologyJournal = true;
    options.cpuTopologyJournalCapacityPerSystem = 1024;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyMaxStreamsPerEpoch = 1;
    const auto basis = liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre};
    const auto profiled = !descriptor.profileKeys.empty();
    const auto vertexCapacity = profiled ? 10240 : 1024;
    const auto indexCapacity = profiled ? 30720 : 3072;
    const auto limits = liberafx::topology::CpuRibbonLimits{1024, 256, 256, 8, 256, 512, 256,
        static_cast<std::size_t>(vertexCapacity), static_cast<std::size_t>(indexCapacity),
        profiled ? liberafx::topology::internal::cpuRibbonProfileMaxKeys : 0, profiled ? 512u : 0u};
    const auto status = liberafx::topology::CpuRibbonCpuConsumer::createWithCoordinateBasis(
        MoveTemp(package), options, basis, descriptor.relation, limits, 1,
        vertexCapacity, indexCapacity, state->Consumer);
    if (status != liberafx::Result::Ok)
    {
        LastError = TEXT("CPU Ribbon private Host creation failed.");
        return Report(ToLibraResult(status));
    }
    if (descriptor.trailEnabled)
    {
        const auto trailStatus = state->Consumer->configureTrail(descriptor.trailMaxParticles,
            descriptor.trailMaxPoints, descriptor.trailMinDistance);
        if (trailStatus != liberafx::Result::Ok)
        {
            LastError = TEXT("CPU Trail history configuration failed.");
            return Report(ToLibraResult(trailStatus));
        }
    }
    state->Scene = MakeUnique<FLibraCpuRibbonSceneRenderer>();
    auto approval = FLibraPrivateCpuRibbonMaterialApproval{};
    if (!materialPreview)
    {
        approval.Revision = 1;
        approval.Epoch = CreatePrivateCpuRibbonApprovalEpoch(approval.Revision);
        if (!approval.Epoch)
        {
            LastError = TEXT("CPU Ribbon direct approval epoch could not be created.");
            return Report(ELibraRuntimeResult::NotReady);
        }
    }
    auto sceneCreated = false;
    if (colorPreview)
    {
#if WITH_EDITOR
        sceneCreated = state->Scene->CreateColorPreview(*this, Package, PrivateRibbonProjectAuthority,
            approval.Epoch, vertexCapacity, indexCapacity, error);
#endif
    }
    else if (materialPreview)
    {
#if WITH_EDITOR
        sceneCreated = state->Scene->CreateMaterialPreview(*this, *material, vertexCapacity, indexCapacity, error);
#endif
    }
    else
    {
        approval.ProjectId = LibraGuid(descriptor.projectId.data());
        approval.MaterialResourceId = LibraGuid(descriptor.materialResourceId.data());
        approval.MaterialStateId = material->GetMaterial()->StateId;
        approval.BindingValue = binding;
        approval.Contract = TEXT("unreal.cpu-unlit-translucent-rgba-uv0-v1");
        approval.ApprovedArtifactSha256 = approvedDigest;
        approval.HostAdmission = ELibraPrivateCpuRibbonHostAdmission::TrustedImmutableCookedV1;
        approval.SourceOwner = Package;
        approval.ProjectAuthority = PrivateRibbonProjectAuthority;
        approval.Authority = materialAuthority;
        approval.Material = material;
        sceneCreated = state->Scene->CreateDirect(*this, approval, vertexCapacity, indexCapacity, error);
    }
    if (!sceneCreated)
    {
        LastError = error.IsEmpty() ? TEXT("CPU Ribbon direct scene registration failed.") : error;
        return Report(ELibraRuntimeResult::NotReady);
    }
    state->SharedSprite = MoveTemp(sharedSprite);
    state->Descriptor = MoveTemp(descriptor);
    state->Source = Package;
    state->ProjectAuthority = PrivateRibbonProjectAuthority;
    state->Material = material;
    state->ColorPreview = colorPreview;
    state->MaterialPreview = materialPreview;
    state->World = GetWorld();
    state->PackageSha256 = Package->GetPrivateRibbonSha256();
    state->MaterialBinding = binding;
    state->Axes = EffectAxes;
    state->Units = HostUnitsPerMetre;
    state->EventCapacity = FMath::Max(1, EventCapacity);
    // Core's private draw descriptor requires a nonzero local token. In
    // color-only preview it is NOT a resolved or rendered material; the
    // explicitly selected diagnostic shader ignores the authored binding.
    state->Draw.material.value = 1;
    ++HostGeneration;
    PrivateRibbonPinnedSource = Package;
    PrivateRibbonPinnedProject = PrivateRibbonProjectAuthority;
    PrivateRibbonPinnedMaterial = material;
    PrivateRibbon = MoveTemp(state);
    LastError.Reset();
    TimeSeconds = RealTimeSeconds = 0;
    bRootFinished = bForceTerminated = false;
    bIsPlaying = true;
    SetComponentTickEnabled(true);
    const auto initialResult = AdvancePrivateRibbon(0, 0);
    if (initialResult == ELibraRuntimeResult::Busy && PrivateRibbon)
    {
        LastError = TEXT("CPU Ribbon initial frame could not be admitted; playback was stopped.");
        ReleaseHost();
        return Report(initialResult);
    }
    return initialResult;
}

auto ULibraSpawnableComponent::AdvancePrivateRibbon(double at, double delta) -> ELibraRuntimeResult
{
    if (!PrivateRibbon)
    {
        return Report(ELibraRuntimeResult::NotReady);
    }
    auto generation = HostGeneration;
    auto transform = FMatrix::Identity;
    auto visible = false;
    auto error = FString{};
    if (!PrivateRibbonBindingCurrent(*this, *PrivateRibbon, error) ||
        EffectAxes != PrivateRibbon->Axes || HostUnitsPerMetre != PrivateRibbon->Units ||
        !PrivateRibbonTransform(*this, transform, visible))
    {
        LastError = error.IsEmpty() ? TEXT("CPU Ribbon authority, material or transform changed.") : error;
        ReleaseHost();
        return Report(ELibraRuntimeResult::NotReady);
    }
    auto inputs = liberafx::topology::CpuRibbonFrameInputs{};
    inputs.hasTimeScale = true;
    inputs.timeScale = PlayRate;
    inputs.hasQuality = true;
    const auto quality = ReadLibraQualitySnapshot(GFrameCounter, inputs.quality);
    if (quality == liberafx::Result::Busy)
    {
        return ELibraRuntimeResult::Busy;
    }
    auto retryable = false;
    const auto status = PrivateRibbon->Scene->Advance(*PrivateRibbon->Consumer,
        PrivateRibbon->Descriptor.systemId.data(), PrivateRibbon->Descriptor.widthScale, PrivateRibbon->Descriptor.mode,
        PrivateRibbon->Descriptor.profileKeys, PrivateRibbon->Descriptor.waveEnabled, PrivateRibbon->Descriptor.wave,
        PrivateRibbon->Draw, inputs, at, delta, transform, visible, retryable, PrivateRibbon->SharedSprite.Get());
    if (status != liberafx::Result::Ok)
    {
        if (retryable)
        {
            return ToLibraResult(status);
        }
        LastError = PrivateRibbon->Scene->GetDirectError();
        if (LastError.IsEmpty())
        {
            LastError = TEXT("CPU Ribbon frame failed; playback was stopped.");
        }
        ReleaseHost();
        return Report(ToLibraResult(status));
    }
    if (PrivateRibbon->InitialPending)
    {
        PrivateRibbon->InitialPending = false;
    }
    else
    {
        PrivateRibbon->PendingDelta = 0;
    }
    auto time = liberafx::EffectTimeSnapshot{};
    auto finished = false;
    const auto timeStatus = PrivateRibbon->Consumer->timeSnapshot(time, finished);
    if (timeStatus != liberafx::Result::Ok)
    {
        LastError = TEXT("CPU Ribbon clock could not be read.");
        ReleaseHost();
        return Report(ToLibraResult(timeStatus));
    }
    TimeSeconds = time.effectTime;
    RealTimeSeconds = time.realTime;
    if (!DrainPrivateRibbonEvents() || HostGeneration != generation)
    {
        return LastResult;
    }
    bRootFinished = finished;
    if (finished)
    {
        // The last detached copy is independent of Core. Stop admission and
        // retire the scene/Host after event delivery, without retaining a
        // hidden primitive or its material indefinitely.
        ReleaseHost();
        bRootFinished = true;
    }
    LastResult = ELibraRuntimeResult::Ok;
    return LastResult;
}

bool ULibraSpawnableComponent::DrainPrivateRibbonEvents()
{
    if (!PrivateRibbon)
    {
        return false;
    }
    auto consumer = PrivateRibbon->Consumer;
    const auto generation = HostGeneration;
    auto events = TArray<FLibraSpawnableHostEvent>{};
    const auto eventCapacity = PrivateRibbon->EventCapacity;
    for (auto count = 0; count <= eventCapacity; ++count)
    {
        auto event = liberafx::SpawnableHostEvent{};
        auto serial = std::uint64_t{};
        auto available = false;
        const auto status = consumer->peekHostEvent(event, serial, available);
        if (status != liberafx::Result::Ok || (available && count == eventCapacity))
        {
            LastError = TEXT("CPU Ribbon Host event delivery failed.");
            ReleaseHost();
            Report(status == liberafx::Result::Ok ? ELibraRuntimeResult::InsufficientWork : ToLibraResult(status));
            return false;
        }
        if (!available)
        {
            break;
        }
        auto translated = FLibraSpawnableHostEvent{};
        translated.Kind = static_cast<ELibraSpawnableHostEventKind>(event.kind);
        translated.ContainerId = LibraGuid(event.containerId);
        translated.InstanceId = static_cast<int64>(event.instanceId);
        translated.TimeSeconds = event.time;
        translated.Seed = static_cast<int64>(event.seed);
        translated.SignalNodeId = LibraGuid(event.signalNodeId);
        if (consumer->acknowledgeHostEvent(serial) != liberafx::Result::Ok)
        {
            LastError = TEXT("CPU Ribbon Host event acknowledgement failed.");
            ReleaseHost();
            Report(ELibraRuntimeResult::NotReady);
            return false;
        }
        events.Add(MoveTemp(translated));
    }
    auto io = liberafx::NamedIoEvent{};
    auto serial = std::uint64_t{};
    auto available = false;
    const auto ioStatus = consumer->peekGameIoEvent(io, serial, available);
    if (ioStatus != liberafx::Result::Ok || available)
    {
        LastError = TEXT("CPU Ribbon produced an unsupported Game IO event.");
        ReleaseHost();
        Report(ioStatus == liberafx::Result::Ok ? ELibraRuntimeResult::UnsupportedBinary : ToLibraResult(ioStatus));
        return false;
    }
    ++EventDrainDepth;
    ON_SCOPE_EXIT { --EventDrainDepth; };
    for (const auto& event : events)
    {
        if (HostGeneration != generation)
        {
            return false;
        }
        OnHostEvent.Broadcast(event);
    }
    return HostGeneration == generation;
}

auto ULibraSpawnableComponent::StopPrivateRibbon(bool force) -> ELibraRuntimeResult
{
    if (!PrivateRibbon)
    {
        return ELibraRuntimeResult::NotReady;
    }
    if (bStopping)
    {
        return ELibraRuntimeResult::Busy;
    }
    TGuardValue<bool> stopping(bStopping, true);
    auto consumer = PrivateRibbon->Consumer;
    const auto generation = HostGeneration;
    PrivateRibbon->Scene->Remove();
    if (PrivateRibbon->SharedSprite)
    {
        PrivateRibbon->SharedSprite->RetirePrivateSharedCpuSprites();
    }
    const auto status = force ? consumer->forceTerminate({}) : consumer->stop();
    if (status != liberafx::Result::Ok)
    {
        LastError = TEXT("CPU Ribbon stop failed; the private Host was retired.");
        ReleaseHost();
        return Report(ToLibraResult(status));
    }
    if (!DrainPrivateRibbonEvents() || HostGeneration != generation)
    {
        return LastResult;
    }
    ReleaseHost();
    bRootFinished = force;
    bForceTerminated = force;
    TimeSeconds = RealTimeSeconds = 0;
    LastError.Reset();
    return Report(ELibraRuntimeResult::Ok);
}

void ULibraSpawnableComponent::Pause()
{
    check(IsInGameThread());
    if (bPrivateSpriteOperation)
    {
        LastResult = ELibraRuntimeResult::Busy;
        return;
    }
    bIsPlaying = false;
    SetComponentTickEnabled(DebugJobPending() || PrivateRibbon.IsValid() || PrivateSpriteTopology.IsValid());
}

void ULibraSpawnableComponent::Deactivate()
{
    if (IsPrivateCpuRibbonMaterialPreviewActive() || IsPrivateCpuRibbonSharedSpriteActive())
    {
        // Deactivation disables the tick that validates the preview's or the
        // shared Ribbon/Sprite's material and source, so remove the draws
        // before that can happen. Activate does not restart; Play does.
        Stop();
    }
    Super::Deactivate();
}

auto ULibraSpawnableComponent::RequestNaturalEnd() -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (PrivateRibbon || PrivateSpriteTopology) return Report(ELibraRuntimeResult::UnsupportedBinary);
    if (!NativeHost) return Report(ELibraRuntimeResult::NotReady);
#if PLATFORM_WINDOWS
    if (DebugState) {
        if (EventDrainDepth) return ELibraRuntimeResult::Busy;
        auto request = liberafx::host::SpawnableDebugJob::Request{};
        request.operation = liberafx::host::SpawnableDebugOperation::NaturalEnd;
        auto result = DebugState->Submit(request);
        if (result == liberafx::Result::Ok) SetComponentTickEnabled(true);
        return ToLibraResult(result);
    }
#endif
    auto generation = HostGeneration;
    auto result = NativeHost->requestNaturalEnd();
    DrainEvents();
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLibraResult(result));
}

auto ULibraSpawnableComponent::ForceTerminate() -> ELibraRuntimeResult
{
    return ForceTerminateScope(FGuid{}, 0, true);
}

auto ULibraSpawnableComponent::ForceTerminateChild(FGuid containerId, int64 instanceId) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!containerId.IsValid() || instanceId == 0) return Report(ELibraRuntimeResult::InvalidArgument);
    return ForceTerminateScope(containerId, instanceId, false);
}

auto ULibraSpawnableComponent::ForceTerminateScope(FGuid containerId, int64 instanceId,
    bool wholeEffect) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (bPrivateSpriteOperation || HasPrivateCpuSpriteEventBatch() || PrivateCpuSpriteLossId())
    {
        return ELibraRuntimeResult::Busy;
    }
    if (PrivateRibbon)
    {
        return wholeEffect ? StopPrivateRibbon(true) : Report(ELibraRuntimeResult::UnsupportedBinary);
    }
    if (PrivateSpriteTopology)
    {
        return wholeEffect ? StopPrivateCpuSpriteTopology(true) : Report(ELibraRuntimeResult::UnsupportedBinary);
    }
    if (!NativeHost) return Report(ELibraRuntimeResult::NotReady);
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    auto scope = liberafx::SpawnableScope{};
    if (!wholeEffect)
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LibraNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    auto generation = HostGeneration;
    auto result = liberafx::Result::QueueRejected;
    for (auto attempt = 0; attempt < 16; ++attempt)
    {
        result = NativeHost->forceTerminate(scope);
        if (result == liberafx::Result::Ok)
        {
            // A reentrant drain may already have popped a retired target's
            // notice. Duplicate native force need not emit another event, but
            // its adapter snapshot must still be retired now.
            if (wholeEffect)
            {
                bForceTerminated = bRootFinished = true;
                bIsPlaying = false;
                SetComponentTickEnabled(false);
                RenderState.Reset();
            }
            else
            {
                CancelledBatchScopes.FindOrAdd(containerId).Add(instanceId);
                if (RenderState) RenderState->Stop(containerId, instanceId);
            }
        }
        if (HostGeneration != generation) return LastResult;
        DrainEvents(); // releases render/GPU state before broadcasting kind 5
        if (HostGeneration != generation) return LastResult;
        if (result != liberafx::Result::QueueRejected) break;
    }
    return Report(ToLibraResult(result));
}

auto ULibraSpawnableComponent::NotifyEndRequest(FGuid userSignalNodeId) -> ELibraRuntimeResult
{
    return NotifyEndRequestScope(FGuid{}, 0, userSignalNodeId, true);
}

auto ULibraSpawnableComponent::NotifyChildEndRequest(FGuid containerId, int64 instanceId,
    FGuid userSignalNodeId) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!containerId.IsValid() || instanceId == 0) return Report(ELibraRuntimeResult::InvalidArgument);
    return NotifyEndRequestScope(containerId, instanceId, userSignalNodeId, false);
}

auto ULibraSpawnableComponent::NotifyEndRequestScope(FGuid containerId, int64 instanceId,
    FGuid userSignalNodeId, bool wholeEffect) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (PrivateRibbon || PrivateSpriteTopology) return Report(ELibraRuntimeResult::UnsupportedBinary);
    if (!NativeHost) return Report(ELibraRuntimeResult::NotReady);
    if (!userSignalNodeId.IsValid()) return Report(ELibraRuntimeResult::InvalidArgument);
    auto scope = liberafx::SpawnableScope{};
    if (!wholeEffect)
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LibraNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    uint8 nodeBytes[16]{};
    LibraNodeIdBytes(userSignalNodeId, nodeBytes);
#if PLATFORM_WINDOWS
    if (DebugState) {
        if (EventDrainDepth) return ELibraRuntimeResult::Busy;
        auto request = liberafx::host::SpawnableDebugJob::Request{};
        request.operation = liberafx::host::SpawnableDebugOperation::NotifyEnd;
        request.scope = scope;
        FMemory::Memcpy(request.node.data(), nodeBytes, 16);
        auto result = DebugState->Submit(request);
        if (result == liberafx::Result::Ok) SetComponentTickEnabled(true);
        return ToLibraResult(result);
    }
#endif
    auto generation = HostGeneration;
    auto result = NativeHost->notifyEndRequest(scope, nodeBytes);
    DrainEvents();
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLibraResult(result));
}

auto ULibraSpawnableComponent::Stop() -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (bPrivateSpriteOperation || HasPrivateCpuSpriteEventBatch() || PrivateCpuSpriteLossId())
    {
        return ELibraRuntimeResult::Busy;
    }
    if (PrivateRibbon) return StopPrivateRibbon(false);
    if (PrivateSpriteTopology) return StopPrivateCpuSpriteTopology(false);
    if (!NativeHost)
    {
        bIsPlaying = false;
        SetComponentTickEnabled(false);
        return ELibraRuntimeResult::Ok;
    }
    if (bStopping) return ELibraRuntimeResult::Busy;
    TGuardValue<bool> stopping(bStopping, true);
    ReleaseDebugger();
    if (bForceTerminated)
    {
        ReleaseHost();
        bForceTerminated = bRootFinished = false;
        TimeSeconds = 0;
        RealTimeSeconds = 0;
        return Report(ELibraRuntimeResult::Ok);
    }
    auto* current = NativeHost.Get();
    auto generation = HostGeneration;
    auto result = liberafx::Result::QueueRejected;
    for (auto attempt = 0; result == liberafx::Result::QueueRejected && attempt < 16; ++attempt)
    {
        result = current->stop();
        DrainEvents();
        if (HostGeneration != generation) return LastResult;
    }
    if (result != liberafx::Result::Ok) return Report(ToLibraResult(result));
    ReleaseHost();
    bIsPlaying = false;
    bRootFinished = false;
    TimeSeconds = 0;
    RealTimeSeconds = 0;
    SetComponentTickEnabled(false);
    LastResult = ELibraRuntimeResult::Ok;
    return LastResult;
}

auto ULibraSpawnableComponent::DispatchSignal(FGuid nodeId) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (PrivateRibbon || PrivateSpriteTopology) return Report(ELibraRuntimeResult::UnsupportedBinary);
    if (!NativeHost) return Report(ELibraRuntimeResult::NotReady);
    if (!nodeId.IsValid()) return Report(ELibraRuntimeResult::InvalidArgument);
    auto generation = HostGeneration;
    uint8 bytes[16]{};
    LibraNodeIdBytes(nodeId, bytes);
#if PLATFORM_WINDOWS
    if (DebugState) {
        if (EventDrainDepth) return ELibraRuntimeResult::Busy;
        auto request = liberafx::host::SpawnableDebugJob::Request{};
        request.operation = liberafx::host::SpawnableDebugOperation::Signal;
        FMemory::Memcpy(request.node.data(), bytes, 16);
        auto result = DebugState->Submit(request);
        if (result == liberafx::Result::Ok) SetComponentTickEnabled(true);
        return ToLibraResult(result);
    }
#endif
    auto result = NativeHost->dispatchSignal(bytes);
    DrainEvents();
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLibraResult(result));
}

auto ULibraSpawnableComponent::FireGameSignal(const FString& name) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (PrivateRibbon || PrivateSpriteTopology) return Report(ELibraRuntimeResult::UnsupportedBinary);
    if (!NativeHost) return Report(ELibraRuntimeResult::NotReady);
    if (name.IsEmpty()) return Report(ELibraRuntimeResult::InvalidArgument);
    auto generation = HostGeneration;
    auto utf8Name = FTCHARToUTF8(*name);
#if PLATFORM_WINDOWS
    if (DebugState) {
        if (EventDrainDepth) return ELibraRuntimeResult::Busy;
        auto request = liberafx::host::SpawnableDebugJob::Request{};
        if (static_cast<size_t>(utf8Name.Length()) >= request.name.size()) return ELibraRuntimeResult::InvalidArgument;
        request.operation = liberafx::host::SpawnableDebugOperation::GameSignal;
        FMemory::Memcpy(request.name.data(), utf8Name.Get(), utf8Name.Length());
        auto result = DebugState->Submit(request);
        if (result == liberafx::Result::Ok) SetComponentTickEnabled(true);
        return ToLibraResult(result);
    }
#endif
    auto result = NativeHost->fireGameSignal(utf8Name.Get());
    DrainEvents();
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLibraResult(result));
}

auto ULibraSpawnableComponent::SetGameProperty(const FString& name, const TArray<double>& values) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (PrivateRibbon || PrivateSpriteTopology) return Report(ELibraRuntimeResult::UnsupportedBinary);
    if (!NativeHost) return Report(ELibraRuntimeResult::NotReady);
    if (name.IsEmpty() || values.IsEmpty()) return Report(ELibraRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    auto utf8Name = FTCHARToUTF8(*name);
    return Report(ToLibraResult(NativeHost->setGameProperty(utf8Name.Get(), values.GetData(), values.Num())));
}

FMatrix ULibraSpawnableComponent::EffectToHostMatrix() const
{
    const auto coordinates = NativeHost ? NativeHost->coordinateBasis() :
        liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre};
    auto lanes = std::array<double, 16>{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    if (liberafx::convertCoordinates(coordinates, liberafx::SpatialValueKind::CanonicalDrawTransform,
        true, lanes.data(), lanes.size(), lanes.data()) != liberafx::Result::Ok) return FMatrix::Identity;
    auto matrix = FMatrix::Identity;
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix.M[column][row] = lanes[row * 4 + column];
    return matrix;
}

auto ULibraSpawnableComponent::SetGameBoolProperty(const FString& name, bool value) -> ELibraRuntimeResult
{
    return SetGameProperty(name, TArray<double>{value ? 1.0 : 0.0});
}

auto ULibraSpawnableComponent::SetOwnerMatrix(const TArray<double>& values) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (PrivateSpriteTopology) return Report(ELibraRuntimeResult::UnsupportedBinary);
    if (!NativeHost) return Report(ELibraRuntimeResult::NotReady);
    if (values.Num() != 16) return Report(ELibraRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    return Report(ToLibraResult(NativeHost->setOwnerMatrix(values.GetData(), values.Num())));
}

auto ULibraSpawnableComponent::SetTimeScale(double ratio) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!FMath::IsFinite(ratio) || ratio < 0 || ratio > 1000000) return Report(ELibraRuntimeResult::InvalidArgument);
    if ((PrivateRibbon && PrivateRibbon->PendingDelta > 0) ||
        (PrivateSpriteTopology && PrivateSpriteTopology->PendingDelta > 0))
        return Report(ELibraRuntimeResult::Busy);
    if (NativeHost) {
        const auto result = NativeHost->setTimeScale(ratio);
        if (result != liberafx::Result::Ok) return Report(ToLibraResult(result));
    }
    PlayRate = ratio;
    return Report(ELibraRuntimeResult::Ok);
}

auto ULibraSpawnableComponent::SetNodeParameter(const FGuid& containerId, const FGuid& nodeId,
    uint32 inputSlot, uint32 component, bool isInt32, int32 intValue, double floatValue) -> ELibraRuntimeResult
{
    if (!nodeId.IsValid()) return ELibraRuntimeResult::InvalidArgument;
    auto update = liberafx::host::ParameterDeltaUpdate{};
    if (containerId.IsValid()) LibraNodeIdBytes(containerId, update.containerId);
    LibraNodeIdBytes(nodeId, update.nodeId);
    update.inputSlot = inputSlot;
    update.component = component;
    update.isInt32 = isInt32;
    update.intValue = intValue;
    update.floatValue = floatValue;
    return SetNodeParameters(&update, 1);
}

auto ULibraSpawnableComponent::SetNodeParameters(
    const liberafx::host::ParameterDeltaUpdate* updates, std::size_t updateCount) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!updates && updateCount != 0) return ELibraRuntimeResult::InvalidArgument;
    if (PrivateSpriteTopology) return ELibraRuntimeResult::UnsupportedBinary;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    auto* current = NativeHost.Get();
    auto generation = HostGeneration;
    auto result = current->setNodeParameters(updates, updateCount);
    if (result != liberafx::Result::Ok) return Report(ToLibraResult(result));
    if (!bIsPlaying)
    {
        result = current->advance(RealTimeSeconds, 0);
        if (result != liberafx::Result::Ok) return Report(ToLibraResult(result));
        auto snapshot = current->timeSnapshot();
        RealTimeSeconds = snapshot.realTime;
        TimeSeconds = snapshot.effectTime;
        DrainEvents();
        if (NativeHost.Get() != current || HostGeneration != generation) return LastResult;
        if (!RefreshRendering()) return LastResult;
    }
    return Report(ELibraRuntimeResult::Ok);
}

auto ULibraSpawnableComponent::GetInstanceTarget(FGuid containerId, int64 instanceId, int64& generation) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    generation = 0;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    auto scope = liberafx::SpawnableScope{};
    scope.kind = liberafx::SpawnableScopeKind::Instance;
    LibraNodeIdBytes(containerId, scope.containerId);
    scope.instanceId = static_cast<uint64>(instanceId);
    auto target = liberafx::SpawnableDebugTarget{};
    auto result = NativeHost->debugTarget(scope, target);
    if (result == liberafx::Result::Ok) generation = static_cast<int64>(target.hostGeneration);
    return ToLibraResult(result);
}

auto ULibraSpawnableComponent::SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, const TArray<double>& values) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (name.Len() != FCString::Strlen(*name)) return ELibraRuntimeResult::InvalidArgument;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LibraNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    auto utf8 = FTCHARToUTF8(*name);
    return ToLibraResult(NativeHost->setInstanceProperty(target, utf8.Get(), values.GetData(), values.Num()));
}

auto ULibraSpawnableComponent::GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, TArray<double>& values) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    values.Reset();
    if (name.Len() != FCString::Strlen(*name)) return ELibraRuntimeResult::InvalidArgument;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LibraNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    auto utf8 = FTCHARToUTF8(*name);
    auto lanes = std::array<double, 16>{};
    auto width = uint8{};
    auto result = NativeHost->instanceProperty(target, utf8.Get(), lanes.data(), width);
    if (result == liberafx::Result::Ok) values.Append(lanes.data(), width);
    return ToLibraResult(result);
}

auto ULibraSpawnableComponent::FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (name.Len() != FCString::Strlen(*name)) return ELibraRuntimeResult::InvalidArgument;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
#if PLATFORM_WINDOWS
    if (DebugState) return ELibraRuntimeResult::Busy;
#endif
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LibraNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    auto utf8 = FTCHARToUTF8(*name);
    auto ownerGeneration = HostGeneration;
    auto result = NativeHost->fireInstanceSignal(target, utf8.Get());
    DrainEvents();
    if (ownerGeneration != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLibraResult(result));
}

auto ULibraSpawnableComponent::ReadRootValue(FGuid nodeId, FVector4& value,
    int32& componentCount) const -> ELibraRuntimeResult
{
    check(IsInGameThread());
    value = FVector4(0, 0, 0, 0);
    componentCount = 0;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (!nodeId.IsValid()) return ELibraRuntimeResult::InvalidArgument;
    uint8 nodeBytes[16]{};
    auto values = std::array<double, 4>{};
    auto width = uint8{};
    LibraNodeIdBytes(nodeId, nodeBytes);
    auto result = NativeHost->rootValue(nodeBytes, values.data(), width);
    if (result != liberafx::Result::Ok) return ToLibraResult(result);
    value = FVector4(values[0], values[1], values[2], values[3]);
    componentCount = width;
    return ELibraRuntimeResult::Ok;
}

auto ULibraSpawnableComponent::ReadChildValue(FGuid containerId, int64 instanceId, FGuid nodeId,
    FVector4& value, int32& componentCount) const -> ELibraRuntimeResult
{
    check(IsInGameThread());
    value = FVector4(0, 0, 0, 0);
    componentCount = 0;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (!containerId.IsValid() || !nodeId.IsValid() || instanceId <= 0)
        return ELibraRuntimeResult::InvalidArgument;
    uint8 containerBytes[16]{};
    uint8 nodeBytes[16]{};
    auto values = std::array<double, 4>{};
    auto width = uint8{};
    LibraNodeIdBytes(containerId, containerBytes);
    LibraNodeIdBytes(nodeId, nodeBytes);
    auto result = NativeHost->childValue(containerBytes, static_cast<liberafx::GeneratorInstanceId>(instanceId),
        nodeBytes, values.data(), width);
    if (result != liberafx::Result::Ok) return ToLibraResult(result);
    value = FVector4(values[0], values[1], values[2], values[3]);
    componentCount = width;
    return ELibraRuntimeResult::Ok;
}

auto ULibraSpawnableComponent::ReadScopeEmissionEnd(FGuid containerId, int64 instanceId,
    double& endTime) const -> ELibraRuntimeResult
{
    check(IsInGameThread());
    endTime = 0;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        if (instanceId <= 0) return ELibraRuntimeResult::InvalidArgument;
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LibraNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    return ToLibraResult(NativeHost->scopeEmissionEnd(scope, endTime));
}

ELibraRuntimeResult ULibraSpawnableComponent::PopCpuParticleEvent(
    FLibraCpuParticleEvent& particleEvent, bool& hasEvent)
{
    return PopScopedCpuParticleEvent(FGuid{}, 0, particleEvent, hasEvent);
}

ELibraRuntimeResult ULibraSpawnableComponent::PopScopedCpuParticleEvent(
    FGuid containerId, int64 instanceId, FLibraCpuParticleEvent& particleEvent, bool& hasEvent)
{
    particleEvent = {};
    hasEvent = false;
    if (!IsInGameThread() || DebugJobPending())
    {
        return ELibraRuntimeResult::Busy;
    }
    if (!NativeHost)
    {
        return ELibraRuntimeResult::NotReady;
    }
    if (instanceId < 0 || containerId.IsValid() != (instanceId > 0))
    {
        return ELibraRuntimeResult::InvalidArgument;
    }
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LibraNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    auto event = liberafx::CpuParticleEvent{};
    hasEvent = NativeHost->popCpuParticleEvent(scope, event);
    if (hasEvent)
    {
        particleEvent.SystemId = LibraGuid(event.systemId);
        particleEvent.NodeId = LibraGuid(event.nodeId);
        particleEvent.ParticleId = FString::Printf(TEXT("%llu"), static_cast<unsigned long long>(event.particleId));
        particleEvent.Time = event.time;
        particleEvent.Values = FVector4(event.values[0], event.values[1], event.values[2], event.values[3]);
        particleEvent.Kind = static_cast<int32>(event.kind);
        particleEvent.Width = static_cast<int32>(event.width);
    }
    return ELibraRuntimeResult::Ok;
}

auto ULibraSpawnableComponent::ReadCpuParticleCount(FGuid systemId, uint32& count) const
    -> ELibraRuntimeResult
{
    return ReadCpuParticleCount(FGuid{}, 0, systemId, count);
}

auto ULibraSpawnableComponent::ReadCpuParticleCount(FGuid containerId, int64 instanceId,
    FGuid systemId, uint32& count) const -> ELibraRuntimeResult
{
    check(IsInGameThread());
    count = 0;
    if (DebugJobPending())
    {
        return ELibraRuntimeResult::Busy;
    }
    if (!NativeHost)
    {
        return ELibraRuntimeResult::NotReady;
    }
    if (!systemId.IsValid() || instanceId < 0 || containerId.IsValid() != (instanceId > 0))
    {
        return ELibraRuntimeResult::InvalidArgument;
    }
    uint8 systemBytes[16]{};
    LibraNodeIdBytes(systemId, systemBytes);
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LibraNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    auto nativeCount = std::size_t{};
    auto result = NativeHost->cpuParticleCount(scope, systemBytes, nativeCount);
    if (result != liberafx::Result::Ok)
    {
        return ToLibraResult(result);
    }
    if (nativeCount > MAX_uint32)
    {
        return ELibraRuntimeResult::InvalidBinary;
    }
    count = static_cast<uint32>(nativeCount);
    return ELibraRuntimeResult::Ok;
}

auto ULibraSpawnableComponent::ReadCpuParticleBatch(FGuid containerId, int64 instanceId, FGuid systemId,
    SIZE_T first, liberafx::CpuParticleSnapshot* snapshots, liberafx::CpuParticleTiming* timings,
    SIZE_T capacity, SIZE_T& written) const -> ELibraRuntimeResult
{
    check(IsInGameThread()); written=0;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (!systemId.IsValid() || instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELibraRuntimeResult::InvalidArgument;
    uint8 bytes[16]{}; LibraNodeIdBytes(systemId,bytes);
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LibraNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    return ToLibraResult(NativeHost->cpuParticleRead(scope,bytes,first,snapshots,timings,capacity,written));
}

auto ULibraSpawnableComponent::ReadCpuParticleMaterialBatch(FGuid containerId, int64 instanceId, FGuid systemId,
    SIZE_T first, LibraParticleMaterialValues* values, SIZE_T capacity, SIZE_T& written, const uint32* customSlots) const -> ELibraRuntimeResult
{
    check(IsInGameThread()); written = 0;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (!systemId.IsValid() || instanceId < 0 || containerId.IsValid() != (instanceId > 0)) return ELibraRuntimeResult::InvalidArgument;
    uint8 bytes[16]{}; LibraNodeIdBytes(systemId, bytes);
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance; LibraNodeIdBytes(containerId, scope.containerId); scope.instanceId = instanceId;
    }
    return ToLibraResult(NativeHost->cpuParticleReadMaterial(scope, bytes, first, values, capacity, written, customSlots));
}

auto ULibraSpawnableComponent::ReadCpuParticleMaterialCustom(FGuid containerId, int64 instanceId, FGuid systemId,
    SIZE_T first, const uint32* slots, SIZE_T slotCount, float* values, SIZE_T capacity, SIZE_T& written) const -> ELibraRuntimeResult
{
    check(IsInGameThread()); written = 0;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (!systemId.IsValid() || instanceId < 0 || containerId.IsValid() != (instanceId > 0)) return ELibraRuntimeResult::InvalidArgument;
    uint8 bytes[16]{}; LibraNodeIdBytes(systemId, bytes);
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind = liberafx::SpawnableScopeKind::Instance; LibraNodeIdBytes(containerId, scope.containerId); scope.instanceId = instanceId; }
    return ToLibraResult(NativeHost->cpuParticleReadMaterialCustom(scope, bytes, first, slots, slotCount, values, capacity, written));
}

auto ULibraSpawnableComponent::ReadCpuParticleTiming(FGuid containerId, int64 instanceId,
    FGuid systemId, SIZE_T index, double& age, double& life) const -> ELibraRuntimeResult
{
    check(IsInGameThread()); age=life=0;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (!systemId.IsValid() || instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELibraRuntimeResult::InvalidArgument;
    uint8 bytes[16]{}; LibraNodeIdBytes(systemId,bytes);
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LibraNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    auto timing=liberafx::CpuParticleTiming{};
    const auto result=NativeHost->cpuParticleTiming(scope,bytes,index,timing);
    if (result==liberafx::Result::Ok) { age=timing.age; life=timing.life; }
    return ToLibraResult(result);
}

auto ULibraSpawnableComponent::ReadCpuParticleAt(FGuid systemId, SIZE_T index,
    uint64& particleId, double& positionX, double& positionY, double& positionZ,
    double& colorR, double& colorG, double& colorB, double& colorA,
    double& sizeX, double& sizeY) const -> ELibraRuntimeResult
{
    return ReadCpuParticleAt(FGuid{}, 0, systemId, index, particleId,
        positionX, positionY, positionZ, colorR, colorG, colorB, colorA, sizeX, sizeY);
}

auto ULibraSpawnableComponent::ReadCpuParticleAt(FGuid containerId, int64 instanceId,
    FGuid systemId, SIZE_T index, uint64& particleId,
    double& positionX, double& positionY, double& positionZ,
    double& colorR, double& colorG, double& colorB, double& colorA,
    double& sizeX, double& sizeY) const -> ELibraRuntimeResult
{
    check(IsInGameThread());
    particleId = 0;
    if (DebugJobPending())
    {
        return ELibraRuntimeResult::Busy;
    }
    if (!NativeHost)
    {
        return ELibraRuntimeResult::NotReady;
    }
    if (!systemId.IsValid() || instanceId < 0 || containerId.IsValid() != (instanceId > 0))
    {
        return ELibraRuntimeResult::InvalidArgument;
    }
    uint8 systemBytes[16]{};
    LibraNodeIdBytes(systemId, systemBytes);
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LibraNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    auto particle = liberafx::CpuParticleSnapshot{};
    const auto result = NativeHost->cpuParticleAt(scope, systemBytes, index, particle);
    if (result != liberafx::Result::Ok)
    {
        return ToLibraResult(result);
    }
    particleId = particle.id;
    positionX = particle.position[0];
    positionY = particle.position[1];
    positionZ = particle.position[2];
    colorR = particle.color[0];
    colorG = particle.color[1];
    colorB = particle.color[2];
    colorA = particle.color[3];
    sizeX = particle.size[0];
    sizeY = particle.size[1];
    return ELibraRuntimeResult::Ok;
}

int32 ULibraSpawnableComponent::GetRenderObjectCount() const
{
    return PrivateRibbon ? 1 + (PrivateRibbon->SharedSprite ? PrivateRibbon->SharedSprite->DrawCount() : 0) :
        RenderState ? RenderState->DrawCount() : 0;
}
int32 ULibraSpawnableComponent::GetNativeDrawPrimitiveCount() const
{
    // The cooked direct Ribbon view extension has no FPrimitiveSceneProxy.
    return PrivateRibbon ? (PrivateRibbon->MaterialPreview ? 1 : 0) +
            (PrivateRibbon->SharedSprite ? PrivateRibbon->SharedSprite->NativeDrawPrimitiveCount() : 0) :
        RenderState ? RenderState->NativeDrawPrimitiveCount() : 0;
}

void ULibraSpawnableComponent::GetNativeRenderSubmissionStats(int32& logicalRenderObjects,
    int32& nativePrimitives, int32& opaqueBatches, int32& cpuParticleBatches,
    int32& liveCpuParticles, int32& allocatedInstanceCapacity, uint64& submittedBytes) const
{
    logicalRenderObjects = 0;
    nativePrimitives = 0;
    opaqueBatches = 0;
    cpuParticleBatches = 0;
    liveCpuParticles = 0;
    allocatedInstanceCapacity = 0;
    submittedBytes = 0;
    if (RenderState)
    {
        RenderState->GetNativeRenderSubmissionStats(logicalRenderObjects, nativePrimitives,
            opaqueBatches, cpuParticleBatches, liveCpuParticles, allocatedInstanceCapacity,
            submittedBytes);
    }
    else if (PrivateRibbon)
    {
        if (PrivateRibbon->SharedSprite)
        {
            PrivateRibbon->SharedSprite->GetNativeRenderSubmissionStats(logicalRenderObjects, nativePrimitives,
                opaqueBatches, cpuParticleBatches, liveCpuParticles, allocatedInstanceCapacity, submittedBytes);
        }
        logicalRenderObjects += 1;
        nativePrimitives += PrivateRibbon->MaterialPreview ? 1 : 0;
    }
}

void ULibraSpawnableComponent::UpdateOwnerPresentation()
{
    check(IsInGameThread());
    if (bPrivateSpriteOperation)
    {
        return;
    }
    if (PrivateSpriteTopology &&
        (!IsValid(Package) || Package != PrivateSpriteTopology->Source.Get() ||
         Package->GetPrivateSpriteTopologyRevision() != PrivateSpriteTopology->SourceRevision ||
         GetWorld() != PrivateSpriteTopology->World.Get() ||
         EffectAxes != PrivateSpriteTopology->Axes || HostUnitsPerMetre != PrivateSpriteTopology->Units ||
         !RenderState || !RenderState->PrivateCpuSpriteMaterialCurrent()))
    {
        InvalidatePrivateCpuSpritePlayback();
        LastError = TEXT("CPU Sprite topology package, material or presentation changed.");
        Report(ELibraRuntimeResult::NotReady);
        return;
    }
    if (PrivateRibbon)
    {
        auto transform = FMatrix::Identity;
        auto visible = false;
        auto error = FString{};
        if (!PrivateRibbonBindingCurrent(*this, *PrivateRibbon, error) ||
            EffectAxes != PrivateRibbon->Axes || HostUnitsPerMetre != PrivateRibbon->Units ||
            !PrivateRibbonTransform(*this, transform, visible) ||
            !PrivateRibbon->Scene->SetPresentation(transform, visible && !bRootFinished) ||
            (PrivateRibbon->SharedSprite && !bIsPlaying &&
             !PrivateRibbon->SharedSprite->RefreshPausedPrivateSharedCpuSprite()))
        {
            if (error.IsEmpty())
            {
                error = PrivateRibbon->Scene->GetDirectError();
            }
            LastError = error.IsEmpty() ? TEXT("CPU Ribbon authority, material or presentation changed.") : error;
            ReleaseHost();
            Report(ELibraRuntimeResult::InvalidArgument);
        }
        return;
    }
    if (RenderState)
    {
        RenderState->UpdateOwnerPresentation();
    }
}

void ULibraSpawnableComponent::GetDrawSnapshots(TArray<FTransform>& transforms,
    TArray<FBoxSphereBounds>& bounds, TArray<FGuid>& drawIds,
    TArray<FGuid>& containerIds, TArray<int64>& instanceIds) const
{
    transforms.Reset();
    bounds.Reset();
    drawIds.Reset();
    containerIds.Reset();
    instanceIds.Reset();
    if (RenderState)
    {
        RenderState->GetDrawSnapshots(transforms, bounds, drawIds, containerIds, instanceIds);
    }
    else if (PrivateRibbon)
    {
        auto transform = FTransform{};
        auto worldBounds = FBoxSphereBounds{};
        if (PrivateRibbon->Scene->GetPresentation(transform, worldBounds))
        {
            transforms.Add(transform);
            bounds.Add(worldBounds);
            drawIds.Add(LibraGuid(PrivateRibbon->Descriptor.rendererId.data()));
            containerIds.Add(FGuid{});
            instanceIds.Add(0);
        }
        if (PrivateRibbon->SharedSprite)
        {
            auto spriteTransforms = TArray<FTransform>{};
            auto spriteBounds = TArray<FBoxSphereBounds>{};
            auto spriteDrawIds = TArray<FGuid>{};
            auto spriteContainers = TArray<FGuid>{};
            auto spriteInstances = TArray<int64>{};
            PrivateRibbon->SharedSprite->GetDrawSnapshots(spriteTransforms, spriteBounds, spriteDrawIds,
                spriteContainers, spriteInstances);
            transforms.Append(spriteTransforms);
            bounds.Append(spriteBounds);
            drawIds.Append(spriteDrawIds);
            containerIds.Append(spriteContainers);
            instanceIds.Append(spriteInstances);
        }
    }
}
int32 ULibraSpawnableComponent::GetGpuInstanceCount() const { return RenderState ? RenderState->GpuCount() : 0; }

void ULibraSpawnableComponent::TickDebugger(float deltaTime)
{
#if PLATFORM_WINDOWS
    if (!DebugState || !NativeHost) return;
    auto generation = HostGeneration;
    auto* state = DebugState.Get();
    if (state->job.pending())
    {
        if (!state->scheduler.IsCompleted()) return;
        auto result = liberafx::Result::NotReady;
        if (state->job.poll(result) != liberafx::Result::Ok) return;
        state->scheduler.Wait();
        auto request = state->last;
        auto advance = request.operation == liberafx::host::SpawnableDebugOperation::Advance;
        if (advance) {
            RealTimeSeconds = request.time;
            TimeSeconds = NativeHost->timeSnapshot().effectTime;
        }
        DrainEvents();
        if (generation != HostGeneration || DebugState.Get() != state || bForceTerminated) return;
        if (advance && result == liberafx::Result::QueueRejected && ++state->attempts < 16)
        {
            result = state->Submit(request);
            if (result == liberafx::Result::Ok) return;
        }
        if (result != liberafx::Result::Ok)
        {
            if (advance) { bIsPlaying = false; SetComponentTickEnabled(false); }
            Report(ToLibraResult(result));
        }
        else if (RefreshRendering()) LastResult = ELibraRuntimeResult::Ok;
        if (generation == HostGeneration && !bIsPlaying && !DebugJobPending()) SetComponentTickEnabled(false);
        return;
    }
    if (!bIsPlaying) { SetComponentTickEnabled(false); return; }
    auto request = liberafx::host::SpawnableDebugJob::Request{};
    request.time = RealTimeSeconds + static_cast<double>(deltaTime);
    request.frameDelta = deltaTime;
    if (!FMath::IsFinite(request.time) || !FMath::IsFinite(PlayRate) || PlayRate < 0)
    {
        ReleaseHost();
        Report(ELibraRuntimeResult::InvalidArgument);
        return;
    }
    auto result = SkeletalPoseState
        ? SkeletalPoseState->Publish(*NativeHost, *this) : liberafx::Result::Ok;
    if (result == liberafx::Result::Ok)
    {
        result = PublishLibraFrameInputs(*NativeHost, *this);
    }
    state->attempts = 0;
    if (result == liberafx::Result::Ok) result = NativeHost->setTimeScale(PlayRate);
    if (result == liberafx::Result::Ok) result = state->Submit(request);
    if (result != liberafx::Result::Ok)
    {
        bIsPlaying = false;
        SetComponentTickEnabled(false);
        Report(ToLibraResult(result));
    }
#endif
}

void ULibraSpawnableComponent::TickComponent(float deltaTime, ELevelTick tickType,
    FActorComponentTickFunction* tickFunction)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libra_SpawnableAdvance);
    Super::TickComponent(deltaTime, tickType, tickFunction);
    if (DebugState) { TickDebugger(deltaTime); return; }
    if (PrivateSpriteTopology)
    {
        if (bPrivateSpriteOperation)
        {
            LastResult = ELibraRuntimeResult::Busy;
            return;
        }
        if (bPrivateSpritePullEvents && !PrivateSpriteEventConsumer.IsValid())
        {
            LastError = TEXT("CPU Sprite topology batch consumer was lost.");
            InvalidatePrivateCpuSpritePlayback();
            Report(ELibraRuntimeResult::NotReady);
            return;
        }
        if (HasPrivateCpuSpriteEventBatch())
        {
            UpdateOwnerPresentation();
            if (PrivateSpriteTopology)
            {
                LastError = TEXT("CPU Sprite topology event batch must be taken before playback can continue.");
                LastResult = ELibraRuntimeResult::Busy;
            }
            return;
        }
        if (!bIsPlaying)
        {
            UpdateOwnerPresentation();
            return;
        }
        if (!FMath::IsFinite(deltaTime) || deltaTime < 0 ||
            !FMath::IsFinite(PlayRate) || PlayRate < 0 || PlayRate > 1000000 ||
            (PrivateSpriteTopology->PendingDelta > 0 && PrivateSpriteTopology->PendingRate != PlayRate))
        {
            LastError = TEXT("CPU Sprite topology frame delta or rate is invalid.");
            ReleaseHost();
            Report(ELibraRuntimeResult::InvalidArgument);
            return;
        }
        PrivateSpriteTopology->PendingRate = PlayRate;
        PrivateSpriteTopology->PendingDelta += static_cast<double>(deltaTime);
        const auto pending = PrivateSpriteTopology->PendingDelta;
        if (!FMath::IsFinite(pending) || !FMath::IsFinite(RealTimeSeconds + pending))
        {
            LastError = TEXT("CPU Sprite topology frame time overflowed.");
            ReleaseHost();
            Report(ELibraRuntimeResult::NonFinite);
            return;
        }
        AdvancePrivateCpuSpriteTopology(RealTimeSeconds + pending, pending);
        return;
    }
    if (PrivateRibbon)
    {
        if (!bIsPlaying)
        {
            UpdateOwnerPresentation();
            return;
        }
        if (!FMath::IsFinite(deltaTime) || deltaTime < 0 ||
            !FMath::IsFinite(PlayRate) || PlayRate < 0 || PlayRate > 1000000 ||
            (PrivateRibbon->PendingDelta > 0 && PrivateRibbon->PendingRate != PlayRate))
        {
            ReleaseHost();
            Report(ELibraRuntimeResult::InvalidArgument);
            return;
        }
        PrivateRibbon->PendingRate = PlayRate;
        PrivateRibbon->PendingDelta += static_cast<double>(deltaTime);
        const auto pending = PrivateRibbon->PendingDelta;
        if (!FMath::IsFinite(pending) || !FMath::IsFinite(RealTimeSeconds + pending))
        {
            ReleaseHost();
            Report(ELibraRuntimeResult::NonFinite);
            return;
        }
        if (PrivateRibbon->InitialPending)
        {
            AdvancePrivateRibbon(0, 0);
        }
        else
        {
            AdvancePrivateRibbon(RealTimeSeconds + pending, pending);
        }
        return;
    }
    if (!bIsPlaying || !NativeHost) return;
    if (!FMath::IsFinite(PlayRate) || PlayRate < 0)
    {
        ReleaseHost();
        Report(ELibraRuntimeResult::InvalidArgument);
        return;
    }
    auto* current = NativeHost.Get();
    auto generation = HostGeneration;
    auto nextTime = RealTimeSeconds + static_cast<double>(deltaTime);
    if (!FMath::IsFinite(nextTime))
    {
        ReleaseHost();
        Report(ELibraRuntimeResult::NonFinite);
        return;
    }
    if (bSourceInitialAdvancePending)
    {
        auto result = SkeletalPoseState
            ? SkeletalPoseState->Publish(*current, *this)
            : liberafx::Result::NotReady;
        if (result == liberafx::Result::Ok)
        {
            result = PublishLibraFrameInputs(*current, *this);
        }
        if (result == liberafx::Result::Ok) result = current->advance(0, 0);
        DrainEvents();
        if (HostGeneration != generation || bForceTerminated) return;
        for (auto attempt = 0; result == liberafx::Result::QueueRejected && attempt < 16; ++attempt)
        {
            result = current->advance(0, 0);
            DrainEvents();
            if (HostGeneration != generation || bForceTerminated) return;
        }
        if (result != liberafx::Result::Ok)
        {
            ReleaseHost();
            Report(ToLibraResult(result));
            return;
        }
        bSourceInitialAdvancePending = false;
        if (!RefreshRendering()) return;
        LastResult = ELibraRuntimeResult::Ok;
        return;
    }
    auto result = SkeletalPoseState
        ? SkeletalPoseState->Publish(*current, *this) : liberafx::Result::Ok;
    if (result == liberafx::Result::Ok)
    {
        result = PublishLibraFrameInputs(*current, *this);
    }
    if (result == liberafx::Result::Ok) result = current->setTimeScale(PlayRate);
    if (result == liberafx::Result::Ok && bUseSharedSimulation &&
        LibraSharedEffects::Queue(*this,*current,generation,nextTime,deltaTime)) { return; }
    if (result == liberafx::Result::Ok) result = current->advance(nextTime, deltaTime);
    CompleteSharedFrame(current,generation,deltaTime,static_cast<uint8>(result));

}

bool ULibraSpawnableComponent::SharedFrameIsCurrent(liberafx::SpawnableHost* host,uint64 generation) const
{
    return NativeHost.Get()==host && HostGeneration==generation && bIsPlaying && !bForceTerminated && !DebugState;
}
bool ULibraSpawnableComponent::UsesPreparedStorage() const
{
    return NativeHost && static_cast<bool>(NativeHost.GetDeleter().Pool);
}
void ULibraSpawnableComponent::CompleteSharedFrame(liberafx::SpawnableHost* current,uint64 generation,double deltaTime,uint8 status,int32 batchSize)
{
    if (!SharedFrameIsCurrent(current,generation)) { return; }
    LastSimulationBatchSize = batchSize;
    auto result=static_cast<liberafx::Result>(status);
    RealTimeSeconds = current->timeSnapshot().realTime;
    TimeSeconds = current->timeSnapshot().effectTime;
    DrainEvents();
    if (HostGeneration != generation) return;
    if (bForceTerminated) return;
    for (auto attempt = 0; result == liberafx::Result::QueueRejected && attempt < 16; ++attempt)
    {
        result = current->advance(RealTimeSeconds, deltaTime);
        TimeSeconds = current->timeSnapshot().effectTime;
        DrainEvents();
        if (HostGeneration != generation) return;
        if (bForceTerminated) return;
    }
    if (result != liberafx::Result::Ok)
    {
        if (result != liberafx::Result::QueueRejected)
        {
            ReleaseHost();
        }
        Report(ToLibraResult(result));
        return;
    }
    if (!RefreshRendering()) return;
    LastResult = ELibraRuntimeResult::Ok;
    bRootFinished = current->rootFinished();
    if (bRootFinished)
    {
        bIsPlaying = false;
        SetComponentTickEnabled(false);
    }
}

ELibraRuntimeResult ULibraSpawnableComponent::PrewarmEffect()
{
    if (!IsInGameThread() || !Package || Package->IsPrivateRibbonColorPreviewOnly()) { return ELibraRuntimeResult::NotReady; }
    const auto packageBytes = Package->GetPackageBytes();
    if (packageBytes.Num() >= 6 && FMemory::Memcmp(packageBytes.GetData(), "LFXP", 4) == 0 &&
        packageBytes[4] == 16 && packageBytes[5] == 0)
    {
        return ELibraRuntimeResult::UnsupportedBinary;
    }
    const auto registry=LibraNativeNodeSnapshot();
    const auto projectNodes = registry->ProjectDescriptors();
    auto options=liberafx::SpawnableHostPoolOptions{};
    options.capacity=static_cast<std::size_t>(FMath::Clamp(PreparedHostCapacity,1,1024));
    options.preparationWorkers=static_cast<std::size_t>(FMath::Clamp(PreparationWorkers,1,16));
    options.host.eventCapacity=static_cast<std::size_t>(FMath::Max(1,EventCapacity));
    options.host.instructionBudget=static_cast<std::size_t>(FMath::Max(1,InstructionBudget));
    options.host.maxActivePerTemplate = static_cast<std::size_t>(FMath::Max(1, MaxActivePerTemplate));
    options.host.memoryBudgetBytesPerTemplate =
        static_cast<std::size_t>(FMath::Max<int64>(1024, MemoryBudgetBytesPerTemplate));
    if (!registry->policies.IsEmpty())
    {
        options.host.customNodePolicies.assign(registry->policies.GetData(),
                                               registry->policies.GetData() + registry->policies.Num());
    }
    options.registry = projectNodes.GetData();
    options.registryCount = projectNodes.Num();
    const auto bytes=Package->GetPackageBytes();
    return ToLibraResult(LibraSharedEffects::Prepare(GetWorld(),bytes.GetData(),bytes.Num(),options));
}

auto ULibraSpawnableComponent::Report(ELibraRuntimeResult result) -> ELibraRuntimeResult
{
    LastResult = result;
    if (result != ELibraRuntimeResult::Ok) OnRuntimeError.Broadcast(result);
    return result;
}

bool ULibraSpawnableComponent::RefreshRendering()
{
    if (!NativeHost || DebugJobPending()) return false;
    if (RenderState && !RenderState->Update(TimeSeconds, NativeHost->rootFinished()))
    {
        const auto failure = RenderState->FailureResult();
        ReleaseHost();
        Report(failure);
        return false;
    }
    bRootFinished = NativeHost->rootFinished();
    if (bRootFinished)
    {
        bIsPlaying = false;
        SetComponentTickEnabled(false);
    }
    return true;
}

void ULibraSpawnableComponent::DrainEvents()
{
    if (!NativeHost || DebugJobPending()) return;
    ++EventDrainDepth;
    ON_SCOPE_EXIT
    {
        if (--EventDrainDepth == 0) CancelledBatchScopes.Reset();
    };
    auto* current = NativeHost.Get();
    auto generation = HostGeneration;
    auto hostEvents = TArray<FLibraSpawnableHostEvent>{};
    auto gameIoEvents = TArray<FLibraGameIoEvent>{};
    auto invalidPortIndex = false;
    auto event = liberafx::SpawnableHostEvent{};
    while (NativeHost->popEvent(event))
    {
        auto hostEvent = FLibraSpawnableHostEvent{};
        hostEvent.Kind = static_cast<ELibraSpawnableHostEventKind>(event.kind);
        hostEvent.ContainerId = LibraGuid(event.containerId);
        hostEvent.InstanceId = static_cast<int64>(event.instanceId);
        hostEvent.TimeSeconds = event.time;
        hostEvent.Seed = static_cast<int64>(event.seed);
        hostEvent.SignalNodeId = LibraGuid(event.signalNodeId);
        hostEvents.Add(MoveTemp(hostEvent));
    }
    auto ioEvent = liberafx::NamedIoEvent{};
    while (NativeHost->popGameIoEvent(ioEvent))
    {
        auto gameIoEvent = FLibraGameIoEvent{};
        gameIoEvent.ContainerId = LibraGuid(ioEvent.identity.containerId);
        gameIoEvent.InstanceId = static_cast<int64>(ioEvent.identity.instanceId);
        gameIoEvent.PortIndex = static_cast<int32>(ioEvent.portIndex);
        gameIoEvent.Kind = LibraIoEventKind(ioEvent.kind);
        gameIoEvent.bIsColor = ioEvent.isColor;
        gameIoEvent.Values.Append(ioEvent.values, ioEvent.width);
        const auto& ports = NativeHost->package().gameIoPorts;
        if (ioEvent.identity.instanceId != 0) {
            auto name = static_cast<const char*>(nullptr);
            if (NativeHost->instancePortName(ioEvent.identity.containerId, ioEvent.portIndex, name) == liberafx::Result::Ok)
                gameIoEvent.PortName = UTF8_TO_TCHAR(name);
            else invalidPortIndex = true;
        }
        else if (ioEvent.portIndex < ports.size())
            gameIoEvent.PortName = UTF8_TO_TCHAR(ports[ioEvent.portIndex].name.c_str());
        else
            invalidPortIndex = true;
        gameIoEvents.Add(MoveTemp(gameIoEvent));
    }
    for (const auto& hostEvent : hostEvents)
    {
        if (HostGeneration != generation) return;
        const auto wholeForce = hostEvent.Kind == ELibraSpawnableHostEventKind::ForceTerminated &&
            !hostEvent.ContainerId.IsValid() && hostEvent.InstanceId == 0;
        if (hostEvent.Kind != ELibraSpawnableHostEventKind::ForceTerminated)
        {
            const auto* cancelled = CancelledBatchScopes.Find(hostEvent.ContainerId);
            if (bForceTerminated || (cancelled && cancelled->Contains(hostEvent.InstanceId))) continue;
        }
        if (wholeForce)
        {
            bForceTerminated = bRootFinished = true;
            bIsPlaying = false;
            SetComponentTickEnabled(false);
            RenderState.Reset(); // destroys root/children and stops every GPU owner
        }
        if (RenderState && hostEvent.Kind == ELibraSpawnableHostEventKind::Spawn)
        {
            // A whole lifetime can complete in one advance; never resurrect its engine objects.
            auto alreadyStopped = hostEvents.ContainsByPredicate([&](const auto& later)
            {
                return (later.Kind == ELibraSpawnableHostEventKind::ForceTerminated &&
                        !later.ContainerId.IsValid() && later.InstanceId == 0) ||
                    ((later.Kind == ELibraSpawnableHostEventKind::Stop ||
                      later.Kind == ELibraSpawnableHostEventKind::ForceTerminated) &&
                     later.ContainerId == hostEvent.ContainerId && later.InstanceId == hostEvent.InstanceId);
            });
            if (!alreadyStopped && !RenderState->Spawn(hostEvent.ContainerId, hostEvent.InstanceId,
                hostEvent.TimeSeconds, static_cast<uint64>(hostEvent.Seed)))
            {
                ReleaseHost();
                Report(ELibraRuntimeResult::UnsupportedBinary);
                return;
            }
        }
        if (RenderState && hostEvent.Kind == ELibraSpawnableHostEventKind::Stop)
            RenderState->Stop(hostEvent.ContainerId, hostEvent.InstanceId);
        if (!wholeForce && hostEvent.Kind == ELibraSpawnableHostEventKind::ForceTerminated)
        {
            CancelledBatchScopes.FindOrAdd(hostEvent.ContainerId).Add(hostEvent.InstanceId);
            if (RenderState) RenderState->Stop(hostEvent.ContainerId, hostEvent.InstanceId);
        }
        if (HostGeneration != generation) return;
        OnHostEvent.Broadcast(hostEvent);
    }
    for (const auto& gameIoEvent : gameIoEvents)
    {
        if (HostGeneration != generation) return;
        if (bForceTerminated) return;
        OnGameIoEvent.Broadcast(gameIoEvent);
    }
    if (invalidPortIndex) Report(ELibraRuntimeResult::InvalidBinary);
}

void ULibraSpawnableComponent::ReleaseHost()
{
    ++HostGeneration;
    ReleaseDebugger();
    if (SkeletalPoseState) SkeletalPoseState->RemoveTickPrerequisites(*this);
    SkeletalPoseState.Reset();
    PrivateRibbon.Reset();
    PrivateRibbonPinnedMaterial = nullptr;
    PrivateRibbonPinnedProject = nullptr;
    PrivateRibbonPinnedSource = nullptr;
    bSourceInitialAdvancePending = false;
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
    RenderState.Reset();
    PrivateSpriteTopology.Reset();
    PrivateSpriteTopologyPinnedSource = nullptr;
    NativeHost.Reset();
    LastSimulationBatchSize = 0;
    bIsPlaying = false;
    SetComponentTickEnabled(false);
}
