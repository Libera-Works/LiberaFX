// Inspection: CPU particle events and reads, World Field data, GPU Field sources and render statistics.
#include "LibraSpawnableComponent.h"
#include "LibraSpawnableComponentPrivate.h"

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

auto ULibraSpawnableComponent::ReadWorldFieldGpuData(FGuid containerId, int64 instanceId, const uint32*& words, int32& count) const -> ELibraRuntimeResult
{
    check(IsInGameThread()); words=nullptr; count=0;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELibraRuntimeResult::InvalidArgument;
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LibraNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    const std::uint32_t* data=nullptr; std::size_t size=0;
    const auto result=NativeHost->worldFieldGpuData(scope,data,size);
    // No CPU world in this scope (no CPU package): nothing to upload.
    if (result==liberafx::Result::InvalidHandle) return ELibraRuntimeResult::Ok;
    if (result!=liberafx::Result::Ok) return ToLibraResult(result);
    if (size>static_cast<std::size_t>(MAX_int32)) return ELibraRuntimeResult::InvalidArgument;
    words=reinterpret_cast<const uint32*>(data); count=static_cast<int32>(size);
    return ELibraRuntimeResult::Ok;
}

auto ULibraSpawnableComponent::SetGpuFieldSource(uint32 source, const TArray<FString>& tags, const TArray<double>& points,
    const TArray<uint64>& ids) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (points.Num() != ids.Num() * 3) return ELibraRuntimeResult::InvalidArgument;
    TArray<std::string> utf8;
    TArray<const char*> names;
    for (const auto& tag : tags) utf8.Add(std::string(TCHAR_TO_UTF8(*tag)));
    for (const auto& tag : utf8) names.Add(tag.c_str());
    return ToLibraResult(NativeHost->setGpuFieldSource(source, names.GetData(), static_cast<std::size_t>(names.Num()),
        points.GetData(), reinterpret_cast<const std::uint64_t*>(ids.GetData()), static_cast<std::size_t>(ids.Num())));
}

bool ULibraSpawnableComponent::IsGpuFieldSourceCollected(uint32 source) const
{
    check(IsInGameThread());
    return NativeHost && NativeHost->gpuFieldSourceCollected(source);
}

auto ULibraSpawnableComponent::ReadCpuFieldBatch(FGuid containerId, int64 instanceId, int32 field,
    SIZE_T first, liberafx::CpuParticleSnapshot* snapshots, SIZE_T capacity, SIZE_T& written) const -> ELibraRuntimeResult
{
    check(IsInGameThread()); written=0;
    if (DebugJobPending()) return ELibraRuntimeResult::Busy;
    if (!NativeHost) return ELibraRuntimeResult::NotReady;
    if (field<0 || instanceId<0 || containerId.IsValid()!=(instanceId>0)) return ELibraRuntimeResult::InvalidArgument;
    auto scope=liberafx::SpawnableScope{};
    if (containerId.IsValid()) { scope.kind=liberafx::SpawnableScopeKind::Instance; LibraNodeIdBytes(containerId,scope.containerId); scope.instanceId=instanceId; }
    return ToLibraResult(NativeHost->cpuFieldRead(scope,static_cast<std::size_t>(field),first,snapshots,nullptr,capacity,written));
}

auto ULibraSpawnableComponent::ReadCpuParticleRender(FGuid containerId, int64 instanceId, FGuid systemId,
    SIZE_T first, liberafx::RenderParticle* particles, SIZE_T capacity, SIZE_T& written,
    double* custom, SIZE_T customStride) const -> ELibraRuntimeResult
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
    return ToLibraResult(NativeHost->cpuParticleReadRender(scope, bytes, first, particles, capacity, written, custom, customStride));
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
    const auto readResult = NativeHost->cpuParticleReadMaterial(scope, bytes, first, values, capacity, written, customSlots);
    return ToLibraResult(readResult);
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
    return RenderState ? RenderState->DrawCount() : 0;
}
int32 ULibraSpawnableComponent::GetNativeDrawPrimitiveCount() const
{
    return RenderState ? RenderState->NativeDrawPrimitiveCount() : 0;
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
}

void ULibraSpawnableComponent::UpdateOwnerPresentation()
{
    check(IsInGameThread());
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
}
void ULibraSpawnableComponent::GetNativeDraws(TArray<FLibraNativeDrawInfo>& draws) const
{
    draws.Reset();
    if (RenderState)
    {
        RenderState->GetNativeDraws(draws);
    }
}

int32 ULibraSpawnableComponent::GetGpuInstanceCount() const
{
    if (RenderState)
    {
        return RenderState->GpuCount();
    }
    return 0;
}
