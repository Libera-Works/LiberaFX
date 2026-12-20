#include "LiberaSpawnableComponent.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "Transport/LiberaHandoffTimings.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "LiberaLibraryAsset.h"
#include "liberafx/LbLibraries.h"
#include "LiberaSpawnableComponentPrivate.h"
#include "LiberaAssetOverride.h"
#include "LiberaLibraryBinding.h"
#include "liberafx/LbRuntimeProfile.h"
#include "liberafx/host/LbProceduralAdapter.h"
#include "LiberaSpriteMaterials.h"

namespace
{
// No renderer draws with the Particle masters yet: ribbons get theirs with #341, opaque and masked ones included.
bool ShipsNoMaster(bool particle, bool solid) { return particle && solid; }
}

ULiberaSpawnableComponent::ULiberaSpawnableComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    bAutoActivate = true;
    for (const auto* domain : {TEXT("Mesh"), TEXT("Particle")})
    {
        for (const auto* blend : {TEXT("Alpha"), TEXT("Additive"), TEXT("Opaque"), TEXT("Masked")})
        {
            for (const auto* side : {TEXT("Double"), TEXT("Single")})
            {
                if (ShipsNoMaster(FCString::Strcmp(domain, TEXT("Particle")) == 0, *blend == TEXT('O') || *blend == TEXT('M'))) continue;
                const auto name = FString::Printf(TEXT("M_Procedural_%s_%s_%s"), domain, blend, side);
                const auto path = FString::Printf(TEXT("/LiberaRuntimeForUnreal/Materials/%s.%s"), *name, *name);
                if (auto* material = LoadObject<UMaterialInterface>(nullptr, *path, nullptr, LOAD_NoWarn))
                {
                    ProceduralMaterialMasters.Add(material);
                }
            }
        }
    }
}

bool ULiberaSpawnableComponent::EnsureProceduralMaterialMasters(FString& error)
{
    using liberafx::procedural_adapter::Blend;
    auto* defaults = GetMutableDefault<ULiberaSpawnableComponent>();
    for (auto particle : {false, true})
    {
        for (const auto blend : {Blend::Alpha, Blend::Additive, Blend::Opaque, Blend::Masked})
        {
            if (ShipsNoMaster(particle, liberafx::procedural_adapter::writesDepth(blend))) continue;
            for (auto side = 0; side < 2; ++side)
            {
                auto* material = LiberaProceduralMaterial::Resolve(blend, side == 0, error, particle);
                if (!material)
                {
                    return false;
                }
                defaults->ProceduralMaterialMasters.AddUnique(material);
            }
        }
    }
    // Sprites through materials: the procedural sprite masters and the built-in sprite materials.
    for (const auto blend : {Blend::Alpha, Blend::Additive, Blend::Opaque, Blend::Masked})
    {
        for (const auto doubleSided : {false, true})
        {
            auto* procedural = LiberaProceduralMaterial::ResolveSprite(blend, error, doubleSided);
            if (!procedural) return false;
            defaults->ProceduralMaterialMasters.AddUnique(procedural);
        }
    }
    for (const auto additive : {false, true})
    {
        auto* sprite = LiberaSpriteMaterials::Default(additive, error);
        if (!sprite) return false;
        defaults->ProceduralMaterialMasters.AddUnique(sprite);
    }
    auto* decal = LiberaSpriteMaterials::DefaultDecal(error);
    if (!decal) return false;
    defaults->ProceduralMaterialMasters.AddUnique(decal);
    return true;
}

void FLiberaSpawnableHostDeleter::operator()(liberafx::SpawnableHost* value) const
{
    if (Pool) { Pool->release({LeaseSlot,LeaseGeneration}); }
    else { delete value; }
}

void FLiberaSpawnableRenderStateDeleter::operator()(FLiberaSpawnableRenderState* value) const
{
    delete value;
}

void FLiberaSpawnableDebugStateDeleter::operator()(FLiberaSpawnableDebugState* value) const
{
    delete value;
}

void FLiberaSkeletalPoseRuntimeDeleter::operator()(FLiberaSkeletalPoseRuntime* value) const
{
    delete value;
}

ULiberaSpawnableComponent::~ULiberaSpawnableComponent() = default;

int64 ULiberaSpawnableComponent::GetDebuggerGeneration() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    return NativeHost && !DebugJobPending() ? static_cast<int64>(NativeHost->debugGeneration()) : 0;
}

