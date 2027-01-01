// Game-facing control: signals, game and node properties, owner matrix, time scale, instance targets and values.
#include "Transport/LiberaSharedEffectWorld.h"
#include "Transport/LiberaStage.h"
#include "LiberaEffectPlay.h"
#include "LiberaEffectPlayPrivate.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"

auto FLiberaEffectPlay::DispatchSignal(FGuid nodeId) -> ELiberaRuntimeResult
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

auto FLiberaEffectPlay::SendSignal(FLiberaAnyName name) -> ELiberaRuntimeResult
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

auto FLiberaEffectPlay::SetPropertyValues(FLiberaAnyName name, TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
    if (name.IsEmpty() || values.IsEmpty()) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    return Report(ToLiberaResult(NativeHost()->setGameProperty(liberafx::NameId::of(name.Id), values.GetData(), values.Num())));
}

auto FLiberaEffectPlay::SetPropertySpatial(FLiberaAnyName name, ELiberaSpatialValueKind kind,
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

auto FLiberaEffectPlay::TransformValues(const FTransform& transform) -> TArray<double>
{
    // FMatrix composes row vectors; Core stores row-major for column vectors (translation in the last column).
    const auto matrix = transform.ToMatrixWithScale();
    auto values = TArray<double>{};
    values.SetNumUninitialized(16);
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) values[row * 4 + column] = matrix.M[column][row];
    return values;
}

auto FLiberaEffectPlay::ConvertEffectToWorld(ELiberaSpatialValueKind kind, const TArray<double>& effectValues,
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

liberafx::CoordinateBasis FLiberaEffectPlay::EffectCoordinateBasis() const
{
    return NativeHost() ? NativeHost()->coordinateBasis() :
        liberafx::CoordinateBasis{{Effect().EffectAxes.X, Effect().EffectAxes.Y, Effect().EffectAxes.Z}, Effect().HostUnitsPerMetre};
}

FMatrix FLiberaEffectPlay::EffectToHostMatrix() const
{
    const auto coordinates = NativeHost() ? NativeHost()->coordinateBasis() :
        liberafx::CoordinateBasis{{Effect().EffectAxes.X, Effect().EffectAxes.Y, Effect().EffectAxes.Z}, Effect().HostUnitsPerMetre};
    auto lanes = std::array<double, 16>{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    if (liberafx::convertCoordinates(coordinates, liberafx::SpatialValueKind::CanonicalDrawTransform,
        true, lanes.data(), lanes.size(), lanes.data()) != liberafx::Result::Ok) return FMatrix::Identity;
    auto matrix = FMatrix::Identity;
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix.M[column][row] = lanes[row * 4 + column];
    return matrix;
}

FMatrix FLiberaEffectPlay::EffectToWorldMatrix() const
{
    auto matrix = EffectToHostMatrix();
    matrix.SetOrigin(EffectOriginHost());
    return matrix;
}

FVector FLiberaEffectPlay::EffectOriginHost() const
{
    double host[3]{};
    if (!NativeHost() || NativeHost()->hostOrigin(host) != liberafx::Result::Ok) return FVector::ZeroVector;
    return FVector(host[0], host[1], host[2]);
}

FVector FLiberaEffectPlay::EffectOrigin() const
{
    double effect[3]{};
    if (!NativeHost() || NativeHost()->origin(effect) != liberafx::Result::Ok) return FVector::ZeroVector;
    return FVector(effect[0], effect[1], effect[2]);
}

auto FLiberaEffectPlay::SetOwnerMatrix(const TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
    // #144 stage 5: a 3x4 (12 lanes) or a 4x4 whose last row is (0, 0, 0, 1).
    if (values.Num() != 12 && values.Num() != 16) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    return Report(ToLiberaResult(NativeHost()->setOwnerMatrix(values.GetData(), values.Num())));
}

void FLiberaEffectPlay::SetEffectOrigin(FVector WorldPosition)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    bHasEffectOriginOverride = true;
    EffectOriginOverride = WorldPosition;
}

void FLiberaEffectPlay::ClearEffectOrigin()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    bHasEffectOriginOverride = false;
}

