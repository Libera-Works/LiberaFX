#include "LibraSpawnableComponent.h"
#include "LibraSpawnableComponentPrivate.h"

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
                const auto name = FString::Printf(TEXT("M_Procedural_%s_%s_%s"), domain, blend, side);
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
    Stop();
    Super::EndPlay(endPlayReason);
}

void ULibraSpawnableComponent::BeginDestroy()
{
    ReleaseHost();
    Super::BeginDestroy();
}

void ULibraSpawnableComponent::OnUnregister()
{
    Super::OnUnregister();
}

void ULibraSpawnableComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    ReleaseHost();
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}

auto ULibraSpawnableComponent::Play(bool bRestart) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    const auto coordinates = liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre};
    if (!liberafx::validCoordinateBasis(coordinates)) return Report(ELibraRuntimeResult::InvalidArgument);
    if (!IsRegistered()) return Report(ELibraRuntimeResult::NotReady);
    if (!Package) return Report(ELibraRuntimeResult::InvalidArgument);
    if (bStopping) return Report(ELibraRuntimeResult::Busy);
    if (NativeHost && !bRestart)
    {
        if (bRootFinished) return Report(ELibraRuntimeResult::NotReady);
        bIsPlaying = true;
        SetComponentTickEnabled(true);
        return ELibraRuntimeResult::Ok;
    }
    if (NativeHost)
    {
        auto stopResult = Stop();
        if (stopResult != ELibraRuntimeResult::Ok) return stopResult;
    }

    auto package = liberafx::SpawnablePackage{};
    auto packageBytes = Package->GetPackageBytes();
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

void ULibraSpawnableComponent::Pause()
{
    check(IsInGameThread());
    bIsPlaying = false;
    SetComponentTickEnabled(DebugJobPending());
}

void ULibraSpawnableComponent::Deactivate()
{
    Super::Deactivate();
}

auto ULibraSpawnableComponent::RequestNaturalEnd() -> ELibraRuntimeResult
{
    check(IsInGameThread());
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
    // The public component mirrors this frame's clock and state, not the previous frame's.
    ON_SCOPE_EXIT { OnSharedFrameCompleted.Broadcast(); };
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
    if (!IsInGameThread() || !Package) { return ELibraRuntimeResult::NotReady; }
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
    bSourceInitialAdvancePending = false;
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
    RenderState.Reset();
    NativeHost.Reset();
    LastSimulationBatchSize = 0;
    bIsPlaying = false;
    SetComponentTickEnabled(false);
}