namespace
{
// #88: the component's choice, else the project's Topology Backend.
liberafx::TopologyBackend HostTopologyBackend(ELiberaTopologyBackendChoice choice)
{
    auto backend = GetDefault<ULiberaTopologySettings>()->TopologyBackend;
    if (choice == ELiberaTopologyBackendChoice::Parent) backend = ELiberaTopologyBackend::Parent;
    if (choice == ELiberaTopologyBackendChoice::ComputeOnly) backend = ELiberaTopologyBackend::ComputeOnly;
    return backend == ELiberaTopologyBackend::ComputeOnly ? liberafx::TopologyBackend::ComputeOnly
                                                          : liberafx::TopologyBackend::Parent;
}
}

auto ULiberaSpawnableComponent::AttachExecutionDebugger(int64 generation, FGuid containerId,
    int64 instanceId, const FString& invitation) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
#if PLATFORM_WINDOWS
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (bSourceInitialAdvancePending) return ELiberaRuntimeResult::Busy;
    if (DebugState || EventDrainDepth) return ELiberaRuntimeResult::Busy;
    if (generation <= 0 || static_cast<uint64>(generation) != NativeHost->debugGeneration())
        return ELiberaRuntimeResult::InvalidHandle;
    if (instanceId < 0 || containerId.IsValid() != (instanceId > 0)) return ELiberaRuntimeResult::InvalidArgument;
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<uint64>(instanceId);
    }
    auto target = liberafx::SpawnableDebugTarget{};
    auto result = NativeHost->debugTarget(scope, target);
    if (result != liberafx::Result::Ok) return ToLiberaResult(result);
    auto candidate = FLiberaSpawnableDebugStatePtr(
        new FLiberaSpawnableDebugState(*NativeHost, target, DebugPackageIdentity));
    result = NativeHost->setDebugHooks(target, candidate->client.hooks());
    if (result != liberafx::Result::Ok) return ToLiberaResult(result);
    candidate->hooked = true;
    if (!candidate->client.start(TCHAR_TO_UTF8(*invitation))) return ELiberaRuntimeResult::InvalidArgument;
    DebugState = MoveTemp(candidate);
    SetComponentTickEnabled(true);
    return ELiberaRuntimeResult::Ok;
#else
    return ELiberaRuntimeResult::UnsupportedBinary;
#endif
}

void ULiberaSpawnableComponent::AttachLocalDebugger()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
#if WITH_EDITORONLY_DATA
    auto invitation = MoveTemp(LocalDebuggerInvitation);
    LocalDebuggerInvitation.Reset();
    Report(AttachExecutionDebugger(GetDebuggerGeneration(), DebugContainerId, DebugInstanceId, invitation.TrimStartAndEnd()));
#endif
}

bool ULiberaSpawnableComponent::DebugJobPending() const
{
#if PLATFORM_WINDOWS
    return DebugState && DebugState->job.pending();
#else
    return false;
#endif
}

void ULiberaSpawnableComponent::ReleaseDebugger()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
#if PLATFORM_WINDOWS
    if (DebugJobPending() && DebugState->last.operation == liberafx::host::SpawnableDebugOperation::Advance)
        RealTimeSeconds = DebugState->last.time;
#endif
    DebugState.Reset(); // Disconnect, then join, then remove hooks.
    if (NativeHost) TimeSeconds = NativeHost->timeSnapshot().effectTime;
}

void ULiberaSpawnableComponent::DetachExecutionDebugger()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!DebugState) return;
    auto generation = HostGeneration;
    ReleaseDebugger();
    DrainEvents();
    if (HostGeneration == generation) RefreshRendering();
    if (HostGeneration == generation && !bIsPlaying) SetComponentTickEnabled(false);
}

void ULiberaSpawnableComponent::BeginPlay()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    Super::BeginPlay();
    if (bUsePreparedHosts && Package)
    {
        PrewarmEffect();
    }
    if (bAutoPlay) Play();
}

void ULiberaSpawnableComponent::EndPlay(const EEndPlayReason::Type endPlayReason)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    Stop();
    Super::EndPlay(endPlayReason);
}

void ULiberaSpawnableComponent::BeginDestroy()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    ReleaseHost();
    Super::BeginDestroy();
}

void ULiberaSpawnableComponent::OnUnregister()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // #274: a world that is cleaned up or torn down (level unload, world destroyed) takes the effect's GPU buffers and
    // render work with it now, not when garbage collection later reaches the component. An editor re-register keeps it.
    const auto* world = GetWorld();
    const auto* owner = GetOwner();
    if ((world && (world->IsBeingCleanedUp() || world->bIsTearingDown)) || (owner && owner->IsActorBeingDestroyed()))
        ReleaseHost();
    Super::OnUnregister();
}

void ULiberaSpawnableComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    CancelPendingPlay();
    ReleaseHost();
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}

auto ULiberaSpawnableComponent::Play(bool bRestart) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    const auto coordinates = liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre};
    if (!liberafx::validCoordinateBasis(coordinates)) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (!IsRegistered()) return Report(ELiberaRuntimeResult::NotReady);
    if (!Package) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (bStopping) return Report(ELiberaRuntimeResult::Busy);
    if (NativeHost && !bRestart)
    {
        if (bRootFinished) return Report(ELiberaRuntimeResult::NotReady);
        bIsPlaying = true;
        SetComponentTickEnabled(true);
        return ELiberaRuntimeResult::Ok;
    }
    if (NativeHost)
    {
        auto stopResult = Stop();
        if (stopResult != ELiberaRuntimeResult::Ok) return stopResult;
    }

    auto package = liberafx::SpawnablePackage{};
    // #141: a new host plays the asset's transferred package if the editor sent one (development builds).
    const auto played = LiberaPlayedPackage(*Package);
    auto packageBytes = played.Bytes;
    auto result = liberafx::loadSpawnablePackage(packageBytes.GetData(), packageBytes.Num(), package);
    if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    // #215/#244: an effect with soft Point Set libraries plays the package with each slot bound to the asset's library,
    // once they are loaded (no half-drawn frames).
    auto boundBytes = TArray<uint8>{};
    if (!package.softLibraries.empty())
    {
        const auto bound = BindSoftLibraries(packageBytes, package, boundBytes, bRestart);
        if (bound != ELiberaRuntimeResult::Ok) return Report(bound);
        packageBytes = boundBytes;
        package = liberafx::SpawnablePackage{};
        result = liberafx::loadSpawnablePackage(packageBytes.GetData(), packageBytes.Num(), package);
        if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
        if (liberafx::missingLibraries(package) != 0)
        {
            LastError = FString::Printf(TEXT("%s: a bound soft Point Set library did not register."), *Package->GetName());
            return Report(ELiberaRuntimeResult::NotReady);
        }
    }
    LastError.Reset();
    auto rendering = FLiberaSpawnableRenderStatePtr(new FLiberaSpawnableRenderState(*this));
    if (!rendering->Prepare(package)) return Report(ELiberaRuntimeResult::UnsupportedBinary);
    auto options = liberafx::SpawnableHostOptions{};
    options.maxActivePerTemplate = static_cast<std::size_t>(FMath::Max(1, MaxActivePerTemplate));
    options.memoryBudgetBytesPerTemplate = static_cast<std::size_t>(FMath::Max<int64>(1024, MemoryBudgetBytesPerTemplate));
    options.eventCapacity = static_cast<std::size_t>(FMath::Max(1, EventCapacity));
    options.instructionBudget = static_cast<std::size_t>(FMath::Max(1, InstructionBudget));
    ApplyLiberaRuntimeProfile(options);
    options.topologyBackend = HostTopologyBackend(TopologyBackend);
    options.threads = FLiberaTaskScheduler::GetGameThreads(); // #151 / #251: large systems' Update on the task graph
    auto host = liberafx::host::PlaybackHost{};
    const auto registry = LiberaNativeNodeSnapshot();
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
    result = bUsePreparedHosts ? LiberaSharedEffects::Acquire(GetWorld(), packageBytes.GetData(), packageBytes.Num(),
                                                             preparedOptions, host)
                               : liberafx::Result::NotReady;
    if (result==liberafx::Result::NotReady) {
        auto ordinary=std::unique_ptr<liberafx::SpawnableHost>{};
        result=liberafx::SpawnableHost::create(MoveTemp(package),options,projectNodes.GetData(),projectNodes.Num(),ordinary);
        if (result==liberafx::Result::Ok) { host.reset(ordinary.release()); }
    }
    if (result == liberafx::Result::Ok) result = host->setCoordinateBasis(coordinates);
    if (result == liberafx::Result::Ok) result = host->setTimeScale(PlayRate);
    // #213: the instance seed, before the first advance (Seed is clamped in the editor; Blueprints use SetSeed).
    if (result == liberafx::Result::Ok) result = host->setSeed(static_cast<uint32>(FMath::Clamp<int64>(Seed, 0, 0xffffffffll)));
    if (result == liberafx::Result::Ok) result = ApplyInstanceOptions(*host); // #289
    if (result == liberafx::Result::Ok && bHasEffectOriginOverride)
    {
        // Before any owner is published, so it fixes O; NotReady: the effect reads no Owner Matrix (O stays zero).
        const double origin[3]{EffectOriginOverride.X, EffectOriginOverride.Y, EffectOriginOverride.Z};
        const auto set = host->setOrigin(origin);
        if (set != liberafx::Result::NotReady) result = set;
    }
    if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    NativeHost.Reset(host.release());
    NativeHost.GetDeleter().Pool=host.get_deleter().pool;
    NativeHost.GetDeleter().LeaseSlot=host.get_deleter().lease.slot;
    NativeHost.GetDeleter().LeaseGeneration=host.get_deleter().lease.generation;