auto FLiberaEffectPlay::SetTimeScale(double ratio) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!FMath::IsFinite(ratio) || ratio < 0 || ratio > 1000000) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (NativeHost()) {
        const auto result = NativeHost()->setTimeScale(ratio);
        if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    }
    return Report(ELiberaRuntimeResult::Ok);
}

auto FLiberaEffectPlay::SetSeed(int64 NewSeed) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (NewSeed < 0 || NewSeed > 0xffffffffll) return Report(ELiberaRuntimeResult::InvalidArgument);
    if (NativeHost()) {
        const auto result = NativeHost()->setSeed(static_cast<uint32>(NewSeed));
        if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    }
    if (bLoading)
    {
        PlaySeed = static_cast<uint32>(NewSeed);
        PlayTrulyRandom.Reset();
    }
    return Report(ELiberaRuntimeResult::Ok);
}

auto FLiberaEffectPlay::GetInstanceSeed() const -> int64
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return NativeHost() ? static_cast<int64>(NativeHost()->instanceSeed()) : static_cast<int64>(PlaySeed.Get(0));
}

auto FLiberaEffectPlay::SetNodeParameters(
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
            if (NativeHost() != current || HostGeneration != generation) return Effect().LastResult;
            result = current->advance(current->timeSnapshot().realTime, 0); // a frame that completes later may have moved it
        }
        return Settle(static_cast<uint8>(result));
    }
    return Report(ELiberaRuntimeResult::Ok);
}

static liberafx::SpawnableDebugTarget LiberaInstanceTarget(int64 generation, const FGuid& containerId, int64 instanceId)
{
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = static_cast<uint64>(generation);
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(containerId, target.scope.containerId);
    target.scope.instanceId = static_cast<uint64>(instanceId);
    return target;
}

auto FLiberaEffectPlay::GetInstanceTarget(FGuid containerId, int64 instanceId, int64& generation) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    generation = 0;
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    auto target = liberafx::SpawnableDebugTarget{};
    auto result = NativeHost()->debugTarget(LiberaInstanceTarget(0, containerId, instanceId).scope, target);
    if (result == liberafx::Result::Ok) generation = static_cast<int64>(target.hostGeneration);
    return ToLiberaResult(result);
}

auto FLiberaEffectPlay::SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaAnyName name, TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!name.bWhole) return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    const auto target = LiberaInstanceTarget(generation, containerId, instanceId);
    return ToLiberaResult(NativeHost()->setInstanceProperty(target, liberafx::NameId::of(name.Id), values.GetData(), values.Num()));
}

auto FLiberaEffectPlay::GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaAnyName name, TArray<double>& values) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    values.Reset();
    if (!name.bWhole) return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    const auto target = LiberaInstanceTarget(generation, containerId, instanceId);
    auto lanes = std::array<double, 16>{};
    auto width = uint8{};
    auto result = NativeHost()->instanceProperty(target, liberafx::NameId::of(name.Id), lanes.data(), width);
    if (result == liberafx::Result::Ok) values.Append(lanes.data(), width);
    return ToLiberaResult(result);
}

auto FLiberaEffectPlay::FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaAnyName name) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!name.bWhole) return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugState) return ELiberaRuntimeResult::Busy;
    const auto target = LiberaInstanceTarget(generation, containerId, instanceId);
    auto result = NativeHost()->fireInstanceSignal(target, liberafx::NameId::of(name.Id));
    return Settle(static_cast<uint8>(result));
}

// #196 (docs/design/signal-values.md): signals that carry a value per firing.
auto FLiberaEffectPlay::SendValuedSignal(FLiberaAnyName name, TConstArrayView<double> values, int32 kind)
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

auto FLiberaEffectPlay::FireInstanceSignalValue(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaAnyName name, TConstArrayView<double> values, int32 kind) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!name.bWhole || values.IsEmpty() || values.Num() > 16)
        return ELiberaRuntimeResult::InvalidArgument;
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugState) return ELiberaRuntimeResult::Busy;
    const auto target = LiberaInstanceTarget(generation, containerId, instanceId);
    auto result = NativeHost()->fireInstanceSignal(target, liberafx::NameId::of(name.Id), values.GetData(),
        static_cast<std::size_t>(values.Num()), kind);
    return Settle(static_cast<uint8>(result));
}
