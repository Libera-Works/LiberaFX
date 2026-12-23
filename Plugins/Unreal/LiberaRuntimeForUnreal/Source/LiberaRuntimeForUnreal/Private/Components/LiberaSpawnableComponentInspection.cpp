// Inspection: CPU particle events and reads, World Field data, GPU Field sources and render statistics.
#include "Transport/LiberaSharedEffectWorld.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaSpawnableComponentPrivate.h"
#include "liberafx/engine/Renderer/LbRibbonParticleValues.h"

ELiberaRuntimeResult ULiberaSpawnableComponent::PopCpuParticleEvent(
    FLiberaCpuParticleEvent& particleEvent, bool& hasEvent)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return PopScopedCpuParticleEvent(FGuid{}, 0, particleEvent, hasEvent);
}

ELiberaRuntimeResult ULiberaSpawnableComponent::PopScopedCpuParticleEvent(
    FGuid containerId, int64 instanceId, FLiberaCpuParticleEvent& particleEvent, bool& hasEvent)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    particleEvent = {};
    hasEvent = false;
    if (!IsInGameThread() || DebugJobPending())
    {
        return ELiberaRuntimeResult::Busy;
    }
    if (!NativeHost)
    {
        return ELiberaRuntimeResult::NotReady;
    }
    if (instanceId < 0 || containerId.IsValid() != (instanceId > 0))
    {
        return ELiberaRuntimeResult::InvalidArgument;
    }
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    auto event = liberafx::CpuParticleEvent{};
    hasEvent = NativeHost->popCpuParticleEvent(scope, event);
    if (hasEvent)
    {
        particleEvent.SystemId = LiberaGuid(event.systemId);
        particleEvent.NodeId = LiberaGuid(event.nodeId);
        particleEvent.ParticleId = FString::Printf(TEXT("%llu"), static_cast<unsigned long long>(event.particleId));
        particleEvent.Time = event.time;
        particleEvent.Values = FVector4(event.values[0], event.values[1], event.values[2], event.values[3]);
        particleEvent.Kind = static_cast<int32>(event.kind);
        particleEvent.Width = static_cast<int32>(event.width);
    }
    return ELiberaRuntimeResult::Ok;
}

auto ULiberaSpawnableComponent::ReadCpuParticleCount(FGuid systemId, uint32& count) const
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return ReadCpuParticleCount(FGuid{}, 0, systemId, count);
}

auto ULiberaSpawnableComponent::ReadCpuParticleCount(FGuid containerId, int64 instanceId,
    FGuid systemId, uint32& count) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    count = 0;
    if (DebugJobPending())
    {
        return ELiberaRuntimeResult::Busy;
    }
    if (!NativeHost)
    {
        return ELiberaRuntimeResult::NotReady;
    }
    if (!systemId.IsValid() || instanceId < 0 || containerId.IsValid() != (instanceId > 0))
    {
        return ELiberaRuntimeResult::InvalidArgument;
    }
    uint8 systemBytes[16]{};
    LiberaNodeIdBytes(systemId, systemBytes);
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    auto nativeCount = std::size_t{};
    auto result = NativeHost->cpuParticleCount(scope, systemBytes, nativeCount);
    if (result != liberafx::Result::Ok)
    {
        return ToLiberaResult(result);
    }
    if (nativeCount > MAX_uint32)
    {
        return ELiberaRuntimeResult::InvalidBinary;
    }
    count = static_cast<uint32>(nativeCount);
    return ELiberaRuntimeResult::Ok;
}

auto ULiberaSpawnableComponent::ReadCpuParticleBatch(FGuid containerId, int64 instanceId, FGuid systemId,
    SIZE_T first, liberafx::CpuParticleSnapshot* snapshots, liberafx::CpuParticleTiming* timings,
    SIZE_T capacity, SIZE_T& written) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread()); written=0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (!systemId.IsValid() || instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELiberaRuntimeResult::InvalidArgument;
    uint8 bytes[16]{}; LiberaNodeIdBytes(systemId,bytes);
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    return ToLiberaResult(NativeHost->cpuParticleRead(scope,bytes,first,snapshots,timings,capacity,written));
}

auto ULiberaSpawnableComponent::ReadWorldFieldGpuData(FGuid containerId, int64 instanceId, const uint32*& words, int32& count) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread()); words=nullptr; count=0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELiberaRuntimeResult::InvalidArgument;
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    const std::uint32_t* data=nullptr; std::size_t size=0;
    const auto result=NativeHost->worldFieldGpuData(scope,data,size);
    // No CPU world in this scope (no CPU package): nothing to upload.
    if (result==liberafx::Result::InvalidHandle) return ELiberaRuntimeResult::Ok;
    if (result!=liberafx::Result::Ok) return ToLiberaResult(result);
    if (size>static_cast<std::size_t>(MAX_int32)) return ELiberaRuntimeResult::InvalidArgument;
    words=reinterpret_cast<const uint32*>(data); count=static_cast<int32>(size);
    return ELiberaRuntimeResult::Ok;
}