#if PLATFORM_WINDOWS
    DebugPackageIdentity = liberafx::host::ExecutionDebugProtocol::programIdentity(packageBytes.GetData(), packageBytes.Num());
#endif
    ++HostGeneration;
    bPlayingAssetOverride = played.Override != nullptr;
    RenderState = MoveTemp(rendering);
    SkeletalPoseState = FLiberaSkeletalPoseRuntimePtr(new FLiberaSkeletalPoseRuntime());
    if (!SkeletalPoseState->Initialize(*NativeHost, *this))
    {
        ReleaseHost();
        return Report(ELiberaRuntimeResult::InvalidArgument);
    }
    if (!SupplyPointSetMeshes())
    {
        const auto error = LastError;
        ReleaseHost();
        LastError = error;
        return Report(ELiberaRuntimeResult::InvalidArgument);
    }
    bSourceInitialAdvancePending = SkeletalPoseState->HasSources();
    if (bSourceInitialAdvancePending || !NativeHost->package().cpuPrograms.empty())
    {
        PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
    }
    if (!RenderState->Spawn(FGuid{}, 0, 0, NativeHost->instanceSeed())) // #213: the root's GPU programs get its seed
    {
        ReleaseHost();
        return Report(ELiberaRuntimeResult::UnsupportedBinary);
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
        LastResult = ELiberaRuntimeResult::Ok;
        return LastResult;
    }
    result = PublishLiberaFrameInputs(*current, *this);
    if (result == liberafx::Result::Ok) result = current->advance(0, 0);
    DrainEvents();
    if (HostGeneration != generation) return LastResult;
    if (bForceTerminated) return Report(ELiberaRuntimeResult::Ok);
    for (auto attempt = 0; result == liberafx::Result::QueueRejected && attempt < 16; ++attempt)
    {
        result = current->advance(0, 0);
        DrainEvents();
        if (HostGeneration != generation) return LastResult;
        if (bForceTerminated) return Report(ELiberaRuntimeResult::Ok);
    }
    if (result != liberafx::Result::Ok)
    {
        if (result != liberafx::Result::QueueRejected)
        {
            ReleaseHost();
        }
        return Report(ToLiberaResult(result));
    }
    if (!RefreshRendering()) return LastResult;
    LastResult = ELiberaRuntimeResult::Ok;
    return LastResult;
}

void ULiberaSpawnableComponent::Pause()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    bIsPlaying = false;
    SetComponentTickEnabled(DebugJobPending());
}

void ULiberaSpawnableComponent::Deactivate()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    Super::Deactivate();
}

auto ULiberaSpawnableComponent::Finish(float seconds) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
#if PLATFORM_WINDOWS
    if (DebugState) {
        if (EventDrainDepth) return ELiberaRuntimeResult::Busy;
        auto request = liberafx::host::SpawnableDebugJob::Request{};
        request.operation = liberafx::host::SpawnableDebugOperation::Finish;
        request.time = seconds;
        auto result = DebugState->Submit(request);
        if (result == liberafx::Result::Ok) SetComponentTickEnabled(true);
        return ToLiberaResult(result);
    }
#endif
    auto generation = HostGeneration;
    auto result = NativeHost->finish(seconds);
    DrainEvents();
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLiberaResult(result));
}

auto ULiberaSpawnableComponent::ForceTerminate() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return ForceTerminateScope(FGuid{}, 0, true);
}

auto ULiberaSpawnableComponent::ForceTerminateChild(FGuid containerId, int64 instanceId) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!containerId.IsValid() || instanceId == 0) return Report(ELiberaRuntimeResult::InvalidArgument);
    return ForceTerminateScope(containerId, instanceId, false);
}

