// Game-facing control: signals, game and node properties, owner matrix, time scale, instance targets and values.
#include "Transport/LiberaSharedEffectWorld.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaSpawnableComponentPrivate.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"

auto ULiberaSpawnableComponent::DispatchSignal(FGuid nodeId) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
    if (!nodeId.IsValid()) return Report(ELiberaRuntimeResult::InvalidArgument);
    auto generation = HostGeneration;
    uint8 bytes[16]{};
    LiberaNodeIdBytes(nodeId, bytes);
#if PLATFORM_WINDOWS
    if (DebugState) {
        if (EventDrainDepth) return ELiberaRuntimeResult::Busy;
        auto request = liberafx::host::SpawnableDebugJob::Request{};
        request.operation = liberafx::host::SpawnableDebugOperation::Signal;
        FMemory::Memcpy(request.node.data(), bytes, 16);
        auto result = DebugState->Submit(request);
        if (result == liberafx::Result::Ok) SetComponentTickEnabled(true);
        return ToLiberaResult(result);
    }
#endif
    auto result = NativeHost->dispatchSignal(bytes);
    DrainEvents(false); // #290: Output Signals come with the next completed advance
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLiberaResult(result));
}

auto ULiberaSpawnableComponent::SendSignal(const FString& name) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
    if (name.IsEmpty()) return Report(ELiberaRuntimeResult::InvalidArgument);
    auto generation = HostGeneration;
    auto utf8Name = FTCHARToUTF8(*name);
#if PLATFORM_WINDOWS
    if (DebugState) {
        if (EventDrainDepth) return ELiberaRuntimeResult::Busy;
        auto request = liberafx::host::SpawnableDebugJob::Request{};
        if (static_cast<size_t>(utf8Name.Length()) >= request.name.size()) return ELiberaRuntimeResult::InvalidArgument;
        request.operation = liberafx::host::SpawnableDebugOperation::GameSignal;
        FMemory::Memcpy(request.name.data(), utf8Name.Get(), utf8Name.Length());
        auto result = DebugState->Submit(request);
        if (result == liberafx::Result::Ok) SetComponentTickEnabled(true);
        return ToLiberaResult(result);
    }
#endif
    auto result = NativeHost->fireGameSignal(utf8Name.Get());
    DrainEvents(false); // #290: Output Signals come with the next completed advance
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLiberaResult(result));
}

auto ULiberaSpawnableComponent::SetPropertyValues(const FString& name, const TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
    if (name.IsEmpty() || values.IsEmpty()) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto utf8Name = FTCHARToUTF8(*name);
    return Report(ToLiberaResult(NativeHost->setGameProperty(utf8Name.Get(), values.GetData(), values.Num())));
}

auto ULiberaSpawnableComponent::SetPropertySpatial(const FString& name, ELiberaSpatialValueKind kind,
    const TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
    const auto width = values.Num();
    if (name.IsEmpty() || !liberafx::validSpatialWidth(static_cast<liberafx::SpatialValueKind>(kind), static_cast<std::size_t>(width))) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto utf8Name = FTCHARToUTF8(*name);
    return Report(ToLiberaResult(NativeHost->setGameSpatialProperty(utf8Name.Get(),
        static_cast<liberafx::SpatialValueKind>(kind), values.GetData(), static_cast<std::size_t>(width))));
}

auto ULiberaSpawnableComponent::SetPropertyLocation(const FString& name, FVector location) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SetPropertySpatial(name, ELiberaSpatialValueKind::Position, {location.X, location.Y, location.Z});
}

auto ULiberaSpawnableComponent::SetPropertyTransform(const FString& name, const FTransform& transform)
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // FMatrix composes row vectors; Core stores row-major for column vectors (translation in the last column).
    const auto matrix = transform.ToMatrixWithScale();
    auto values = TArray<double>{};
    values.SetNumUninitialized(16);
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) values[row * 4 + column] = matrix.M[column][row];
    return SetPropertySpatial(name, ELiberaSpatialValueKind::Transform, values);
}

auto ULiberaSpawnableComponent::ConvertEffectToWorld(ELiberaSpatialValueKind kind, const TArray<double>& effectValues,
    TArray<double>& worldValues) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    worldValues.Reset();
    const auto width = effectValues.Num(); // effectToWorld checks it
    const auto origin = EffectOriginHost();
    const double host[3]{origin.X, origin.Y, origin.Z};
    worldValues.SetNumZeroed(width);
    if (liberafx::effectToWorld(EffectCoordinateBasis(), static_cast<liberafx::SpatialValueKind>(kind), effectValues.GetData(),
            static_cast<std::size_t>(width), host, worldValues.GetData()) != liberafx::Result::Ok)
    {
        worldValues.Reset();
        return ELiberaRuntimeResult::InvalidArgument;
    }
    return ELiberaRuntimeResult::Ok;
}