auto ULiberaSpawnableComponent::ReadGpuPointSetReadBack(FGuid containerId, int64 instanceId, uint32 set, bool& wanted) const
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread()); wanted=false;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELiberaRuntimeResult::InvalidArgument;
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    const auto result=NativeHost->gpuPointSetReadBack(scope,set,wanted);
    // No CPU world in this scope: no CPU reader, no readback.
    if (result==liberafx::Result::InvalidHandle) { wanted=false; return ELiberaRuntimeResult::Ok; }
    return ToLiberaResult(result);
}

auto ULiberaSpawnableComponent::SetGpuPointSet(FGuid containerId, int64 instanceId, uint32 set, const uint32* words, int32 count)
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (!words || count<=0 || instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELiberaRuntimeResult::InvalidArgument;
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    return ToLiberaResult(NativeHost->setGpuPointSet(scope,set,words,static_cast<std::uint64_t>(count)));
}

auto ULiberaSpawnableComponent::SetGpuFieldSource(uint32 source, const TArray<FString>& tags, const TArray<double>& points,
    const TArray<uint64>& ids) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (points.Num() != ids.Num() * 3) return ELiberaRuntimeResult::InvalidArgument;
    TArray<std::string> utf8;
    TArray<const char*> names;
    for (const auto& tag : tags) utf8.Add(std::string(TCHAR_TO_UTF8(*tag)));
    for (const auto& tag : utf8) names.Add(tag.c_str());
    return ToLiberaResult(NativeHost->setGpuFieldSource(source, names.GetData(), static_cast<std::size_t>(names.Num()),
        points.GetData(), reinterpret_cast<const std::uint64_t*>(ids.GetData()), static_cast<std::size_t>(ids.Num())));
}

auto ULiberaSpawnableComponent::SetGpuFieldSourceDrawMatrix(uint32 source, const double* matrix) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    return ToLiberaResult(NativeHost->setGpuFieldSourceDrawMatrix(source, matrix));
}

auto ULiberaSpawnableComponent::SetFieldSourceScope(liberafx::FieldSourceKind kind, uint32 source, FGuid containerId, int64 instanceId)
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELiberaRuntimeResult::InvalidArgument;
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    return ToLiberaResult(NativeHost->setFieldSourceScope(kind,source,scope));
}

auto ULiberaSpawnableComponent::ReadFieldOrigin(FGuid containerId, int64 instanceId, double (&origin)[3]) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELiberaRuntimeResult::InvalidArgument;
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    return ToLiberaResult(NativeHost->fieldOrigin(scope,origin));
}

bool ULiberaSpawnableComponent::IsGpuFieldSourceCollected(uint32 source) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    return NativeHost && NativeHost->gpuFieldSourceCollected(source);
}

bool ULiberaSpawnableComponent::IsGpuSystemStopped(FGuid containerId, FGuid nodeId) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost || !nodeId.IsValid()) return false;
    uint8 containerBytes[16]{};
    uint8 nodeBytes[16]{};
    LiberaNodeIdBytes(nodeId, nodeBytes);
    if (containerId.IsValid()) LiberaNodeIdBytes(containerId, containerBytes);
    return NativeHost->gpuSystemStopped(containerId.IsValid() ? containerBytes : nullptr, nodeBytes);
}

auto ULiberaSpawnableComponent::SetFluidFieldSource(uint32 source, const TArray<FString>& tags, const double* domainToEffect,
    const double* boxMin, const double* boxSize, const uint32* dims, const float* cells) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    TArray<std::string> utf8;
    TArray<const char*> names;
    for (const auto& tag : tags) utf8.Add(std::string(TCHAR_TO_UTF8(*tag)));
    for (const auto& tag : utf8) names.Add(tag.c_str());
    return ToLiberaResult(NativeHost->setFluidFieldSource(source, names.GetData(), static_cast<std::size_t>(names.Num()),
        domainToEffect, boxMin, boxSize, dims, cells));
}

bool ULiberaSpawnableComponent::IsFluidFieldSourceCollected(uint32 source) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    return NativeHost && NativeHost->fluidFieldSourceCollected(source);
}