auto ULiberaSpawnableComponent::ForceTerminateScope(FGuid containerId, int64 instanceId,
    bool wholeEffect) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto scope = liberafx::SpawnableScope{};
    if (!wholeEffect)
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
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
    return Report(ToLiberaResult(result));
}

auto ULiberaSpawnableComponent::NotifyEndRequest(FGuid userSignalNodeId) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return NotifyEndRequestScope(FGuid{}, 0, userSignalNodeId, true);
}

auto ULiberaSpawnableComponent::NotifyChildEndRequest(FGuid containerId, int64 instanceId,
    FGuid userSignalNodeId) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!containerId.IsValid() || instanceId == 0) return Report(ELiberaRuntimeResult::InvalidArgument);
    return NotifyEndRequestScope(containerId, instanceId, userSignalNodeId, false);
}

auto ULiberaSpawnableComponent::NotifyEndRequestScope(FGuid containerId, int64 instanceId,
    FGuid userSignalNodeId, bool wholeEffect) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
    if (!userSignalNodeId.IsValid()) return Report(ELiberaRuntimeResult::InvalidArgument);
    auto scope = liberafx::SpawnableScope{};
    if (!wholeEffect)
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    uint8 nodeBytes[16]{};
    LiberaNodeIdBytes(userSignalNodeId, nodeBytes);
#if PLATFORM_WINDOWS
    if (DebugState) {
        if (EventDrainDepth) return ELiberaRuntimeResult::Busy;
        auto request = liberafx::host::SpawnableDebugJob::Request{};
        request.operation = liberafx::host::SpawnableDebugOperation::NotifyEnd;
        request.scope = scope;
        FMemory::Memcpy(request.node.data(), nodeBytes, 16);
        auto result = DebugState->Submit(request);
        if (result == liberafx::Result::Ok) SetComponentTickEnabled(true);
        return ToLiberaResult(result);
    }
#endif
    auto generation = HostGeneration;
    auto result = NativeHost->notifyEndRequest(scope, nodeBytes);
    DrainEvents();
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLiberaResult(result));
}

auto ULiberaSpawnableComponent::Stop() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    CancelPendingPlay();
    if (!NativeHost)
    {
        bIsPlaying = false;
        SetComponentTickEnabled(false);
        return ELiberaRuntimeResult::Ok;
    }
    if (bStopping) return ELiberaRuntimeResult::Busy;
    TGuardValue<bool> stopping(bStopping, true);
    ReleaseDebugger();
    if (bForceTerminated)
    {
        ReleaseHost();
        bForceTerminated = bRootFinished = false;
        TimeSeconds = 0;
        RealTimeSeconds = 0;
        return Report(ELiberaRuntimeResult::Ok);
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
    if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    ReleaseHost();
    bIsPlaying = false;
    bRootFinished = false;
    TimeSeconds = 0;
    RealTimeSeconds = 0;
    SetComponentTickEnabled(false);
    LastResult = ELiberaRuntimeResult::Ok;
    return LastResult;
}

void ULiberaSpawnableComponent::TickDebugger(float deltaTime)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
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
            Report(ToLiberaResult(result));
        }
        else if (RefreshRendering()) LastResult = ELiberaRuntimeResult::Ok;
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
        Report(ELiberaRuntimeResult::InvalidArgument);
        return;
    }
    auto result = SkeletalPoseState
        ? SkeletalPoseState->Publish(*NativeHost, *this) : liberafx::Result::Ok;
    if (result == liberafx::Result::Ok)
    {
        result = PublishLiberaFrameInputs(*NativeHost, *this);
    }
    state->attempts = 0;
    if (result == liberafx::Result::Ok) result = NativeHost->setTimeScale(PlayRate);
    if (result == liberafx::Result::Ok) result = state->Submit(request);
    if (result != liberafx::Result::Ok)
    {
        bIsPlaying = false;
        SetComponentTickEnabled(false);
        Report(ToLiberaResult(result));
    }
#endif
}