FVector ULiberaSpawnableComponent::EffectLocationToWorld(FVector effectLocation) const
{
    auto world = TArray<double>{};
    return ConvertEffectToWorld(ELiberaSpatialValueKind::Position, {effectLocation.X, effectLocation.Y, effectLocation.Z},
        world) == ELiberaRuntimeResult::Ok ? FVector(world[0], world[1], world[2]) : FVector(NAN, NAN, NAN);
}

liberafx::CoordinateBasis ULiberaSpawnableComponent::EffectCoordinateBasis() const
{
    return NativeHost ? NativeHost->coordinateBasis() :
        liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre};
}

FMatrix ULiberaSpawnableComponent::EffectToHostMatrix() const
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

FMatrix ULiberaSpawnableComponent::EffectToWorldMatrix() const
{
    auto matrix = EffectToHostMatrix();
    matrix.SetOrigin(EffectOriginHost());
    return matrix;
}

FVector ULiberaSpawnableComponent::EffectOriginHost() const
{
    double host[3]{};
    if (!NativeHost || NativeHost->hostOrigin(host) != liberafx::Result::Ok) return FVector::ZeroVector;
    return FVector(host[0], host[1], host[2]);
}

FVector ULiberaSpawnableComponent::EffectOrigin() const
{
    double effect[3]{};
    if (!NativeHost || NativeHost->origin(effect) != liberafx::Result::Ok) return FVector::ZeroVector;
    return FVector(effect[0], effect[1], effect[2]);
}

auto ULiberaSpawnableComponent::SetPropertyBool(const FString& name, bool value) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SetPropertyValues(name, TArray<double>{value ? 1.0 : 0.0});
}

auto ULiberaSpawnableComponent::SetOwnerMatrix(const TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
    // #144 stage 5: a 3x4 (12 lanes) or a 4x4 whose last row is (0, 0, 0, 1).
    if (values.Num() != 12 && values.Num() != 16) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    return Report(ToLiberaResult(NativeHost->setOwnerMatrix(values.GetData(), values.Num())));
}

void ULiberaSpawnableComponent::SetEffectOrigin(FVector WorldPosition)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    bHasEffectOriginOverride = true;
    EffectOriginOverride = WorldPosition;
}

void ULiberaSpawnableComponent::ClearEffectOrigin()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    bHasEffectOriginOverride = false;
}

auto ULiberaSpawnableComponent::SetTimeScale(double ratio) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!FMath::IsFinite(ratio) || ratio < 0 || ratio > 1000000) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (NativeHost) {
        const auto result = NativeHost->setTimeScale(ratio);
        if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    }
    TimeScale = ratio;
    return Report(ELiberaRuntimeResult::Ok);
}

auto ULiberaSpawnableComponent::SetSeed(int64 NewSeed) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (NewSeed < 0 || NewSeed > 0xffffffffll) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (NativeHost) {
        const auto result = NativeHost->setSeed(static_cast<uint32>(NewSeed));
        if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    }
    Seed = NewSeed;
    bOverrideSeed = true;
    if (bLoading)
    {
        PlaySeed = static_cast<uint32>(NewSeed);
        PlayTrulyRandom.Reset();
    }
    return Report(ELiberaRuntimeResult::Ok);
}

auto ULiberaSpawnableComponent::GetInstanceSeed() const -> int64
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return NativeHost ? static_cast<int64>(NativeHost->instanceSeed()) : static_cast<int64>(PlaySeed.Get(0));
}

auto ULiberaSpawnableComponent::SetNodeParameter(const FGuid& containerId, const FGuid& nodeId,
    uint32 inputSlot, uint32 component, bool isInt32, int32 intValue, double floatValue) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!nodeId.IsValid()) return ELiberaRuntimeResult::InvalidArgument;
    auto update = liberafx::host::ParameterDeltaUpdate{};
    if (containerId.IsValid()) LiberaNodeIdBytes(containerId, update.containerId);
    LiberaNodeIdBytes(nodeId, update.nodeId);
    update.inputSlot = inputSlot;
    update.component = component;
    update.isInt32 = isInt32;
    update.intValue = intValue;
    update.floatValue = floatValue;
    return SetNodeParameters(&update, 1);
}

