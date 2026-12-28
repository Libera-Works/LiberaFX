#include "LiberaSpawnableComponent.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "Transport/LiberaHandoffTimings.h"
#include "Transport/LiberaStage.h"
#include "Render/LiberaGraphics.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "LiberaLibraryAsset.h"
#include "liberafx/engine/Package/LbLibraries.h"
#include "LiberaSpawnableComponentPrivate.h"
#include "Components/LiberaEffectComponent.h"
#include "LiberaAssetOverride.h"
#include "LiberaGlobalGameIo.h"
#include "LiberaLibraryBinding.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "liberafx/engine/Live/LbLiveGame.h"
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

void FLiberaPlayerDeleter::operator()(liberafx::Player* value) const
{
    delete value;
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
    return NativeHost() && !DebugJobPending() ? static_cast<int64>(NativeHost()->debugGeneration()) : 0;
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
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugState || Stage->IsTelling()) return ELiberaRuntimeResult::Busy;
    if (generation <= 0 || static_cast<uint64>(generation) != NativeHost()->debugGeneration())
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
    auto result = NativeHost()->debugTarget(scope, target);
    if (result != liberafx::Result::Ok) return ToLiberaResult(result);
    auto candidate = FLiberaSpawnableDebugStatePtr(
        new FLiberaSpawnableDebugState(*NativeHost(), target, DebugPackageIdentity));
    result = NativeHost()->setDebugHooks(target, candidate->client.hooks());
    if (result != liberafx::Result::Ok) return ToLiberaResult(result);
    candidate->hooked = true;
    if (!candidate->client.start(TCHAR_TO_UTF8(*invitation))) return ELiberaRuntimeResult::InvalidArgument;
    if (result = Player->hold(true); result != liberafx::Result::Ok) return ToLiberaResult(result);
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
    if (!DebugState) return;
#if PLATFORM_WINDOWS
    const auto skipSignals = DebugState->skipSignals;
#else
    constexpr auto skipSignals = false;
#endif
    DebugState.Reset(); // Disconnect, then join, then remove hooks.
    if (!Player) return;
    if (skipSignals && Player->host()) Player->host()->skipGlobalSignals(); // #440
    if (Player->host()) (void)Stage->Native()->gather(*Player);
    (void)Player->hold(false); // it goes on from the time that the worker has reached
}

void ULiberaSpawnableComponent::DetachExecutionDebugger()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!DebugState) return;
    ReleaseDebugger();
    Settle(static_cast<uint8>(liberafx::Result::Ok));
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
    LeaveStage();
    Super::EndPlay(endPlayReason);
}

void ULiberaSpawnableComponent::BeginDestroy()
{
    LeaveStage();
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
        LeaveStage();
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
    if (!NativeHost() || IsOver()) return;
    // Nothing of the old renderer may be drawn by the new one: a GPU program stops the editor below Shader Model 5.
    BeginAgain = bPaused ? EBeginAgain::Paused : EBeginAgain::Playing;
    DropPicture();
    Follow();
}

void ULiberaSpawnableComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    LeaveStage();
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}