void ULiberaSpawnableComponent::TickComponent(float deltaTime, ELevelTick tickType,
    FActorComponentTickFunction* tickFunction)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_SpawnableAdvance);
    Super::TickComponent(deltaTime, tickType, tickFunction);
    deltaTime = TimeSourceDelta(deltaTime); // #289
    if (DebugState) { TickDebugger(deltaTime); return; }
    if (!bIsPlaying || !NativeHost) return;
    if (!FMath::IsFinite(PlayRate) || PlayRate < 0)
    {
        ReleaseHost();
        Report(ELiberaRuntimeResult::InvalidArgument);
        return;
    }
    auto* current = NativeHost.Get();
    auto generation = HostGeneration;
    auto nextTime = RealTimeSeconds + static_cast<double>(deltaTime);
    if (!FMath::IsFinite(nextTime))
    {
        ReleaseHost();
        Report(ELiberaRuntimeResult::NonFinite);
        return;
    }
    if (bSourceInitialAdvancePending)
    {
        auto result = SkeletalPoseState
            ? SkeletalPoseState->Publish(*current, *this)
            : liberafx::Result::NotReady;
        if (result == liberafx::Result::Ok)
        {
            result = PublishLiberaFrameInputs(*current, *this);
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
            Report(ToLiberaResult(result));
            return;
        }
        bSourceInitialAdvancePending = false;
        if (!RefreshRendering()) return;
        LastResult = ELiberaRuntimeResult::Ok;
        return;
    }
    auto result = SkeletalPoseState
        ? SkeletalPoseState->Publish(*current, *this) : liberafx::Result::Ok;
    if (result == liberafx::Result::Ok)
    {
        result = PublishLiberaFrameInputs(*current, *this);
    }
    if (result == liberafx::Result::Ok) result = current->setTimeScale(PlayRate);
    if (result == liberafx::Result::Ok && bUseSharedSimulation &&
        LiberaSharedEffects::Queue(*this,*current,generation,nextTime,deltaTime)) { return; }
    if (result == liberafx::Result::Ok)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CoreAdvance);
        result = current->advance(nextTime, deltaTime);
    }
    CompleteSharedFrame(current,generation,deltaTime,static_cast<uint8>(result));

}

bool ULiberaSpawnableComponent::SharedFrameIsCurrent(liberafx::SpawnableHost* host,uint64 generation) const
{
    return NativeHost.Get()==host && HostGeneration==generation && bIsPlaying && !bForceTerminated && !DebugState;
}
void ULiberaSpawnableComponent::PrepareSharedRender(liberafx::SpawnableHost* host, uint64 generation)
{
    // Read on the game's threads while the game thread waits: nothing changes the component meanwhile.
    if (!SharedFrameIsCurrent(host, generation) || !RenderState || DebugJobPending()) return;
    RenderState->PrepareShared(*host);
}
liberafx::SpawnableHost* ULiberaSpawnableComponent::RenderHost() const
{
    return DebugJobPending() ? nullptr : NativeHost.Get();
}
ELiberaTopologyBackend ULiberaSpawnableComponent::GetTopologyBackendInUse() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return NativeHost && NativeHost->topologyBackend() == liberafx::TopologyBackend::ComputeOnly
        ? ELiberaTopologyBackend::ComputeOnly : ELiberaTopologyBackend::Parent;
}
bool ULiberaSpawnableComponent::UsesPreparedStorage() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return NativeHost && static_cast<bool>(NativeHost.GetDeleter().Pool);
}
void ULiberaSpawnableComponent::CompleteSharedFrame(liberafx::SpawnableHost* current,uint64 generation,double deltaTime,uint8 status,int32 batchSize)
{
    if (!SharedFrameIsCurrent(current,generation)) { return; }
    // The public component mirrors this frame's clock and state, not the previous frame's.
    ON_SCOPE_EXIT
    {
        const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Broadcast);
        OnSharedFrameCompleted.Broadcast();
    };
    LastSimulationBatchSize = batchSize;
    auto result=static_cast<liberafx::Result>(status);
    RealTimeSeconds = current->timeSnapshot().realTime;
    TimeSeconds = current->timeSnapshot().effectTime;
    {
        const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Events);
        DrainEvents();
    }
    if (HostGeneration != generation) return;
    if (bForceTerminated) return;
    {
        const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Statistics);
        ReportStatistics(*current);
    } // #128: engine costs, counted drops and the LiberaFX stat group
    // #256: a frame the host advances again here was prepared for the previous advance.
    if (result == liberafx::Result::QueueRejected && RenderState) RenderState->DiscardPrepared();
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
        Report(ToLiberaResult(result));
        return;
    }
    if (!RefreshRendering()) return;
    LastResult = ELiberaRuntimeResult::Ok;
    bRootFinished = current->rootFinished();
    if (bRootFinished)
    {
        bIsPlaying = false;
        SetComponentTickEnabled(false);
    }
}

