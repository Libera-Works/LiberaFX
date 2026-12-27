#include "LiberaSpawnableComponent.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "Transport/LiberaHandoffTimings.h"
#include "Render/LiberaGraphics.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "LiberaLibraryAsset.h"
#include "liberafx/engine/Package/LbLibraries.h"
#include "LiberaSpawnableComponentPrivate.h"
#include "Components/LiberaEffectComponent.h"
#include "LiberaAssetOverride.h"
#include "LiberaLibraryBinding.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "LiberaSpriteMaterials.h"

#include <string>
#include <utility>

ULiberaSpawnableComponent::ULiberaSpawnableComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    bAutoActivate = true;
    for (const auto* domain : {TEXT("Mesh"), TEXT("Ribbon")})
    {
        for (const auto* blend : {TEXT("Alpha"), TEXT("Additive"), TEXT("Opaque"), TEXT("Masked")})
        {
            for (const auto* side : {TEXT("Double"), TEXT("Single")})
            {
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
    for (const auto ribbon : {false, true})
    {
        for (const auto blend : {Blend::Alpha, Blend::Additive, Blend::Opaque, Blend::Masked})
        {
            for (auto side = 0; side < 2; ++side)
            {
                auto* material = LiberaProceduralMaterial::Resolve(blend, side == 0, error, ribbon);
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
            for (const auto moving : {false, true}) // #351: the models of a Vertex Animation
            {
                auto* procedural = LiberaProceduralMaterial::ResolveSprite(blend, error, doubleSided, moving);
                if (!procedural) return false;
                defaults->ProceduralMaterialMasters.AddUnique(procedural);
            }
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
    const auto skipSignals = DebugState && DebugState->skipSignals;
#else
    constexpr auto skipSignals = false;
#endif
    DebugState.Reset(); // Disconnect, then join, then remove hooks.
    if (skipSignals && NativeHost) NativeHost->skipGlobalSignals(); // #440
    if (NativeHost) TimeSeconds = NativeHost->timeSnapshot().effectTime;
}

void ULiberaSpawnableComponent::DetachExecutionDebugger()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!DebugState) return;
    auto generation = HostGeneration;
    ReleaseDebugger();
    DrainEvents(false);
    if (HostGeneration == generation) RefreshRendering();
    if (HostGeneration == generation && !bIsPlaying) SetComponentTickEnabled(NeedsIdleTick());
}

void ULiberaSpawnableComponent::BeginPlay()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    Super::BeginPlay();
    if (bUsePreparedHosts && Package)
    {
        Prewarm();
    }
    if (bAutoPlay) Play();
}

void ULiberaSpawnableComponent::EndPlay(const EEndPlayReason::Type endPlayReason)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    EndStates(static_cast<uint8>(liberafx::GoneReason::OwnerGone)); // no Stop of the game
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

void ULiberaSpawnableComponent::OnRegister()
{
    Super::OnRegister();
#if WITH_EDITOR // the engine has the event, and the preview of another renderer, only there
    // It stays while the component is not registered, as it is while the scene is replaced.
    if (!SceneReplaced.IsValid()) SceneReplaced = FWorldDelegates::OnPreRecreateScene.AddUObject(this, &ULiberaSpawnableComponent::BeforeNewScene);
#endif
}

void ULiberaSpawnableComponent::BeforeNewScene(UWorld* world)
{
    if (world != GetWorld()) return;
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!NativeHost || IsOver()) return;
    // Nothing of the old renderer may be drawn by the new one: a GPU program stops the editor below Shader Model 5.
    const auto again = bPaused ? EBeginAgain::Paused : EBeginAgain::Playing;
    ReleaseHost();
    BeginAgain = again;
    SetComponentTickEnabled(true);
}

void ULiberaSpawnableComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    bLoading = false;
    if (SoftLibraryLoad) SoftLibraryLoad->CancelHandle(); // #290: a Play that waits for that load
    ReleaseHost();
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}