auto ULiberaSpawnableComponent::CreateHost() -> ELiberaRuntimeResult
{
    KeptReport.Reset();
    const auto coordinates = liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre};
    if (!liberafx::validCoordinateBasis(coordinates)) return Refuse(ELiberaRuntimeResult::InvalidArgument);
    if (!Package) return Refuse(ELiberaRuntimeResult::InvalidArgument);

    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{}; // #394: what other plays of the effect have read already
    // #141: a new host plays the asset's transferred package if the editor sent one (development builds).
    const auto played = LiberaPlayedPackage(*Package);
    auto packageBytes = played.Bytes;
    auto result = liberafx::Result::Ok;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Start_Load);
        result = liberafx::host::processEffectPlans().get(packageBytes.GetData(), packageBytes.Num(), plan);
    }
    if (result != liberafx::Result::Ok) return Refuse(ToLiberaResult(result));
    const auto ownPlan = plan;
    // #215/#244: an effect with soft Point Set libraries plays the package with each slot bound to the asset's library,
    // once they are loaded (no half-drawn frames).
    auto boundBytes = TArray<uint8>{};
    if (!plan->package().softLibraries.empty())
    {
        const auto bound = BindSoftLibraries(packageBytes, plan->package(), boundBytes);
        if (bLoading) return LastResult = ELiberaRuntimeResult::Ok; // it starts by itself (FinishLoading)
        if (bound != ELiberaRuntimeResult::Ok) return Refuse(bound);
        packageBytes = boundBytes;
        result = liberafx::host::processEffectPlans().get(packageBytes.GetData(), packageBytes.Num(), plan);
        if (result != liberafx::Result::Ok) return Refuse(ToLiberaResult(result));
        if (liberafx::missingLibraries(plan->package()) != 0)
        {
            LastError = FString::Printf(TEXT("%s: a bound soft Point Set library did not register."), *Package->GetName());
            return Refuse(ELiberaRuntimeResult::NotReady);
        }
    }
    Package->HoldPlans(ownPlan, plan == ownPlan ? nullptr : plan);
    LastError.Reset();
    auto rendering = FLiberaSpawnableRenderStatePtr(new FLiberaSpawnableRenderState(*this));
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Start_PrepareDraws);
        if (!rendering->Prepare(*plan)) return Refuse(ELiberaRuntimeResult::UnsupportedBinary);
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
    if (result != liberafx::Result::Ok) return Refuse(ToLiberaResult(result));
    LiberaWarnOfEmptyValues(*host, *Package);
    bPreparedStorage = host.get_deleter().pool != nullptr;
    const auto starting = std::shared_ptr<liberafx::SpawnableHost>(std::move(host));
    TGuardValue<liberafx::SpawnableHost*> start(StartingHost, starting.get());
#if PLATFORM_WINDOWS
    DebugPackageIdentity = liberafx::host::ExecutionDebugProtocol::programIdentity(packageBytes.GetData(), packageBytes.Num());
#endif
    ++HostGeneration;
    bPlayingAssetOverride = played.Override != nullptr;
    RenderState = MoveTemp(rendering);
    if (!SupplyPointSetMeshes()) return Refuse(ELiberaRuntimeResult::InvalidArgument); // it has said why
    if (!starting->package().cpuPrograms.empty()) PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Start_SpawnDraws);
        if (!RenderState->Spawn(FGuid{}, 0, 0, starting->instanceSeed())) // #213: the root's GPU programs get its seed
            return Refuse(ELiberaRuntimeResult::UnsupportedBinary);
    }
    RenderState->CountMissingRenderers(FGuid{}, *starting); // #302
    JoinGlobals(*starting);
    if (const auto* effect = PublicEffect()) effect->CheckSignalBindings();

    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Start_FirstStep);
    result = PublishLiberaFrameInputs(*starting, *this);
    if (result != liberafx::Result::Ok) return Refuse(ToLiberaResult(result));
    result = Player->begin(starting); // its events come with the next frame (#290)
    StartingHost = nullptr;
    if (result != liberafx::Result::Ok)
    {
        KeepReport(starting.get(), ToLiberaResult(result));
        return Refuse(ToLiberaResult(result));
    }
    Stage->Playing.Add(this);
    Stage->ApplyScopes(Player.Get());
    if (!RefreshRendering()) return LastResult;
    return LastResult = ELiberaRuntimeResult::Ok;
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
    if (!Player || !Player->host()) return LastResult = ELiberaRuntimeResult::Ok;
#if PLATFORM_WINDOWS
    if (DebugState) {
        if (Stage->IsTelling()) return ELiberaRuntimeResult::Busy;
        auto request = liberafx::host::SpawnableDebugJob::Request{};
        request.operation = liberafx::host::SpawnableDebugOperation::Finish;
        request.time = seconds;
        auto result = DebugState->Submit(request);
        if (result == liberafx::Result::Ok) SetComponentTickEnabled(true);
        return ToLiberaResult(result);
    }
#endif
    return Settle(static_cast<uint8>(Player->finish(seconds)));
}