ELiberaRuntimeResult ULiberaSpawnableComponent::PrewarmEffect()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!IsInGameThread() || !Package) { return ELiberaRuntimeResult::NotReady; }
    const auto registry=LiberaNativeNodeSnapshot();
    const auto projectNodes = registry->ProjectDescriptors();
    auto options=liberafx::SpawnableHostPoolOptions{};
    // #153: the profile's preparedHostPool caps how far the world's pools grow (LiberaSharedEffects::Prepare).
    options.capacity=static_cast<std::size_t>(FMath::Clamp(PreparedHostCapacity,1,1024));
    options.preparationWorkers=static_cast<std::size_t>(FMath::Clamp(PreparationWorkers,1,16));
    options.host.eventCapacity=static_cast<std::size_t>(FMath::Max(1,EventCapacity));
    options.host.instructionBudget=static_cast<std::size_t>(FMath::Max(1,InstructionBudget));
    options.host.maxActivePerTemplate = static_cast<std::size_t>(FMath::Max(1, MaxActivePerTemplate));
    options.host.memoryBudgetBytesPerTemplate =
        static_cast<std::size_t>(FMath::Max<int64>(1024, MemoryBudgetBytesPerTemplate));
    ApplyLiberaRuntimeProfile(options.host);
    options.host.topologyBackend = HostTopologyBackend(TopologyBackend);
    if (!registry->policies.IsEmpty())
    {
        options.host.customNodePolicies.assign(registry->policies.GetData(),
                                               registry->policies.GetData() + registry->policies.Num());
    }
    options.registry = projectNodes.GetData();
    options.registryCount = projectNodes.Num();
    const auto played=LiberaPlayedPackage(*Package); // #141: warm what the next Play will create
    auto bytes = played.Bytes;
    auto package = liberafx::SpawnablePackage{};
    auto bound = TArray<uint8>{};
    // #244: what Play creates is the package with its soft library slots bound.
    if (liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) == liberafx::Result::Ok && !package.softLibraries.empty())
    {
        auto load = TArray<FSoftObjectPath>{};
        auto error = FString{};
        if (LiberaBindSoftLibraries(*Package, bytes, package, bound, load, error) != ELiberaRuntimeResult::Ok) return ELiberaRuntimeResult::NotReady;
        bytes = bound;
    }
    return ToLiberaResult(LiberaSharedEffects::Prepare(GetWorld(),bytes.GetData(),bytes.Num(),options));
}

void ULiberaSpawnableComponent::CancelPendingPlay()
{
    if (SoftLibraryLoad) SoftLibraryLoad->CancelHandle(); // its completion, also one already due, does not run
    SoftLibraryLoad.Reset();
}

ELiberaRuntimeResult ULiberaSpawnableComponent::BindSoftLibraries(TConstArrayView<uint8> bytes, const liberafx::SpawnablePackage& package,
    TArray<uint8>& bound, bool bRestart)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    auto paths = TArray<FSoftObjectPath>{};
    auto error = FString{};
    const auto result = LiberaBindSoftLibraries(*Package, bytes, package, bound, paths, error);
    if (result == ELiberaRuntimeResult::Ok || !paths.IsEmpty() && SoftLibraryLoad.IsValid() && SoftLibraryLoad->IsLoadingInProgress())
        return result;
    if (paths.IsEmpty())
    {
        // Unbound (NotReady) or not fitting (InvalidArgument): the message names the library, its id and the output.
        if (LastError != error) UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s"), *error);
        LastError = error;
        return result;
    }
    SoftLibraryLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(paths, FStreamableDelegate::CreateWeakLambda(this, [this, bRestart]()
    {
        if (!Package) return;
        for (const auto& library : Package->SoftLibraries)
        {
            if (auto* loaded = library.Get()) LoadedLibraries.AddUnique(loaded);
        }
        (void)Play(bRestart);
    }));
    LastError = TEXT("Loading the effect's soft Point Set libraries; it plays once they are loaded.");
    return ELiberaRuntimeResult::NotReady;
}

auto ULiberaSpawnableComponent::Report(ELiberaRuntimeResult result) -> ELiberaRuntimeResult
{
    LastResult = result;
    if (result != ELiberaRuntimeResult::Ok) OnRuntimeError.Broadcast(result);
    return result;
}

bool ULiberaSpawnableComponent::RefreshRendering()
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