auto ULiberaSpawnableComponent::SetNodeParameters(
    const liberafx::host::ParameterDeltaUpdate* updates, std::size_t updateCount) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!updates && updateCount != 0) return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto* current = NativeHost.Get();
    auto generation = HostGeneration;
    auto result = current->setNodeParameters(updates, updateCount);
    if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    if (!bIsPlaying)
    {
        // #376: with a full event queue the advance does nothing until the events are read.
        result = liberafx::Result::QueueRejected;
        for (auto attempt = 0; result == liberafx::Result::QueueRejected && attempt < 16; ++attempt)
        {
            if (attempt) DrainEvents();
            if (NativeHost.Get() != current || HostGeneration != generation) return LastResult;
            result = current->advance(current->timeSnapshot().realTime, 0); // a frame that completes later may have moved it
        }
        if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
        auto snapshot = current->timeSnapshot();
        RealTimeSeconds = snapshot.realTime;
        TimeSeconds = snapshot.effectTime;
        DrainEvents();
        if (NativeHost.Get() != current || HostGeneration != generation) return LastResult;
        if (!RefreshRendering()) return LastResult;
    }
    return Report(ELiberaRuntimeResult::Ok);
}

auto ULiberaSpawnableComponent::GetInstanceTarget(FGuid containerId, int64 instanceId, int64& generation) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    generation = 0;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto scope = liberafx::SpawnableScope{};
    scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, scope.containerId);
    scope.instanceId = static_cast<uint64>(instanceId);
    auto target = liberafx::SpawnableDebugTarget{};
    auto result = NativeHost->debugTarget(scope, target);
    if (result == liberafx::Result::Ok) generation = static_cast<int64>(target.hostGeneration);
    return ToLiberaResult(result);
}

auto ULiberaSpawnableComponent::SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, const TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (name.Len() != FCString::Strlen(*name)) return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    auto utf8 = FTCHARToUTF8(*name);
    return ToLiberaResult(NativeHost->setInstanceProperty(target, utf8.Get(), values.GetData(), values.Num()));
}

auto ULiberaSpawnableComponent::GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    values.Reset();
    if (name.Len() != FCString::Strlen(*name)) return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    auto utf8 = FTCHARToUTF8(*name);
    auto lanes = std::array<double, 16>{};
    auto width = uint8{};
    auto result = NativeHost->instanceProperty(target, utf8.Get(), lanes.data(), width);
    if (result == liberafx::Result::Ok) values.Append(lanes.data(), width);
    return ToLiberaResult(result);
}

auto ULiberaSpawnableComponent::FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (name.Len() != FCString::Strlen(*name)) return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
#if PLATFORM_WINDOWS
    if (DebugState) return ELiberaRuntimeResult::Busy;
#endif
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    auto utf8 = FTCHARToUTF8(*name);
    auto ownerGeneration = HostGeneration;
    auto result = NativeHost->fireInstanceSignal(target, utf8.Get());
    DrainEvents(false); // #290: Output Signals come with the next completed advance
    if (ownerGeneration != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLiberaResult(result));
}

int32 ULiberaSpawnableComponent::HostQualityTier() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!NativeHost) return -1;
    const auto quality = NativeHost->hostQuality();
    return quality.availability == liberafx::HostQualityAvailability::Known ? int32(quality.tier) : -1;
}

liberafx::EffectFinishState ULiberaSpawnableComponent::HostFinishState() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return NativeHost ? NativeHost->finishState() : liberafx::EffectFinishState{};
}

double ULiberaSpawnableComponent::HostScopeAge(const FGuid& containerId, int64 instanceId) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    auto age = 0.0;
    return NativeHost && NativeHost->scopeAge(scope, age) == liberafx::Result::Ok ? age : 0.0;
}

auto ULiberaSpawnableComponent::ReadRootValue(FGuid nodeId, FVector4& value,
    int32& componentCount) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    value = FVector4(0, 0, 0, 0);
    componentCount = 0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (!nodeId.IsValid()) return ELiberaRuntimeResult::InvalidArgument;
    uint8 nodeBytes[16]{};
    auto values = std::array<double, 4>{};
    auto width = uint8{};
    LiberaNodeIdBytes(nodeId, nodeBytes);
    auto result = NativeHost->rootValue(nodeBytes, values.data(), width);
    if (result != liberafx::Result::Ok) return ToLiberaResult(result);
    value = FVector4(values[0], values[1], values[2], values[3]);
    componentCount = width;
    return ELiberaRuntimeResult::Ok;
}