auto ULiberaSpawnableComponent::CreateHost() -> ELiberaRuntimeResult
{
    KeptReport.Reset();
    const auto coordinates = liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre};
    if (!liberafx::validCoordinateBasis(coordinates)) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (!Package) return Report(ELiberaRuntimeResult::InvalidArgument);

    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{}; // #394: what other plays of the effect have read already
    // #141: a new host plays the asset's transferred package if the editor sent one (development builds).
    const auto played = LiberaPlayedPackage(*Package);
    auto packageBytes = played.Bytes;
    auto result = liberafx::Result::Ok;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Start_Load);
        result = liberafx::host::processEffectPlans().get(packageBytes.GetData(), packageBytes.Num(), plan);
    }
    if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    const auto ownPlan = plan;
    // #215/#244: an effect with soft Point Set libraries plays the package with each slot bound to the asset's library,
    // once they are loaded (no half-drawn frames).
    auto boundBytes = TArray<uint8>{};
    if (!plan->package().softLibraries.empty())
    {
        const auto bound = BindSoftLibraries(packageBytes, plan->package(), boundBytes);
        if (bLoading) return LastResult = ELiberaRuntimeResult::Ok; // it starts by itself (FinishLoading)
        if (bound != ELiberaRuntimeResult::Ok) return Report(bound);
        packageBytes = boundBytes;
        result = liberafx::host::processEffectPlans().get(packageBytes.GetData(), packageBytes.Num(), plan);
        if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
        if (liberafx::missingLibraries(plan->package()) != 0)
        {
            LastError = FString::Printf(TEXT("%s: a bound soft Point Set library did not register."), *Package->GetName());
            return Report(ELiberaRuntimeResult::NotReady);
        }
    }
    Package->HoldPlans(ownPlan, plan == ownPlan ? nullptr : plan);
    LastError.Reset();
    auto rendering = FLiberaSpawnableRenderStatePtr(new FLiberaSpawnableRenderState(*this));
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Start_PrepareDraws);
        if (!rendering->Prepare(*plan)) return Report(ELiberaRuntimeResult::UnsupportedBinary);
    }
    auto options = liberafx::SpawnableHostOptions{};
    ApplyGroupLimits(options);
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
    {
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Start_Host);
    result = bUsePreparedHosts ? LiberaSharedEffects::Acquire(GetWorld(), packageBytes.GetData(), packageBytes.Num(),
                                                             preparedOptions, host)
                               : liberafx::Result::NotReady;
    if (result==liberafx::Result::NotReady) {
        auto ordinary=std::unique_ptr<liberafx::SpawnableHost>{};
        result=liberafx::SpawnableHost::create(plan,options,projectNodes.GetData(),projectNodes.Num(),ordinary);
        if (result==liberafx::Result::Ok) { host.reset(ordinary.release()); }
    }
    }
    if (result == liberafx::Result::UnsupportedBinary)
        LastError = Package->GetName() + TEXT(": the effect was exported by another version of LIBERA FX. Export it again.");
    if (result == liberafx::Result::InvalidBinary)
        LastError = Package->GetName() + TEXT(": the effect cannot be made from its package (InvalidBinary). If another version of LIBERA FX exported it, export it again.");
    if (result == liberafx::Result::Ok) result = host->setCoordinateBasis(coordinates);
    if (result == liberafx::Result::Ok) result = LiberaReportRenderer(*host, GetWorld(), *Package); // #391
    if (result == liberafx::Result::Ok) result = host->setTimeScale(TimeScale);
    if (result == liberafx::Result::Ok && PlaySeed) result = host->setSeed(*PlaySeed); // #213: before the first advance
    if (result == liberafx::Result::Ok && PlayTrulyRandom) result = host->setTrulyRandomSeed(*PlayTrulyRandom);
    if (result == liberafx::Result::Ok) result = ApplyInstanceOptions(*host); // #289
    if (result == liberafx::Result::Ok && bHasEffectOriginOverride)
    {
        // Before any owner is published, so it fixes O; NotReady: the effect reads no Owner Matrix (O stays zero).
        const double origin[3]{EffectOriginOverride.X, EffectOriginOverride.Y, EffectOriginOverride.Z};
        const auto set = host->setOrigin(origin);
        if (set != liberafx::Result::NotReady) result = set;
    }
    if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    LiberaWarnOfEmptyValues(*host, *Package);
    DeliveringHost = nullptr; // an event of the play before has nothing to read any more
    HeldHost.Reset();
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
    if (!SupplyPointSetMeshes())
    {
        const auto error = LastError;
        ReleaseHost();
        LastError = error;
        return Report(ELiberaRuntimeResult::InvalidArgument);
    }
    if (!NativeHost->package().cpuPrograms.empty())
    {
        PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
    }
    auto spawned = false;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Start_SpawnDraws);
        spawned = RenderState->Spawn(FGuid{}, 0, 0, NativeHost->instanceSeed()); // #213: the root's GPU programs get its seed
    }
    if (!spawned)
    {
        ReleaseHost();
        return Report(ELiberaRuntimeResult::UnsupportedBinary);
    }
    RenderState->CountMissingRenderers(FGuid{}, *NativeHost); // #302
    TimeSeconds = 0;
    bRootFinished = false;
    RealTimeSeconds = 0;
    bForceTerminated = false;
    CancelledBatchScopes.Reset();
    bIsPlaying = true;
    SetComponentTickEnabled(true);
    JoinGlobals();
    JoinStates();
    OnHostStarted.Broadcast();

    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Start_FirstStep);
    auto* current = NativeHost.Get();
    auto generation = HostGeneration;
    result = PublishLiberaFrameInputs(*current, *this);
    if (result == liberafx::Result::Ok) result = current->advance(0, 0);
    DrainEvents(false); // #290: also the start step's Output Signals come with the next completed advance
    if (HostGeneration != generation) return LastResult;
    if (bForceTerminated) return Report(ELiberaRuntimeResult::Ok);
    for (auto attempt = 0; result == liberafx::Result::QueueRejected && attempt < 16; ++attempt)
    {
        result = current->advance(0, 0);
        DrainEvents(false);
        if (HostGeneration != generation) return LastResult;
        if (bForceTerminated) return Report(ELiberaRuntimeResult::Ok);
    }
    if (result != liberafx::Result::Ok)
    {
        if (result != liberafx::Result::QueueRejected)
        {
            ReleaseHost(ToLiberaResult(result));
        }
        return Report(ToLiberaResult(result));
    }
    if (!RefreshRendering()) return LastResult;
    LastResult = ELiberaRuntimeResult::Ok;
    return LastResult;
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
    if (bLoading) return Stop(); // nothing has started that could finish
    if (!NativeHost || bRootFinished || bForceTerminated) return LastResult = ELiberaRuntimeResult::Ok;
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
    DrainEvents(false); // #290: Output Signals come with the next completed advance
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLiberaResult(result));
}