void ULiberaSpawnableComponent::DrainEvents()
{
    if (!NativeHost || DebugJobPending()) return;
    ++EventDrainDepth;
    ON_SCOPE_EXIT
    {
        if (--EventDrainDepth == 0) CancelledBatchScopes.Reset();
    };
    auto* current = NativeHost.Get();
    auto generation = HostGeneration;
    auto hostEvents = TArray<FLiberaSpawnableHostEvent>{};
    auto gameIoEvents = TArray<FLiberaGameIoEvent>{};
    auto invalidPortIndex = false;
    auto event = liberafx::SpawnableHostEvent{};
    while (NativeHost->popEvent(event))
    {
        auto hostEvent = FLiberaSpawnableHostEvent{};
        hostEvent.Kind = static_cast<ELiberaSpawnableHostEventKind>(event.kind);
        hostEvent.ContainerId = LiberaGuid(event.containerId);
        hostEvent.InstanceId = static_cast<int64>(event.instanceId);
        hostEvent.TimeSeconds = event.time;
        hostEvent.Seed = static_cast<int64>(event.seed);
        hostEvent.SignalNodeId = LiberaGuid(event.signalNodeId);
        hostEvent.ParentInstanceId = static_cast<int64>(event.parentInstanceId);
        hostEvents.Add(MoveTemp(hostEvent));
    }
    auto ioEvent = liberafx::NamedIoEvent{};
    while (NativeHost->popGameIoEvent(ioEvent))
    {
        auto gameIoEvent = FLiberaGameIoEvent{};
        gameIoEvent.ContainerId = LiberaGuid(ioEvent.identity.containerId);
        gameIoEvent.InstanceId = static_cast<int64>(ioEvent.identity.instanceId);
        gameIoEvent.PortIndex = static_cast<int32>(ioEvent.portIndex);
        gameIoEvent.Kind = LiberaIoEventKind(ioEvent.kind);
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
        const auto wholeForce = hostEvent.Kind == ELiberaSpawnableHostEventKind::ForceTerminated &&
            !hostEvent.ContainerId.IsValid() && hostEvent.InstanceId == 0;
        if (hostEvent.Kind != ELiberaSpawnableHostEventKind::ForceTerminated)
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
        if (RenderState && hostEvent.Kind == ELiberaSpawnableHostEventKind::Spawn)
        {
            // A whole lifetime can complete in one advance; never resurrect its engine objects.
            auto alreadyStopped = hostEvents.ContainsByPredicate([&](const auto& later)
            {
                return (later.Kind == ELiberaSpawnableHostEventKind::ForceTerminated &&
                        !later.ContainerId.IsValid() && later.InstanceId == 0) ||
                    ((later.Kind == ELiberaSpawnableHostEventKind::Stop ||
                      later.Kind == ELiberaSpawnableHostEventKind::ForceTerminated) &&
                     later.ContainerId == hostEvent.ContainerId && later.InstanceId == hostEvent.InstanceId);
            });
            if (!alreadyStopped && !RenderState->Spawn(hostEvent.ContainerId, hostEvent.InstanceId,
                hostEvent.TimeSeconds, static_cast<uint64>(hostEvent.Seed), hostEvent.ParentInstanceId))
            {
                ReleaseHost();
                Report(ELiberaRuntimeResult::UnsupportedBinary);
                return;
            }
        }
        if (RenderState && hostEvent.Kind == ELiberaSpawnableHostEventKind::Stop)
            RenderState->Stop(hostEvent.ContainerId, hostEvent.InstanceId);
        if (!wholeForce && hostEvent.Kind == ELiberaSpawnableHostEventKind::ForceTerminated)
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
    if (invalidPortIndex) Report(ELiberaRuntimeResult::InvalidBinary);
}

void ULiberaSpawnableComponent::ReleaseHost()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    ++HostGeneration;
    ReleaseDebugger();
    if (SkeletalPoseState) SkeletalPoseState->RemoveTickPrerequisites(*this);
    SkeletalPoseState.Reset();
    bSourceInitialAdvancePending = false;
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
    RenderState.Reset();
    NativeHost.Reset();
    LastSimulationBatchSize = 0;
    bIsPlaying = false;
    SetComponentTickEnabled(false);
}

void ULiberaSpawnableComponent::SetCameraView(const FString& View, UCameraComponent* Camera)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // #94 named views: "Game" follows the player's camera and "Menu" uses MenuCamera; other names are set here.
    if (View.IsEmpty()) return;
    if (IsValid(Camera)) CameraViews.Add(View, Camera);
    else CameraViews.Remove(View);
}