auto ULiberaSpawnableComponent::ForceTerminateChild(FGuid containerId, int64 instanceId) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!containerId.IsValid() || instanceId == 0) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto scope = liberafx::SpawnableScope{};
    scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, scope.containerId);
    scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    auto result = NativeHost()->forceTerminate(scope);
    // #376: a full queue takes nothing more until its instances have been read.
    for (auto attempt = 0; result == liberafx::Result::QueueRejected && attempt < 16; ++attempt)
    {
        const auto generation = HostGeneration;
        Stage->ApplyScopes(Player.Get());
        if (HostGeneration != generation) return LastResult;
        result = NativeHost()->forceTerminate(scope);
    }
    return Settle(static_cast<uint8>(result));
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
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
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
        if (Stage->IsTelling()) return ELiberaRuntimeResult::Busy;
        auto request = liberafx::host::SpawnableDebugJob::Request{};
        request.operation = liberafx::host::SpawnableDebugOperation::NotifyEnd;
        request.scope = scope;
        FMemory::Memcpy(request.node.data(), nodeBytes, 16);
        auto result = DebugState->Submit(request);
        if (result == liberafx::Result::Ok) SetComponentTickEnabled(true);
        return ToLiberaResult(result);
    }
#endif
    return Settle(static_cast<uint8>(NativeHost()->notifyEndRequest(scope, nodeBytes)));
}

void ULiberaSpawnableComponent::TickDebugger(float deltaTime)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
#if PLATFORM_WINDOWS
    if (!DebugState || !NativeHost()) return;
    auto generation = HostGeneration;
    auto* state = DebugState.Get();
    if (state->job.pending())
    {
        if (!state->scheduler.IsCompleted()) return;
        auto result = liberafx::Result::NotReady;
        if (state->job.poll(result) != liberafx::Result::Ok) return;
        state->scheduler.Wait();
        if (state->skipSignals) NativeHost()->skipGlobalSignals(); // #440
        state->skipSignals = false;
        // What the step has to tell comes with the next frame, also while the debugger holds the effect.
        (void)Stage->Native()->gather(*Player);
        const auto advance = state->last.operation == liberafx::host::SpawnableDebugOperation::Advance;
        if (advance && result == liberafx::Result::QueueRejected && ++state->attempts < 16)
        {
            const auto request = state->last;
            result = state->Submit(request);
            if (result == liberafx::Result::Ok) return;
        }
        if (result != liberafx::Result::Ok && advance) Fail(ToLiberaResult(result));
        else Settle(static_cast<uint8>(result));
        return;
    }
    if (!bIsPlaying)
    {
        Follow();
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
    auto result = PublishLiberaFrameInputs(*NativeHost(), *this);
    state->attempts = 0;
    if (result == liberafx::Result::Ok) result = NativeHost()->setTimeScale(TimeScale);
    if (result == liberafx::Result::Ok) result = state->Submit(request);
    if (result != liberafx::Result::Ok) Fail(ToLiberaResult(result));
#endif
}

// Instances are for C++ only, and they come and go by the thousand: they are not told while nobody listens.
static constexpr auto kLbHeardAlways = ~liberafx::stageEventBit(liberafx::StageEventKind::Instance);

void ULiberaSpawnableComponent::TickComponent(float deltaTime, ELevelTick tickType,
    FActorComponentTickFunction* tickFunction)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_SpawnableAdvance);
    Super::TickComponent(deltaTime, tickType, tickFunction);
    deltaTime = TimeSourceDelta(deltaTime); // #289
    if (const auto again = std::exchange(BeginAgain, EBeginAgain::No); again != EBeginAgain::No && !bLoading)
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
    if (!bIsPlaying && !WaitsForItsEnd()) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Advance_Queue);
    const auto* effect = PublicEffect();
    Player->setHeard(OnHostEvent.IsBound() || (effect && effect->OnHostEvent.IsBound()) ? ~0u : kLbHeardAlways);
    const auto keep = Stage;
    const auto self = TWeakObjectPtr<ULiberaSpawnableComponent>(this);
    const auto result = LiberaSharedEffects::Add(*this, *Player, *keep, deltaTime, TimeScale, AloneWorld);
    if (!self.IsValid() || result == liberafx::Result::Ok || result == liberafx::Result::NotReady) return;
    LastResult = ToLiberaResult(result);
    Follow();
}

// ---- The frame of the effects (#574, docs/design/playback-object.md) ----

bool ULiberaSpawnableComponent::WriteInputs(liberafx::SpawnableHost& host)
{
    if (!Player || Player->host() != &host) return false;
    const auto result = PublishLiberaFrameInputs(host, *this);
    if (result != liberafx::Result::Ok) Fail(ToLiberaResult(result));
    return result == liberafx::Result::Ok;
}

