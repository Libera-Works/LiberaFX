// Inspection: the one way to the host (AccessHost), what games read of an effect, and render statistics.
#include "Transport/LiberaSharedEffectWorld.h"
#include "LiberaEffectPlay.h"
#include "LiberaEffectPlayPrivate.h"

FLiberaHostAccess FLiberaEffectPlay::AccessHost(FGuid containerId, int64 instanceId) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    auto access = FLiberaHostAccess{};
    if (DebugJobPending()) access.Result = ELiberaRuntimeResult::Busy; // the debugger's worker has it
    else if (!NativeHost()) access.Result = ELiberaRuntimeResult::NotReady;
    else if (instanceId < 0 || containerId.IsValid() != (instanceId > 0)) access.Result = ELiberaRuntimeResult::InvalidArgument;
    else
    {
        access.Host = NativeHost();
        access.Result = ELiberaRuntimeResult::Ok;
        if (containerId.IsValid())
        {
            access.Scope.kind = liberafx::SpawnableScopeKind::Instance;
            LiberaNodeIdBytes(containerId, access.Scope.containerId);
            access.Scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instanceId);
        }
    }
    return access;
}

ELiberaRuntimeResult FLiberaHostAccess::ReadValue(const FGuid& node, FVector4& value, int32& width, int32 step) const
{
    value = FVector4(0, 0, 0, 0);
    width = 0;
    if (!Host) return Result;
    if (!node.IsValid()) return ELiberaRuntimeResult::InvalidArgument;
    const auto bytes = FLiberaNodeBytes(node);
    double values[4]{};
    auto count = uint8{};
    const auto read = step >= 0 ? Host->fixedStepValue(Scope, bytes, static_cast<uint32>(step), values, count)
        : Container() ? Host->childValue(Scope.containerId, Scope.instanceId, bytes, values, count) : Host->rootValue(bytes, values, count);
    if (read != liberafx::Result::Ok) return ToLiberaResult(read);
    value = FVector4(values[0], values[1], values[2], values[3]);
    width = count;
    return ELiberaRuntimeResult::Ok;
}

liberafx::EffectFinishState FLiberaEffectPlay::HostFinishState() const
{
    const auto host = AccessHost();
    return host ? host->finishState() : liberafx::EffectFinishState{};
}

liberafx::ScopeClock FLiberaEffectPlay::HostScopeClock(const FGuid& containerId, int64 instanceId) const
{
    auto clock = liberafx::ScopeClock{};
    if (const auto host = AccessHost(containerId, instanceId)) static_cast<void>(host->scopeClock(host.Scope, clock)); // zeros for a scope that is gone
    return clock;
}

auto FLiberaEffectPlay::ReadRootValue(FGuid nodeId, FVector4& value, int32& componentCount) const -> ELiberaRuntimeResult
{
    return AccessHost().ReadValue(nodeId, value, componentCount);
}

auto FLiberaEffectPlay::ReadChildValue(FGuid containerId, int64 instanceId, FGuid nodeId, FVector4& value, int32& componentCount) const
    -> ELiberaRuntimeResult
{
    auto host = AccessHost(containerId, instanceId);
    if (host && !host.Container()) host = {nullptr, {}, ELiberaRuntimeResult::InvalidArgument};
    return host.ReadValue(nodeId, value, componentCount);
}

auto FLiberaEffectPlay::ReadCpuParticleCount(FGuid systemId, uint32& count) const -> ELiberaRuntimeResult
{
    return ReadCpuParticleCount(FGuid{}, 0, systemId, count);
}

auto FLiberaEffectPlay::ReadCpuParticleCount(FGuid containerId, int64 instanceId, FGuid systemId, uint32& count) const
    -> ELiberaRuntimeResult
{
    count = 0;
    const auto host = AccessHost(containerId, instanceId);
    if (!host) return host.Result;
    if (!systemId.IsValid()) return ELiberaRuntimeResult::InvalidArgument;
    auto particles = std::size_t{};
    const auto result = host->cpuParticleCount(host.Scope, FLiberaNodeBytes(systemId), particles);
    if (result == liberafx::Result::Ok) count = static_cast<uint32>(particles);
    return ToLiberaResult(result);
}