auto ULiberaSpawnableComponent::ForceTerminateChild(FGuid containerId, int64 instanceId) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!containerId.IsValid() || instanceId == 0) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto scope = liberafx::SpawnableScope{};
    scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, scope.containerId);
    scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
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
            CancelledBatchScopes.FindOrAdd(containerId).Add(instanceId);
            if (RenderState) RenderState->Stop(containerId, instanceId);
        }
        if (HostGeneration != generation) return LastResult;
        DrainEvents(false); // releases render/GPU state before broadcasting kind 5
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
    DrainEvents(false); // #290: Output Signals come with the next completed advance
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLiberaResult(result));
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
        if (state->skipSignals) NativeHost->skipGlobalSignals(); // #440
        state->skipSignals = false;
        auto request = state->last;
        auto advance = request.operation == liberafx::host::SpawnableDebugOperation::Advance;
        if (advance) {
            RealTimeSeconds = request.time;
            TimeSeconds = NativeHost->timeSnapshot().effectTime;
        }
        DrainEvents(advance); // #290: what a Signal or Finish causes comes with the next completed advance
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
        if (generation == HostGeneration && !bIsPlaying && !DebugJobPending()) SetComponentTickEnabled(NeedsIdleTick());
        return;
    }
    if (!bIsPlaying)
    {
        if (NeedsIdleTick()) DrainEvents(); // finished: what its end sent
        if (generation == HostGeneration && !bIsPlaying) SetComponentTickEnabled(false);
        return;
    }
    auto request = liberafx::host::SpawnableDebugJob::Request{};
    request.time = RealTimeSeconds + static_cast<double>(deltaTime);
    request.frameDelta = deltaTime;
    if (!FMath::IsFinite(request.time) || !FMath::IsFinite(TimeScale) || TimeScale < 0)
    {
        Fail(ELiberaRuntimeResult::InvalidArgument);
        return;
    }
    auto result = PublishLiberaFrameInputs(*NativeHost, *this);
    state->attempts = 0;
    if (result == liberafx::Result::Ok) result = NativeHost->setTimeScale(TimeScale);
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
    if (const auto again = std::exchange(BeginAgain, EBeginAgain::No); again != EBeginAgain::No && !NativeHost && !bLoading)
    {
        if (Restart() != ELiberaRuntimeResult::Ok) return;
        if (again == EBeginAgain::Paused) SetPaused(true);
    }
    if (DebugState) { TickDebugger(deltaTime); return; }
    if (bLoading)
    {
        // #290: one of the libraries was not bound; the game may have bound it since, or given another effect.
        if (!SoftLibraryLoad && Package && (Package != AwaitedPackage.Get() || Package->SoftLibraries != AwaitedLibraries)) FinishLoading();
        return;
    }
    if (!bIsPlaying || !NativeHost)
    {
        if (NativeHost && bRootFinished && bGameIoWaiting)
        {
            DrainEvents();
            if (!bIsPlaying) SetComponentTickEnabled(NeedsIdleTick());
        }
        return;
    }
    if (!FMath::IsFinite(TimeScale) || TimeScale < 0)
    {
        Fail(ELiberaRuntimeResult::InvalidArgument);
        return;
    }
    auto* current = NativeHost.Get();
    auto generation = HostGeneration;
    auto nextTime = RealTimeSeconds + static_cast<double>(deltaTime);
    if (!FMath::IsFinite(nextTime))
    {
        Fail(ELiberaRuntimeResult::NonFinite);
        return;
    }
    auto result = PublishLiberaFrameInputs(*current, *this);
    if (result == liberafx::Result::Ok) result = current->setTimeScale(TimeScale);
    if (result == liberafx::Result::Ok && bUseSharedSimulation)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Advance_Queue);
        if (LiberaSharedEffects::Queue(*this,*current,generation,nextTime,deltaTime)) return;
    }
    if (result == liberafx::Result::Ok)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CoreAdvance);
        result = current->advance(nextTime, deltaTime);
    }
    CompleteSharedFrame(current,generation,deltaTime,static_cast<uint8>(result));

}