void ULiberaSpawnableComponent::CollectSharedRender(const liberafx::StageItem& item, FLiberaPrepareDraws& draws)
{
    if (!Player || !RenderState || item.result != liberafx::Result::Ok || Player->valueHost() != item.host) return;
    RenderState->CollectPrepared(*item.host, draws);
}

void ULiberaSpawnableComponent::ScopeChanged(const liberafx::StageScopeChange& change)
{
    if (!Player || !RenderState || change.play != Player->playNumber()) return;
    const auto container = LiberaGuid(change.event.containerId);
    const auto instance = static_cast<int64>(change.event.instanceId);
    if (!change.began)
    {
        RenderState->Stop(container, instance);
        return;
    }
    const auto spawned = RenderState->Spawn(container, instance, change.event.time, change.event.seed, static_cast<int64>(change.event.parentInstanceId));
    if (!spawned) Fail(ELiberaRuntimeResult::UnsupportedBinary);
    else if (RenderState && NativeHost()) RenderState->CountMissingRenderers(container, *NativeHost()); // #302
}

void ULiberaSpawnableComponent::DrawFrame(const liberafx::StageItem& item, int32 batchSize)
{
    if (!Player || Player->playNumber() != item.play) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CompleteEffect); // #394: the parts below have their own rows
    LastSimulationBatchSize = batchSize;
    if (item.result != liberafx::Result::Ok || Player->valueHost() != item.host)
    {
        if (RenderState && Player->state() == liberafx::PlayState::Failed) KeepReport(item.host, ToLiberaResult(item.result));
        Follow(); // the play has ended in the advance: its picture goes
        return;
    }
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Effect_Statistics);
        const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Statistics);
        ReportStatistics(*item.host); // #128: engine costs, counted drops and the LiberaFX stat group
    }
    if (RefreshRendering()) LastResult = ELiberaRuntimeResult::Ok;
}

bool ULiberaSpawnableComponent::EnsurePlayer()
{
    auto stage = LiberaSharedEffects::StageOf(GetWorld());
    if (Player && Stage == stage) return true;
    if (Player) LeaveStage();
    Stage = MoveTemp(stage);
    if (!Stage) return false;
    Player.Reset(new liberafx::Player(Stage->Native(), FLiberaStage::User(*this)));
    Player->setHeard(kLbHeardAlways); // a play can be over before its first tick
    return true;
}

void ULiberaSpawnableComponent::LeaveStage()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    bLoading = false;
    BeginAgain = EBeginAgain::No;
    if (SoftLibraryLoad) SoftLibraryLoad->CancelHandle(); // #290: a Play that waits for that load
    SoftLibraryLoad.Reset();
    KeepReport(NativeHost(), ELiberaRuntimeResult::Ok);
    ReleaseDebugger();
    if (Player) Stage->Leave(Player.Release());
    DropPicture();
    AloneWorld.Reset();
    if (Stage) Stage->Playing.Remove(this);
    bIsPlaying = bRootFinished = bPaused = false;
    TimeSeconds = RealTimeSeconds = 0;
    SetComponentTickEnabled(false);
}

liberafx::SpawnableHost* ULiberaSpawnableComponent::NativeHost() const
{
    return StartingHost ? StartingHost : Player ? Player->valueHost() : nullptr;
}

uint32 ULiberaSpawnableComponent::GetPlayNumber() const { return Player ? Player->playNumber() : 0; }

void ULiberaSpawnableComponent::Follow()
{
    if (!Player || DebugJobPending()) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Effect_Broadcast);
    const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Broadcast);
    const auto* host = Player->valueHost();
    TimeSeconds = Player->effectTime();
    RealTimeSeconds = Player->realTime();
    bRootFinished = host && host->rootFinished();
    bPaused = Player->paused();
    bIsPlaying = Player->host() && !bRootFinished && !bPaused;
    if (!host && RenderState) DropPicture();
    auto* effect = PublicEffect();
    if (effect && effect->PackagePlayback == this)
    {
        if (!effect->Mirrors(*this)) effect->SyncPackageState();
    }
    else SetComponentTickEnabled(bIsPlaying || WaitsForItsEnd() || NeedsIdleTick() || DebugState != nullptr);
}

