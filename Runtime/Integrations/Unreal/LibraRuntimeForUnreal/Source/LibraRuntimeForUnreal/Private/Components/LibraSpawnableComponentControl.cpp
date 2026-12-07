// Game-facing control: signals, game and node properties, owner matrix, time scale, instance targets and values.
#include "LibraSpawnableComponent.h"
#include "LibraSpawnableComponentPrivate.h"

auto ULibraSpawnableComponent::DispatchSignal(FGuid nodeId) -> ELibraRuntimeResult
{
    check(IsInGameThread());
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
    if (!NativeHost) return Report(ELibraRuntimeResult::NotReady);
    if (name.IsEmpty() || values.IsEmpty()) return Report(ELibraRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    auto utf8Name = FTCHARToUTF8(*name);
    return Report(ToLibraResult(NativeHost->setGameProperty(utf8Name.Get(), values.GetData(), values.Num())));
}

liberafx::CoordinateBasis ULibraSpawnableComponent::EffectCoordinateBasis() const
{
    return NativeHost ? NativeHost->coordinateBasis() :
        liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre};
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
    if (!NativeHost) return Report(ELibraRuntimeResult::NotReady);
    if (values.Num() != 16) return Report(ELibraRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    return Report(ToLibraResult(NativeHost->setOwnerMatrix(values.GetData(), values.Num())));
}

auto ULibraSpawnableComponent::SetTimeScale(double ratio) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!FMath::IsFinite(ratio) || ratio < 0 || ratio > 1000000) return Report(ELibraRuntimeResult::InvalidArgument);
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