bool ULiberaSpawnableComponent::SharedFrameIsCurrent(liberafx::SpawnableHost* host,uint64 generation) const
{
    // A frame in flight before SetPaused(true) still completes: Core's clock may have moved with it. One that only waits in
    // the queue is dropped (Gather, LiberaSharedEffectWorld.cpp).
    return NativeHost.Get()==host && HostGeneration==generation && (bIsPlaying || bPaused) && !bRootFinished && !bForceTerminated && !DebugState;
}
void ULiberaSpawnableComponent::CollectSharedRender(liberafx::SpawnableHost* host, uint64 generation, FLiberaPrepareDraws& draws)
{
    if (!SharedFrameIsCurrent(host, generation) || !RenderState || DebugJobPending()) return;
    RenderState->CollectPrepared(*host, draws);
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
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CompleteEffect); // #394: the parts below have their own rows
    // The public component mirrors this frame's clock and state, not the previous frame's.
    ON_SCOPE_EXIT
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Effect_Broadcast);
        const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Broadcast);
        if (const auto* effect = PublicEffect(); !effect || !effect->Mirrors(*this)) OnSharedFrameCompleted.Broadcast();
    };
    LastSimulationBatchSize = batchSize;
    auto result=static_cast<liberafx::Result>(status);
    // #376: a refused advance did nothing, the clock included: the retry below asks for this frame's time again.
    const auto frameTime = RealTimeSeconds + deltaTime;
    RealTimeSeconds = current->timeSnapshot().realTime;
    TimeSeconds = current->timeSnapshot().effectTime;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Effect_Events);
        const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Events);
        DrainEvents();
    }
    if (HostGeneration != generation) return;
    if (bForceTerminated) return;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Effect_Statistics);
        const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Statistics);
        ReportStatistics(*current);
    } // #128: engine costs, counted drops and the LiberaFX stat group
    // #256: a frame the host advances again here was prepared for the previous advance.
    if (result == liberafx::Result::QueueRejected && RenderState) RenderState->DiscardPrepared();
    for (auto attempt = 0; result == liberafx::Result::QueueRejected && attempt < 16; ++attempt)
    {
        result = current->advance(frameTime, deltaTime);
        RealTimeSeconds = current->timeSnapshot().realTime;
        TimeSeconds = current->timeSnapshot().effectTime;
        DrainEvents();
        if (HostGeneration != generation) return;
        if (bForceTerminated) return;
    }
    if (result != liberafx::Result::Ok)
    {
        if (result != liberafx::Result::QueueRejected) Fail(ToLiberaResult(result));
        else Report(ToLiberaResult(result));
        return;
    }
    if (!RefreshRendering()) return;
    LastResult = ELiberaRuntimeResult::Ok;
    bRootFinished = current->rootFinished();
    if (bRootFinished)
    {
        bIsPlaying = false;
        SetComponentTickEnabled(NeedsIdleTick());
    }
}