auto ULiberaSpawnableComponent::SetParticleFieldSource(uint32 source, uint32 field, const uint32* dims, const uint32* cells)
    -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    return ToLiberaResult(NativeHost->setParticleFieldSource(source, field, dims, cells));
}

bool ULiberaSpawnableComponent::IsParticleFieldSourceCollected(uint32 source) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    return NativeHost && NativeHost->particleFieldSourceCollected(source);
}

auto ULiberaSpawnableComponent::ReadCpuFieldBatch(FGuid containerId, int64 instanceId, int32 field,
    SIZE_T first, liberafx::CpuParticleSnapshot* snapshots, SIZE_T capacity, SIZE_T& written) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread()); written=0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (field<0 || instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELiberaRuntimeResult::InvalidArgument;
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    return ToLiberaResult(NativeHost->cpuFieldRead(scope,static_cast<std::size_t>(field),first,snapshots,nullptr,capacity,written));
}

auto ULiberaSpawnableComponent::ReadCpuBrokenLinks(FGuid containerId, int64 instanceId, FGuid systemId, int32 field,
    std::vector<uint64_t>& pairs) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread()); pairs.clear();
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELiberaRuntimeResult::InvalidArgument;
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    uint8 system[16];
    LiberaNodeIdBytes(systemId,system);
    return ToLiberaResult(NativeHost->cpuBrokenLinks(scope,system,field,pairs));
}

auto ULiberaSpawnableComponent::ReadRibbonParticleValues(FGuid containerId, int64 instanceId,
    const liberafx::ribbon_adapter::Definition& ribbon, uint32 first, float* rows, uint32 capacity, uint32& written) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread()); written = 0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (instanceId < 0 || containerId.IsValid() != (instanceId > 0)) return ELiberaRuntimeResult::InvalidArgument;
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind = liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId, scope.containerId); scope.instanceId = instanceId; }
    return ToLiberaResult(liberafx::ribbon_adapter::readRibbonParticleValues(*NativeHost, scope, ribbon, first, rows, capacity, written));
}

auto ULiberaSpawnableComponent::ReadPointSet(FGuid containerId, int64 instanceId, SIZE_T index,
    liberafx::point_set::PointSet& set) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (instanceId < 0 || containerId.IsValid() != (instanceId > 0)) return ELiberaRuntimeResult::InvalidArgument;
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = instanceId;
    }
    return ToLiberaResult(NativeHost->pointSet(scope, index, set));
}

auto ULiberaSpawnableComponent::ReadCpuParticleRender(FGuid containerId, int64 instanceId, FGuid systemId,
    SIZE_T first, liberafx::RenderParticle* particles, SIZE_T capacity, SIZE_T& written,
    double* custom, SIZE_T customStride) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread()); written = 0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (!systemId.IsValid() || instanceId < 0 || containerId.IsValid() != (instanceId > 0)) return ELiberaRuntimeResult::InvalidArgument;
    uint8 bytes[16]{}; LiberaNodeIdBytes(systemId, bytes);
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId, scope.containerId); scope.instanceId = instanceId;
    }
    return ToLiberaResult(NativeHost->cpuParticleReadRender(scope, bytes, first, particles, capacity, written, custom, customStride));
}

auto ULiberaSpawnableComponent::ReadCpuParticleMaterialBatch(FGuid containerId, int64 instanceId, FGuid systemId,
    SIZE_T first, LiberaParticleMaterialValues* values, SIZE_T capacity, SIZE_T& written, const uint32* customSlots) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread()); written = 0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (!systemId.IsValid() || instanceId < 0 || containerId.IsValid() != (instanceId > 0)) return ELiberaRuntimeResult::InvalidArgument;
    uint8 bytes[16]{}; LiberaNodeIdBytes(systemId, bytes);
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId, scope.containerId); scope.instanceId = instanceId;
    }
    const auto readResult = NativeHost->cpuParticleReadMaterial(scope, bytes, first, values, capacity, written, customSlots);
    return ToLiberaResult(readResult);
}

auto ULiberaSpawnableComponent::ReadCpuParticleMaterialCustom(FGuid containerId, int64 instanceId, FGuid systemId,
    SIZE_T first, const uint32* slots, SIZE_T slotCount, float* values, SIZE_T capacity, SIZE_T& written) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread()); written = 0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (!systemId.IsValid() || instanceId < 0 || containerId.IsValid() != (instanceId > 0)) return ELiberaRuntimeResult::InvalidArgument;
    uint8 bytes[16]{}; LiberaNodeIdBytes(systemId, bytes);
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind = liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId, scope.containerId); scope.instanceId = instanceId; }
    return ToLiberaResult(NativeHost->cpuParticleReadMaterialCustom(scope, bytes, first, slots, slotCount, values, capacity, written));
}

