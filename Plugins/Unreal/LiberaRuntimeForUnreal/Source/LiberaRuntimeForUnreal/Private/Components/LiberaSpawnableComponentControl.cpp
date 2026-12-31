// Game-facing control: signals, game and node properties, owner matrix, time scale, instance targets and values.
#include "Transport/LiberaSharedEffectWorld.h"
#include "Transport/LiberaStage.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaSpawnableComponentPrivate.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"

auto ULiberaSpawnableComponent::DispatchSignal(FGuid nodeId) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
    if (!nodeId.IsValid()) return Report(ELiberaRuntimeResult::InvalidArgument);
    uint8 bytes[16]{};
    LiberaNodeIdBytes(nodeId, bytes);
    if (DebugState)
    {
        auto request = ILiberaStepDebugger::FRequest{};
        request.operation = liberafx::host::SpawnableDebugOperation::Signal;
        FMemory::Memcpy(request.node.data(), bytes, 16);
        return SubmitToDebugger({request});
    }
    auto result = NativeHost()->dispatchSignal(bytes);
    return Settle(static_cast<uint8>(result));
}

auto ULiberaSpawnableComponent::SendSignal(FLiberaAnyName name) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
    if (name.IsEmpty()) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (DebugState)
    {
        auto request = ILiberaStepDebugger::FRequest{};
        const auto utf8Name = FTCHARToUTF8(name.Text);
        if (static_cast<size_t>(utf8Name.Length()) >= request.name.size()) return ELiberaRuntimeResult::InvalidArgument;
        request.operation = liberafx::host::SpawnableDebugOperation::GameSignal;
        FMemory::Memcpy(request.name.data(), utf8Name.Get(), utf8Name.Length());
        return SubmitToDebugger({request});
    }
    auto result = NativeHost()->fireGameSignal(liberafx::NameId::of(name.Id));
    return Settle(static_cast<uint8>(result));
}

auto ULiberaSpawnableComponent::SetPropertyValues(FLiberaAnyName name, TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
    if (name.IsEmpty() || values.IsEmpty()) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    return Report(ToLiberaResult(NativeHost()->setGameProperty(liberafx::NameId::of(name.Id), values.GetData(), values.Num())));
}

auto ULiberaSpawnableComponent::SetPropertySpatial(FLiberaAnyName name, ELiberaSpatialValueKind kind,
    TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
    const auto width = values.Num();
    if (name.IsEmpty() || !liberafx::validSpatialWidth(static_cast<liberafx::SpatialValueKind>(kind), static_cast<std::size_t>(width))) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    return Report(ToLiberaResult(NativeHost()->setGameSpatialProperty(liberafx::NameId::of(name.Id),
        static_cast<liberafx::SpatialValueKind>(kind), values.GetData(), static_cast<std::size_t>(width))));
}

auto ULiberaSpawnableComponent::SetPropertyLocation(FLiberaAnyName name, FVector location) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SetPropertySpatial(name, ELiberaSpatialValueKind::Position, {location.X, location.Y, location.Z});
}

auto ULiberaSpawnableComponent::SetPropertyTransform(FLiberaAnyName name, const FTransform& transform)
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SetPropertySpatial(name, ELiberaSpatialValueKind::Transform, TransformValues(transform));
}

auto ULiberaSpawnableComponent::TransformValues(const FTransform& transform) -> TArray<double>
{
    // FMatrix composes row vectors; Core stores row-major for column vectors (translation in the last column).
    const auto matrix = transform.ToMatrixWithScale();
    auto values = TArray<double>{};
    values.SetNumUninitialized(16);
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) values[row * 4 + column] = matrix.M[column][row];
    return values;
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
    return NativeHost() ? NativeHost()->coordinateBasis() :
        liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre};
}

FMatrix ULiberaSpawnableComponent::EffectToHostMatrix() const
{
    const auto coordinates = NativeHost() ? NativeHost()->coordinateBasis() :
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
    if (!NativeHost() || NativeHost()->hostOrigin(host) != liberafx::Result::Ok) return FVector::ZeroVector;
    return FVector(host[0], host[1], host[2]);
}

FVector ULiberaSpawnableComponent::EffectOrigin() const
{
    double effect[3]{};
    if (!NativeHost() || NativeHost()->origin(effect) != liberafx::Result::Ok) return FVector::ZeroVector;
    return FVector(effect[0], effect[1], effect[2]);
}

auto ULiberaSpawnableComponent::SetPropertyBool(FLiberaAnyName name, bool value) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SetPropertyValues(name, TArray<double>{value ? 1.0 : 0.0});
}