ELiberaRuntimeResult ULiberaSpawnableComponent::Prewarm()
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
    ApplyGroupLimits(options.host);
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
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{}; // #394: Play finds it
    if (const auto read = liberafx::host::processEffectPlans().get(bytes.GetData(), bytes.Num(), plan); read != liberafx::Result::Ok)
        return ToLiberaResult(read);
    const auto ownPlan = plan;
    auto bound = TArray<uint8>{};
    // #244: what Play creates is the package with its soft library slots bound.
    if (!plan->package().softLibraries.empty())
    {
        auto load = TArray<FSoftObjectPath>{};
        auto error = FString{};
        if (LiberaBindSoftLibraries(*Package, bytes, plan->package(), bound, load, error) != ELiberaRuntimeResult::Ok) return ELiberaRuntimeResult::NotReady;
        bytes = bound;
        if (const auto read = liberafx::host::processEffectPlans().get(bytes.GetData(), bytes.Num(), plan); read != liberafx::Result::Ok)
            return ToLiberaResult(read);
    }
    Package->HoldPlans(ownPlan, plan == ownPlan ? nullptr : plan);
    if (!LiberaWithoutGraphics()) plan->readAhead(plan->featureLevel(LiberaRendererId(GetWorld())), true);
    return ToLiberaResult(LiberaSharedEffects::Prepare(GetWorld(),bytes.GetData(),bytes.Num(),options));
}

auto ULiberaSpawnableComponent::Report(ELiberaRuntimeResult result) -> ELiberaRuntimeResult
{
    LastResult = result;
    if (result == ELiberaRuntimeResult::Ok) return result;
    // #290: the event has a message. The message of an earlier error does not explain this one.
    if (LastError.IsEmpty() || LastError == ReportedError)
        LastError = FString::Printf(TEXT("%s: %s."), Package ? *Package->GetName() : TEXT("Libera Effect"),
            *StaticEnum<ELiberaRuntimeResult>()->GetNameStringByValue(static_cast<int64>(result)));
    ReportedError = LastError;
    if (bStarting && !NativeHost)
    {
        bFailed = true; // before the event: a handler reads it, and may stop or play again
        bStarting = false;
    }
    OnError.Broadcast(result, LastError);
    return result;
}

bool ULiberaSpawnableComponent::RefreshRendering()
{
    if (!NativeHost || DebugJobPending()) return false;
    if (RenderState && !RenderState->Update(TimeSeconds, NativeHost->rootFinished()))
    {
        const auto failure = RenderState->FailureResult();
        Fail(failure);
        return false;
    }
    bRootFinished = NativeHost->rootFinished();
    if (bRootFinished)
    {
        bIsPlaying = false;
        SetComponentTickEnabled(NeedsIdleTick());
    }
    return true;
}