// Finish(0) ends an effect inside the call: its last Signals and its end come with the next frame, also of a paused one.
bool ULiberaSpawnableComponent::WaitsForItsEnd() const { return bRootFinished && Player && Player->host(); }

ELiberaRuntimeResult ULiberaSpawnableComponent::Settle(uint8 status)
{
    const auto generation = HostGeneration;
    Stage->ApplyScopes(Player.Get());
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLiberaResult(static_cast<liberafx::Result>(status)));
}

// The events of this component, one by one; every handler may destroy it.
void ULiberaSpawnableComponent::Hear(const liberafx::StageEvent& event, int64 delivery)
{
    const auto self = TWeakObjectPtr<ULiberaSpawnableComponent>(this);
    Follow();
    const auto effect = TWeakObjectPtr<ULiberaEffectComponent>(PublicEffect());
    if (event.kind == liberafx::StageEventKind::Instance)
    {
        const auto& native = *event.lifecycle;
        auto told = FLiberaSpawnableHostEvent{};
        told.Kind = static_cast<ELiberaSpawnableHostEventKind>(native.kind);
        told.ContainerId = LiberaGuid(native.containerId);
        told.InstanceId = static_cast<int64>(native.instanceId);
        told.TimeSeconds = native.time;
        told.Seed = static_cast<int64>(native.seed);
        told.SignalNodeId = LiberaGuid(native.signalNodeId);
        told.ParentInstanceId = static_cast<int64>(native.parentInstanceId);
        OnHostEvent.Broadcast(told);
        if (effect.IsValid()) effect->OnHostEvent.Broadcast(told);
    }
    else if (event.kind == liberafx::StageEventKind::Error)
    {
        const auto result = ToLiberaResult(event.result);
        auto message = FString(UTF8_TO_TCHAR(event.message));
        if (message.Equals(UTF8_TO_TCHAR(liberafx::host::resultName(event.result).c_str()))) message = ErrorText(result);
        if (event.play == GetPlayNumber())
        {
            LastResult = result;
            LastError = ReportedError = message;
            Follow();
        }
        OnError.Broadcast(result, message);
        if (effect.IsValid()) effect->OnError.Broadcast(result, message);
    }
    else if (event.kind == liberafx::StageEventKind::Finished)
    {
        if (effect.IsValid()) effect->HearFinished(static_cast<ELiberaFinishReason>(event.finish), event.play, event.playsAgain);
    }
    else if (event.signal && event.host)
    {
        const auto signal = event.kind == liberafx::StageEventKind::Signal;
        const auto heard = signal ? OnSignal.IsBound() || (effect.IsValid() && effect->HearsSignals())
                                  : OnPropertyChanged.IsBound() || (effect.IsValid() && effect->OnPropertyChanged.IsBound());
        if (!heard) return;
        const auto& native = *event.signal;
        auto told = FLiberaGameIoEvent{};
        told.ContainerId = LiberaGuid(native.identity.containerId);
        told.InstanceId = static_cast<int64>(native.identity.instanceId);
        told.PortIndex = static_cast<int32>(native.portIndex);
        told.Kind = LiberaIoEventKind(native.kind);
        told.bIsColor = native.isColor;
        told.Values.Append(native.values, native.width);
        told.Source = this;
        told.Effect = effect.Get();
        told.Properties = native.properties;
        told.EffectId = static_cast<int64>(native.effect);
        told.InstanceNumber = static_cast<int64>(native.instance);
        told.Delivery = signal ? delivery : 0;
        double position[3]{};
        if (liberafx::convertCoordinates(event.host->coordinateBasis(), liberafx::SpatialValueKind::Position, true, native.position, 3, position) ==
            liberafx::Result::Ok)
            told.Position = FVector(position[0], position[1], position[2]);
        const auto& ports = event.host->package().gameIoPorts;
        auto name = static_cast<const char*>(nullptr);
        if (native.identity.instanceId != 0)
        {
            if (event.host->instancePortName(native.identity.containerId, native.portIndex, name) != liberafx::Result::Ok) name = nullptr;
        }
        else if (native.portIndex < ports.size()) name = ports[native.portIndex].name.c_str();
        if (!name)
        {
            Report(ELiberaRuntimeResult::InvalidBinary);
            return;
        }
        told.Name = UTF8_TO_TCHAR(name);
        told.NameId = FLiberaName::IdOf(*told.Name);
        (signal ? OnSignal : OnPropertyChanged).Broadcast(told);
        if (!effect.IsValid()) return;
        if (signal) effect->HearSignal(told);
        else effect->OnPropertyChanged.Broadcast(told);
    }
    if (self.IsValid()) Follow();
}