auto ULiberaSpawnableComponent::SetOwnerMatrix(const TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
    // #144 stage 5: a 3x4 (12 lanes) or a 4x4 whose last row is (0, 0, 0, 1).
    if (values.Num() != 12 && values.Num() != 16) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    return Report(ToLiberaResult(NativeHost()->setOwnerMatrix(values.GetData(), values.Num())));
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
    if (NativeHost()) {
        const auto result = NativeHost()->setTimeScale(ratio);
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
    if (NativeHost()) {
        const auto result = NativeHost()->setSeed(static_cast<uint32>(NewSeed));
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
    return NativeHost() ? static_cast<int64>(NativeHost()->instanceSeed()) : static_cast<int64>(PlaySeed.Get(0));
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
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto* current = NativeHost();
    auto generation = HostGeneration;
    auto result = current->setNodeParameters(updates, updateCount);
    if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    if (!bIsPlaying)
    {
        // #376: with a full queue the advance does nothing until its instances are read.
        result = liberafx::Result::QueueRejected;
        for (auto attempt = 0; result == liberafx::Result::QueueRejected && attempt < 16; ++attempt)
        {
            if (attempt) Stage->ApplyScopes(Player.Get());
            if (NativeHost() != current || HostGeneration != generation) return LastResult;
            result = current->advance(current->timeSnapshot().realTime, 0); // a frame that completes later may have moved it
        }
        return Settle(static_cast<uint8>(result));
    }
    return Report(ELiberaRuntimeResult::Ok);
}

auto ULiberaSpawnableComponent::GetInstanceTarget(FGuid containerId, int64 instanceId, int64& generation) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    generation = 0;
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto scope = liberafx::SpawnableScope{};
    scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, scope.containerId);
    scope.instanceId = static_cast<uint64>(instanceId);
    auto target = liberafx::SpawnableDebugTarget{};
    auto result = NativeHost()->debugTarget(scope, target);
    if (result == liberafx::Result::Ok) generation = static_cast<int64>(target.hostGeneration);
    return ToLiberaResult(result);
}

auto ULiberaSpawnableComponent::SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaAnyName name, TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!name.bWhole) return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    return ToLiberaResult(NativeHost()->setInstanceProperty(target, liberafx::NameId::of(name.Id), values.GetData(), values.Num()));
}

auto ULiberaSpawnableComponent::GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaAnyName name, TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    values.Reset();
    if (!name.bWhole) return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    auto lanes = std::array<double, 16>{};
    auto width = uint8{};
    auto result = NativeHost()->instanceProperty(target, liberafx::NameId::of(name.Id), lanes.data(), width);
    if (result == liberafx::Result::Ok) values.Append(lanes.data(), width);
    return ToLiberaResult(result);
}

auto ULiberaSpawnableComponent::FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaAnyName name) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!name.bWhole) return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugState) return ELiberaRuntimeResult::Busy;
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    auto result = NativeHost()->fireInstanceSignal(target, liberafx::NameId::of(name.Id));
    return Settle(static_cast<uint8>(result));
}

// #196 (docs/design/signal-values.md): signals that carry a value per firing.
auto ULiberaSpawnableComponent::SendValuedSignal(FLiberaAnyName name, TConstArrayView<double> values, int32 kind)
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
    if (name.IsEmpty() || values.IsEmpty() || values.Num() > 16) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (DebugState) return ELiberaRuntimeResult::Busy;
    const auto width = static_cast<std::size_t>(values.Num());
    auto result = kind < 0 ? NativeHost()->fireGameSignal(liberafx::NameId::of(name.Id), values.GetData(), width)
        : NativeHost()->fireGameSpatialSignal(liberafx::NameId::of(name.Id), static_cast<liberafx::SpatialValueKind>(kind),
              values.GetData(), width);
    return Settle(static_cast<uint8>(result));
}

auto ULiberaSpawnableComponent::SendSignalValues(FLiberaAnyName name, TConstArrayView<double> values)
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SendValuedSignal(name, values, -1);
}

auto ULiberaSpawnableComponent::SendSignalFloat(FLiberaAnyName name, double value) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SendValuedSignal(name, {value}, -1);
}

auto ULiberaSpawnableComponent::SendSignalColor(FLiberaAnyName name, FLinearColor color) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SendValuedSignal(name, {color.R, color.G, color.B, color.A}, -1);
}

auto ULiberaSpawnableComponent::SendSignalLocation(FLiberaAnyName name, FVector location) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SendValuedSignal(name, {location.X, location.Y, location.Z},
        static_cast<int32>(ELiberaSpatialValueKind::Position));
}

auto ULiberaSpawnableComponent::SendSignalTransform(FLiberaAnyName name, const FTransform& transform)
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SendValuedSignal(name, TransformValues(transform), static_cast<int32>(ELiberaSpatialValueKind::Transform));
}

auto ULiberaSpawnableComponent::SendSignalSpatial(FLiberaAnyName name, ELiberaSpatialValueKind kind,
    TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return SendValuedSignal(name, values, static_cast<int32>(kind));
}

auto ULiberaSpawnableComponent::FireInstanceSignalValue(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaAnyName name, TConstArrayView<double> values, int32 kind) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!name.bWhole || values.IsEmpty() || values.Num() > 16)
        return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugState) return ELiberaRuntimeResult::Busy;
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    auto result = NativeHost()->fireInstanceSignal(target, liberafx::NameId::of(name.Id), values.GetData(),
        static_cast<std::size_t>(values.Num()), kind);
    return Settle(static_cast<uint8>(result));
}

auto ULiberaSpawnableComponent::FireInstanceSignalWithValues(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaAnyName name, TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return FireInstanceSignalValue(generation, containerId, instanceId, name, values, -1);
}

auto ULiberaSpawnableComponent::FireInstanceSpatialSignal(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaAnyName name, ELiberaSpatialValueKind kind, TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return FireInstanceSignalValue(generation, containerId, instanceId, name, values, static_cast<int32>(kind));
}