void ULiberaSpawnableComponent::DrainEvents(bool withGameIo)
{
    if (!NativeHost || DebugJobPending()) return;
    ++EventDrainDepth;
    ON_SCOPE_EXIT
    {
        if (--EventDrainDepth == 0) CancelledBatchScopes.Reset();
    };
    auto* current = NativeHost.Get();
    auto generation = HostGeneration;
    if (auto* states = States.Get(); states && withGameIo)
    {
        states->DeliverStates(); // #352: that it is hidden or paused comes before its Signals
        if (HostGeneration != generation) return;
    }
    if (!NativeHost->deliveries()) // #394: most effects, in most frames
    {
        bGameIoWaiting = !withGameIo && (bGameIoWaiting || !bRootFinished);
        return;
    }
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
    // Once it is over and its last Signals were delivered, nothing new can wait: a call on a finished effect changes no state.
    bGameIoWaiting = !withGameIo && (bGameIoWaiting || !bRootFinished);
    if (withGameIo && Globals.IsValid()) (void)NativeHost->handOverGlobalSignals(); // the world's frame delivers them
    while (withGameIo && NativeHost->popGameIoEvent(ioEvent))
    {
        auto gameIoEvent = FLiberaGameIoEvent{};
        gameIoEvent.ContainerId = LiberaGuid(ioEvent.identity.containerId);
        gameIoEvent.InstanceId = static_cast<int64>(ioEvent.identity.instanceId);
        gameIoEvent.PortIndex = static_cast<int32>(ioEvent.portIndex);
        gameIoEvent.Kind = LiberaIoEventKind(ioEvent.kind);
        gameIoEvent.bIsColor = ioEvent.isColor;
        gameIoEvent.Values.Append(ioEvent.values, ioEvent.width);
        gameIoEvent.Source = this;
        gameIoEvent.Effect = PublicEffect();
        gameIoEvent.Properties = ioEvent.properties;
        gameIoEvent.EffectId = static_cast<int64>(ioEvent.effect);
        gameIoEvent.InstanceNumber = static_cast<int64>(ioEvent.instance);
        double position[3]{};
        if (liberafx::convertCoordinates(NativeHost->coordinateBasis(), liberafx::SpatialValueKind::Position, true,
                ioEvent.position, 3, position) == liberafx::Result::Ok)
            gameIoEvent.Position = FVector(position[0], position[1], position[2]);
        const auto& ports = NativeHost->package().gameIoPorts;
        if (ioEvent.identity.instanceId != 0) {
            auto name = static_cast<const char*>(nullptr);
            if (NativeHost->instancePortName(ioEvent.identity.containerId, ioEvent.portIndex, name) == liberafx::Result::Ok)
                gameIoEvent.Name = UTF8_TO_TCHAR(name);
            else invalidPortIndex = true;
        }
        else if (ioEvent.portIndex < ports.size())
            gameIoEvent.Name = UTF8_TO_TCHAR(ports[ioEvent.portIndex].name.c_str());
        else
            invalidPortIndex = true;
        gameIoEvent.NameId = FLiberaName::IdOf(*gameIoEvent.Name);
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
                Fail(ELiberaRuntimeResult::UnsupportedBinary);
                return;
            }
            if (!alreadyStopped && NativeHost) RenderState->CountMissingRenderers(hostEvent.ContainerId, *NativeHost); // #302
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
    const auto delivery = FEventDelivery(*this);
    for (auto& gameIoEvent : gameIoEvents)
    {
        if (HostGeneration != generation) return;
        if (bForceTerminated) return;
        // A handler forced this instance: that takes back what it has sent, as in Core's own queue.
        const auto* cancelled = CancelledBatchScopes.Find(gameIoEvent.ContainerId);
        if (cancelled && cancelled->Contains(gameIoEvent.InstanceId)) continue;
        CurrentDelivery = 0;
        if (gameIoEvent.Kind == ELiberaGameIoEventKind::OutputSignal)
        {
            CurrentDelivery = gameIoEvent.Delivery = ++LastDelivery;
            OnSignal.Broadcast(gameIoEvent);
        }
        else OnPropertyChanged.Broadcast(gameIoEvent);
    }
    if (invalidPortIndex) Report(ELiberaRuntimeResult::InvalidBinary);
}

void ULiberaSpawnableComponent::ReleaseHost(ELiberaRuntimeResult Error)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (bKeepsPreviewReport && NativeHost) // #445
    {
        auto text = std::string{};
        const auto error = Error == ELiberaRuntimeResult::ArithmeticOverflow ? liberafx::Result::ArithmeticOverflow : static_cast<liberafx::Result>(Error);
        if (NativeHost->previewReport(error, text) == liberafx::Result::Ok) KeptReport = UTF8_TO_TCHAR(text.c_str());
    }
    ++HostGeneration;
    ReleaseDebugger();
    ReleaseBoneSlots(); // #165
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
    RenderState.Reset();
    if (auto* globals = Globals.Get()) globals->Leave(*this);
    EndStates(static_cast<uint8>(liberafx::GoneReason::OwnerGone)); // unless it knows a better reason
    if (NativeHost && NativeHost.Get() == DeliveringHost) HeldHost = MoveTemp(NativeHost); // its events are with handlers
    NativeHost.Reset();
    bPaused = bGameIoWaiting = false;
    LastSimulationBatchSize = 0;
    bIsPlaying = false;
    SetComponentTickEnabled(false);
}

void ULiberaSpawnableComponent::SetCameraView(const FString& View, UCameraComponent* Camera)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // #94 named views: "Game" follows the player's camera; every other name is set here.
    if (View.IsEmpty()) return;
    if (IsValid(Camera)) CameraViews.Add(FName(*View), Camera);
    else CameraViews.Remove(FName(*View));
}