auto ULiberaSpawnableComponent::ReadChildValue(FGuid containerId, int64 instanceId, FGuid nodeId,
    FVector4& value, int32& componentCount) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    value = FVector4(0, 0, 0, 0);
    componentCount = 0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (!containerId.IsValid() || !nodeId.IsValid() || instanceId <= 0)
        return ELiberaRuntimeResult::InvalidArgument;
    uint8 containerBytes[16]{};
    uint8 nodeBytes[16]{};
    auto values = std::array<double, 4>{};
    auto width = uint8{};
    LiberaNodeIdBytes(containerId, containerBytes);
    LiberaNodeIdBytes(nodeId, nodeBytes);
    auto result = NativeHost->childValue(containerBytes, static_cast<liberafx::GeneratorInstanceId>(instanceId),
        nodeBytes, values.data(), width);
    if (result != liberafx::Result::Ok) return ToLiberaResult(result);
    value = FVector4(values[0], values[1], values[2], values[3]);
    componentCount = width;
    return ELiberaRuntimeResult::Ok;
}

auto ULiberaSpawnableComponent::ReadScopeEmissionEnd(FGuid containerId, int64 instanceId,
    double& endTime) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    endTime = 0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        if (instanceId <= 0) return ELiberaRuntimeResult::InvalidArgument;
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    return ToLiberaResult(NativeHost->scopeEmissionEnd(scope, endTime));
}

auto ULiberaSpawnableComponent::ReadScopeEmissionWindow(FGuid containerId, int64 instanceId, double stepStart,
    double scopeStart, double now, bool& bOpen, double& seconds) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    bOpen = false;
    seconds = 0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        if (instanceId <= 0) return ELiberaRuntimeResult::InvalidArgument;
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    auto window = liberafx::host::EmissionWindow{};
    const auto result = liberafx::host::scopeEmissionWindow(*NativeHost, scope, stepStart, scopeStart, now, window);
    bOpen = window.open;
    seconds = window.seconds;
    return ToLiberaResult(result);
}

bool ULiberaSpawnableComponent::ReadInstanceAnchor(FGuid containerId, int64 instanceId, FVector& position) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    position = FVector::ZeroVector;
    if (!NativeHost || DebugJobPending() || !containerId.IsValid() || instanceId <= 0) return false;
    std::uint8_t container[16]{};
    LiberaNodeIdBytes(containerId, container);
    double host[3]{};
    if (NativeHost->instancePosition(container, static_cast<liberafx::GeneratorInstanceId>(instanceId), host) !=
        liberafx::Result::Ok) return false;
    position = FVector(host[0], host[1], host[2]);
    return !position.ContainsNaN();
}

double ULiberaSpawnableComponent::ReadFixedStep(int32& steps) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    steps = 0;
    if (!NativeHost || DebugJobPending()) return 0;
    const auto info = NativeHost->fixedStepInfo();
    steps = static_cast<int32>(info.stepsLastAdvance);
    return info.stepSeconds;
}

auto ULiberaSpawnableComponent::WatchFixedStepValue(FGuid nodeId) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (!nodeId.IsValid()) return ELiberaRuntimeResult::InvalidArgument;
    uint8 nodeBytes[16]{};
    LiberaNodeIdBytes(nodeId, nodeBytes);
    return ToLiberaResult(NativeHost->watchFixedStepValue(nodeBytes));
}

float ULiberaSpawnableComponent::ReadRenderBlend() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost || DebugJobPending()) return -1;
    const auto blend = NativeHost->renderBlend();
    return blend < 1 ? static_cast<float>(blend) : -1.0f;
}

auto ULiberaSpawnableComponent::SetRenderInterpolation(bool bOn) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    return ToLiberaResult(NativeHost->setRenderInterpolation(bOn));
}

auto ULiberaSpawnableComponent::ReadFixedStepTime(int32 step, double& time) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    time = 0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (step < 0) return ELiberaRuntimeResult::InvalidArgument;
    return ToLiberaResult(NativeHost->fixedStepTime(static_cast<uint32>(step), time));
}

auto ULiberaSpawnableComponent::ReadFixedStepValue(FGuid containerId, int64 instanceId, FGuid nodeId, int32 step,
    FVector4& value, int32& componentCount) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    value = FVector4(0, 0, 0, 0);
    componentCount = 0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (!nodeId.IsValid() || step < 0) return ELiberaRuntimeResult::InvalidArgument;
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        if (instanceId <= 0) return ELiberaRuntimeResult::InvalidArgument;
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    uint8 nodeBytes[16]{};
    LiberaNodeIdBytes(nodeId, nodeBytes);
    auto values = std::array<double, 4>{};
    auto width = uint8{};
    const auto result = NativeHost->fixedStepValue(scope, nodeBytes, static_cast<uint32>(step), values.data(), width);
    if (result != liberafx::Result::Ok) return ToLiberaResult(result);
    value = FVector4(values[0], values[1], values[2], values[3]);
    componentCount = width;
    return ELiberaRuntimeResult::Ok;
}