liberafx::SpawnableHost* ULiberaSpawnableComponent::RenderHost() const
{
    return DebugJobPending() ? nullptr : NativeHost();
}
ELiberaTopologyBackend ULiberaSpawnableComponent::GetTopologyBackendInUse() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return NativeHost() && NativeHost()->topologyBackend() == liberafx::TopologyBackend::ComputeOnly
        ? ELiberaTopologyBackend::ComputeOnly : ELiberaTopologyBackend::Parent;
}
bool ULiberaSpawnableComponent::UsesPreparedStorage() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return NativeHost() && bPreparedStorage;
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

FString ULiberaSpawnableComponent::ErrorText(ELiberaRuntimeResult result) const
{
    return FString::Printf(TEXT("%s: %s."), Package ? *Package->GetName() : TEXT("Libera Effect"),
        *StaticEnum<ELiberaRuntimeResult>()->GetNameStringByValue(static_cast<int64>(result)));
}

// The answer of a call: On Error does not come for it. An error of the play itself comes with the frame (Refuse, Fail).
auto ULiberaSpawnableComponent::Report(ELiberaRuntimeResult result) -> ELiberaRuntimeResult
{
    LastResult = result;
    if (result == ELiberaRuntimeResult::Ok) return result;
    // The message of an earlier error does not explain this one.
    if (LastError.IsEmpty() || LastError == ReportedError) LastError = ErrorText(result);
    ReportedError = LastError;
    if (auto* effect = PublicEffect(); effect && effect->PackagePlayback == this) effect->SyncPackageState();
    return result;
}

static liberafx::Result ToCoreResult(ELiberaRuntimeResult result)
{
    return result == ELiberaRuntimeResult::ArithmeticOverflow ? liberafx::Result::ArithmeticOverflow : static_cast<liberafx::Result>(result);
}

ELiberaRuntimeResult ULiberaSpawnableComponent::Refuse(ELiberaRuntimeResult result)
{
    if (LastError.IsEmpty() || LastError == ReportedError) LastError = ErrorText(result);
    ReportedError = LastError;
    LastResult = result;
    StartingHost = nullptr;
    (void)Player->fail(ToCoreResult(result), TCHAR_TO_UTF8(*LastError));
    Follow();
    return result;
}

auto ULiberaSpawnableComponent::Fail(ELiberaRuntimeResult result) -> ELiberaRuntimeResult
{
    KeepReport(NativeHost(), result);
    ReleaseDebugger();
    return Refuse(result);
}

void ULiberaSpawnableComponent::KeepReport(const liberafx::SpawnableHost* host, ELiberaRuntimeResult error)
{
    if (!bKeepsPreviewReport || !host) return; // #445
    auto text = std::string{};
    if (host->previewReport(ToCoreResult(error), text) == liberafx::Result::Ok) KeptReport = UTF8_TO_TCHAR(text.c_str());
}

bool ULiberaSpawnableComponent::RefreshRendering()
{
    if (!NativeHost() || DebugJobPending()) return false;
    Follow();
    if (RenderState && !RenderState->Update(TimeSeconds, NativeHost()->rootFinished()))
    {
        Fail(RenderState->FailureResult());
        return false;
    }
    return true;
}

void ULiberaSpawnableComponent::DropPicture()
{
    ++HostGeneration;
    ReleaseDebugger();
    ReleaseBoneSlots(); // #165
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
    RenderState.Reset();
    LastSimulationBatchSize = 0;
}

void ULiberaSpawnableComponent::SetCameraView(const FString& View, UCameraComponent* Camera)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // #94 named views: "Game" follows the player's camera; every other name is set here.
    if (View.IsEmpty()) return;
    if (IsValid(Camera)) CameraViews.Add(FName(*View), Camera);
    else CameraViews.Remove(FName(*View));
}