auto FLiberaEffectPlay::ReadCpuParticleBatch(FGuid containerId, int64 instanceId, FGuid systemId, SIZE_T first,
    liberafx::CpuParticleSnapshot* snapshots, liberafx::CpuParticleTiming* timings, SIZE_T capacity, SIZE_T& written) const
    -> ELiberaRuntimeResult
{
    written = 0;
    const auto host = AccessHost(containerId, instanceId);
    if (!host) return host.Result;
    if (!systemId.IsValid()) return ELiberaRuntimeResult::InvalidArgument;
    return ToLiberaResult(host->cpuParticleRead(host.Scope, FLiberaNodeBytes(systemId), first, snapshots, timings, capacity, written));
}

auto FLiberaEffectPlay::ReadCpuParticleAt(FGuid systemId, SIZE_T index,
    uint64& particleId, double& positionX, double& positionY, double& positionZ,
    double& colorR, double& colorG, double& colorB, double& colorA,
    double& sizeX, double& sizeY) const -> ELiberaRuntimeResult
{
    return ReadCpuParticleAt(FGuid{}, 0, systemId, index, particleId,
        positionX, positionY, positionZ, colorR, colorG, colorB, colorA, sizeX, sizeY);
}

auto FLiberaEffectPlay::ReadCpuParticleAt(FGuid containerId, int64 instanceId,
    FGuid systemId, SIZE_T index, uint64& particleId,
    double& positionX, double& positionY, double& positionZ,
    double& colorR, double& colorG, double& colorB, double& colorA,
    double& sizeX, double& sizeY) const -> ELiberaRuntimeResult
{
    particleId = 0;
    const auto host = AccessHost(containerId, instanceId);
    if (!host) return host.Result;
    if (!systemId.IsValid()) return ELiberaRuntimeResult::InvalidArgument;
    auto particle = liberafx::CpuParticleSnapshot{};
    const auto result = host->cpuParticleAt(host.Scope, FLiberaNodeBytes(systemId), index, particle);
    if (result != liberafx::Result::Ok) return ToLiberaResult(result);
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

float FLiberaEffectPlay::ReadRenderBlend() const
{
    const auto host = AccessHost();
    const auto blend = host ? host->renderBlend() : 1.0;
    return blend < 1 ? static_cast<float>(blend) : -1.0f;
}

auto FLiberaEffectPlay::SetRenderInterpolation(bool bOn) -> ELiberaRuntimeResult
{
    const auto host = AccessHost();
    return host ? ToLiberaResult(host->setRenderInterpolation(bOn)) : host.Result;
}

int32 FLiberaEffectPlay::GetRenderObjectCount() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return RenderState ? RenderState->DrawCount() : 0;
}
uint64 FLiberaEffectPlay::GetRetainedRenderBytes() const
{
    const auto* host = NativeHost();
    return host ? host->graphicsMemory() : 0;
}
void FLiberaEffectPlay::GetNativeRenderSubmissionStats(int32& logicalRenderObjects,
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

void FLiberaEffectPlay::GetTopologyRibbons(TArray<float>& vertices, int64& computeUpdates, int64& cpuUpdates,
    int32& lastFallback) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    vertices.Reset();
    computeUpdates = cpuUpdates = 0;
    lastFallback = 0;
    if (RenderState) RenderState->GetTopologyRibbons(vertices, computeUpdates, cpuUpdates, lastFallback);
}

void FLiberaEffectPlay::UpdateOwnerPresentation()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (RenderState)
    {
        RenderState->UpdateOwnerPresentation();
    }
}

void FLiberaEffectPlay::GetNativeDraws(TArray<FLiberaNativeDrawInfo>& draws) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    draws.Reset();
    if (RenderState)
    {
        RenderState->GetNativeDraws(draws);
    }
}

void FLiberaEffectPlay::GetNativePrimitiveSortInfo(TArray<FLiberaNativePrimitiveSortInfo>& primitives) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    primitives.Reset();
    if (RenderState) RenderState->GetPrimitiveSortInfo(primitives);
}

void FLiberaEffectPlay::GetDrawVisibility(int64& builtFrames, int64& skippedFrames, int32& skippingDraws) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    builtFrames = skippedFrames = 0;
    skippingDraws = 0;
    if (RenderState) RenderState->GetDrawVisibility(builtFrames, skippedFrames, skippingDraws);
}

void FLiberaEffectPlay::GetGpuRuntimes(TArray<FLiberaGpuEffectRuntime*>& runtimes) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (RenderState) RenderState->GetGpuRuntimes(runtimes);
}

int32 FLiberaEffectPlay::GetGpuInstanceCount() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (RenderState)
    {
        return RenderState->GpuCount();
    }
    return 0;
}