auto ULiberaSpawnableComponent::ReadGpuBirthSpread(FGuid containerId, int64 instanceId, FGuid systemId, int32 step,
    float rows[32]) const -> bool
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost || DebugJobPending() || !systemId.IsValid() || step < 0) return false;
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        if (instanceId <= 0) return false;
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    uint8 system[16]{};
    LiberaNodeIdBytes(systemId, system);
    return NativeHost->gpuBirthSpread(scope, system, static_cast<uint32>(step), rows);
}

// #196 (docs/design/signal-values.md): signals that carry a value per firing.
auto ULiberaSpawnableComponent::SendValuedSignal(const FString& name, const TArray<double>& values, int32 kind)
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
    if (name.IsEmpty() || values.IsEmpty() || values.Num() > 16) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
#if PLATFORM_WINDOWS
    if (DebugState) return ELiberaRuntimeResult::Busy;
#endif
    auto generation = HostGeneration;
    auto utf8Name = FTCHARToUTF8(*name);
    const auto width = static_cast<std::size_t>(values.Num());
    auto result = kind < 0 ? NativeHost->fireGameSignal(utf8Name.Get(), values.GetData(), width)
        : NativeHost->fireGameSpatialSignal(utf8Name.Get(), static_cast<liberafx::SpatialValueKind>(kind),
              values.GetData(), width);
    DrainEvents(false); // #290: Output Signals come with the next completed advance
    if (generation != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLiberaResult(result));
}

auto ULiberaSpawnableComponent::SendSignalValues(const FString& name, const TArray<double>& values)
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SendValuedSignal(name, values, -1);
}

auto ULiberaSpawnableComponent::SendSignalFloat(const FString& name, double value) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SendValuedSignal(name, {value}, -1);
}

auto ULiberaSpawnableComponent::SendSignalColor(const FString& name, FLinearColor color) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SendValuedSignal(name, {color.R, color.G, color.B, color.A}, -1);
}

auto ULiberaSpawnableComponent::SendSignalLocation(const FString& name, FVector location) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SendValuedSignal(name, {location.X, location.Y, location.Z},
        static_cast<int32>(ELiberaSpatialValueKind::Position));
}

auto ULiberaSpawnableComponent::SendSignalTransform(const FString& name, const FTransform& transform)
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // FMatrix composes row vectors; Core stores row-major for column vectors (translation in the last column).
    const auto matrix = transform.ToMatrixWithScale();
    auto values = TArray<double>{};
    values.SetNumUninitialized(16);
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) values[row * 4 + column] = matrix.M[column][row];
    return SendValuedSignal(name, values, static_cast<int32>(ELiberaSpatialValueKind::Transform));
}

auto ULiberaSpawnableComponent::SendSignalSpatial(const FString& name, ELiberaSpatialValueKind kind,
    const TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SendValuedSignal(name, values, static_cast<int32>(kind));
}

auto ULiberaSpawnableComponent::FireInstanceSignalValue(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, const TArray<double>& values, int32 kind) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (name.Len() != FCString::Strlen(*name) || values.IsEmpty() || values.Num() > 16)
        return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
#if PLATFORM_WINDOWS
    if (DebugState) return ELiberaRuntimeResult::Busy;
#endif
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    auto utf8 = FTCHARToUTF8(*name);
    auto ownerGeneration = HostGeneration;
    auto result = NativeHost->fireInstanceSignal(target, utf8.Get(), values.GetData(),
        static_cast<std::size_t>(values.Num()), kind);
    DrainEvents(false); // #290: Output Signals come with the next completed advance
    if (ownerGeneration != HostGeneration || !RefreshRendering()) return LastResult;
    return Report(ToLiberaResult(result));
}

auto ULiberaSpawnableComponent::FireInstanceSignalWithValues(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, const TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return FireInstanceSignalValue(generation, containerId, instanceId, name, values, -1);
}

auto ULiberaSpawnableComponent::FireInstanceSpatialSignal(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, ELiberaSpatialValueKind kind, const TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return FireInstanceSignalValue(generation, containerId, instanceId, name, values, static_cast<int32>(kind));
}