auto ULiberaSpawnableComponent::ReadCpuParticleTiming(FGuid containerId, int64 instanceId,
    FGuid systemId, SIZE_T index, double& age, double& life) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread()); age=life=0;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (!systemId.IsValid() || instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELiberaRuntimeResult::InvalidArgument;
    uint8 bytes[16]{}; LiberaNodeIdBytes(systemId,bytes);
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LiberaNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    auto timing=liberafx::CpuParticleTiming{};
    const auto result=NativeHost->cpuParticleTiming(scope,bytes,index,timing);
    if (result==liberafx::Result::Ok) { age=timing.age; life=timing.life; }
    return ToLiberaResult(result);
}

auto ULiberaSpawnableComponent::ReadCpuParticleAt(FGuid systemId, SIZE_T index,
    uint64& particleId, double& positionX, double& positionY, double& positionZ,
    double& colorR, double& colorG, double& colorB, double& colorA,
    double& sizeX, double& sizeY) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return ReadCpuParticleAt(FGuid{}, 0, systemId, index, particleId,
        positionX, positionY, positionZ, colorR, colorG, colorB, colorA, sizeX, sizeY);
}

auto ULiberaSpawnableComponent::ReadCpuParticleAt(FGuid containerId, int64 instanceId,
    FGuid systemId, SIZE_T index, uint64& particleId,
    double& positionX, double& positionY, double& positionZ,
    double& colorR, double& colorG, double& colorB, double& colorA,
    double& sizeX, double& sizeY) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    particleId = 0;
    if (DebugJobPending())
    {
        return ELiberaRuntimeResult::Busy;
    }
    if (!NativeHost)
    {
        return ELiberaRuntimeResult::NotReady;
    }
    if (!systemId.IsValid() || instanceId < 0 || containerId.IsValid() != (instanceId > 0))
    {
        return ELiberaRuntimeResult::InvalidArgument;
    }
    uint8 systemBytes[16]{};
    LiberaNodeIdBytes(systemId, systemBytes);
    auto scope = liberafx::SpawnableScope{};
    if (containerId.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(containerId, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
    }
    auto particle = liberafx::CpuParticleSnapshot{};
    const auto result = NativeHost->cpuParticleAt(scope, systemBytes, index, particle);
    if (result != liberafx::Result::Ok)
    {
        return ToLiberaResult(result);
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
    return ELiberaRuntimeResult::Ok;
}

int32 ULiberaSpawnableComponent::GetRenderObjectCount() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return RenderState ? RenderState->DrawCount() : 0;
}
uint64 ULiberaSpawnableComponent::GetRetainedRenderBytes() const { return RenderState ? RenderState->RetainedBytes() : 0; }
void ULiberaSpawnableComponent::GetNativeRenderSubmissionStats(int32& logicalRenderObjects,
    int32& nativePrimitives, int32& opaqueBatches, int32& cpuParticleBatches,
    int32& liveCpuParticles, int32& allocatedInstanceCapacity, uint64& submittedBytes) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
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
}

void ULiberaSpawnableComponent::GetTopologyRibbons(TArray<float>& vertices, int64& computeUpdates, int64& cpuUpdates,
    int32& lastFallback) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    vertices.Reset();
    computeUpdates = cpuUpdates = 0;
    lastFallback = 0;
    if (RenderState) RenderState->GetTopologyRibbons(vertices, computeUpdates, cpuUpdates, lastFallback);
}

void ULiberaSpawnableComponent::UpdateOwnerPresentation()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (RenderState)
    {
        RenderState->UpdateOwnerPresentation();
    }
}

void ULiberaSpawnableComponent::GetNativeDraws(TArray<FLiberaNativeDrawInfo>& draws) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    draws.Reset();
    if (RenderState)
    {
        RenderState->GetNativeDraws(draws);
    }
}

void ULiberaSpawnableComponent::GetNativePrimitiveSortInfo(TArray<FLiberaNativePrimitiveSortInfo>& primitives) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    primitives.Reset();
    if (RenderState) RenderState->GetPrimitiveSortInfo(primitives);
}

void ULiberaSpawnableComponent::GetDrawVisibility(int64& builtFrames, int64& skippedFrames, int32& skippingDraws) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    builtFrames = skippedFrames = 0;
    skippingDraws = 0;
    if (RenderState) RenderState->GetDrawVisibility(builtFrames, skippedFrames, skippingDraws);
}

int32 ULiberaSpawnableComponent::GetGpuInstanceCount() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (RenderState)
    {
        return RenderState->GpuCount();
    }
    return 0;
}
