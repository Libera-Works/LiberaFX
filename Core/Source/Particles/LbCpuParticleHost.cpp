#include "../Host/LbSpawnableHostInternal.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include <cstring>
#include <algorithm>
#include <cmath>

namespace liberafx {
auto SpawnableHost::cpuParticleCount(const std::uint8_t id[16], std::size_t& out) const noexcept -> Result
{
    return cpuParticleCount(SpawnableScope{}, id, out);
}
auto SpawnableHost::sampleWorldField(std::size_t field, const double* positions, std::size_t count, double* out) -> Result
{
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (!impl_->cpuParticles) return Result::InvalidHandle;
    if (!impl_->selfFieldFrame) return Result::NotReady;
    try
    {
        return impl_->cpuParticles->sampleWorldField(*impl_->selfFieldFrame, reinterpret_cast<std::uintptr_t>(this),
            impl_->rootScope.age, field, positions, count, out);
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}
auto SpawnableHost::freezePointSet(std::size_t index, std::vector<float>& points, std::vector<std::uint32_t>& indices,
    std::uint8_t& primitive) const -> Result
{
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (!impl_->cpuParticles) return Result::InvalidHandle;
    try { return impl_->cpuParticles->freezePointSet(index, points, indices, primitive); }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}
auto SpawnableHost::pointSet(const SpawnableScope& scope, std::size_t index, point_set::PointSet& set) const noexcept -> Result
{
    if (!spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    const auto* world = impl_->cpuParticles.get();
    if (scope.kind == SpawnableScopeKind::Instance)
    {
        auto state = impl_->findTemplate(scope.containerId);
        auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
        world = instance ? instance->cpuParticles.get() : nullptr;
    }
    if (!world) return Result::InvalidHandle;
    return world->pointSet(index, set);
}
auto SpawnableHost::cpuWorldFieldGrid(std::size_t field, std::uint32_t dims[3], double& cell, std::vector<float>& xyz) const -> Result
{
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    return impl_->cpuParticles ? impl_->cpuParticles->fieldGrid(field, dims, cell, xyz) : Result::InvalidHandle;
}
auto SpawnableHost::cpuParticleAt(const std::uint8_t id[16], std::size_t index, CpuParticleSnapshot& out) const noexcept -> Result
{
    return cpuParticleAt(SpawnableScope{}, id, index, out);
}
auto SpawnableHost::cpuParticleCount(const SpawnableScope& scope,
                                    const std::uint8_t id[16],
                                    std::size_t& out) const noexcept -> Result
{
    out = 0;
    if (!id)
    {
        return Result::InvalidArgument;
    }
    if (impl_->operationActive)
    {
        return Result::Busy;
    }
    if (impl_->failure != Result::Ok)
    {
        return impl_->failure;
    }
    if (!spawnable_host_detail::validScope(scope))
    {
        return Result::InvalidArgument;
    }
    if (scope.kind == SpawnableScopeKind::Effect)
    {
        return impl_->cpuParticles
                   ? impl_->cpuParticles->count(id, out)
                   : Result::InvalidHandle;
    }
    auto state = impl_->findTemplate(scope.containerId);
    auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles
               ? instance->cpuParticles->count(id, out)
               : Result::InvalidHandle;
}
auto SpawnableHost::cpuParticleAt(const SpawnableScope& scope,
                                  const std::uint8_t id[16],
                                  std::size_t index,
                                  CpuParticleSnapshot& out) const noexcept -> Result
{
    out = {};
    if (!id)
    {
        return Result::InvalidArgument;
    }
    if (impl_->operationActive)
    {
        return Result::Busy;
    }
    if (impl_->failure != Result::Ok)
    {
        return impl_->failure;
    }
    if (!spawnable_host_detail::validScope(scope))
    {
        return Result::InvalidArgument;
    }
    if (scope.kind == SpawnableScopeKind::Effect)
    {
        return impl_->cpuParticles
                   ? impl_->cpuParticles->at(id, index, out, impl_->renderBlend())
                   : Result::InvalidHandle;
    }
    auto state = impl_->findTemplate(scope.containerId);
    auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles
               ? instance->cpuParticles->at(id, index, out, impl_->renderBlend())
               : Result::InvalidHandle;
}
auto SpawnableHost::cpuParticleTiming(const SpawnableScope& scope, const std::uint8_t id[16],
    std::size_t index, CpuParticleTiming& out) const noexcept -> Result
{
    out = {};
    if (!id || !spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (scope.kind == SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->timing(id,index,out,impl_->renderBlend()) : Result::InvalidHandle;
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state,scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->timing(id,index,out,impl_->renderBlend()) : Result::InvalidHandle;
}

auto SpawnableHost::cpuParticleRead(const SpawnableScope& scope, const std::uint8_t id[16], std::size_t first,
    CpuParticleSnapshot* snapshots, CpuParticleTiming* timings, std::size_t capacity, std::size_t& written) const noexcept -> Result
{
    written=0;
    if (!id || !snapshots || capacity==0 || !spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure!=Result::Ok) return impl_->failure;
    if (scope.kind==SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->read(id,first,snapshots,timings,capacity,written,impl_->renderBlend()) : Result::InvalidHandle;
    const auto state=impl_->findTemplate(scope.containerId);
    const auto instance=state ? impl_->findInstance(*state,scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->read(id,first,snapshots,timings,capacity,written,impl_->renderBlend()) : Result::InvalidHandle;
}

auto SpawnableHost::cpuFieldRead(const SpawnableScope& scope, std::size_t field, std::size_t first,
    CpuParticleSnapshot* snapshots, CpuParticleTiming* timings, std::size_t capacity, std::size_t& written) const noexcept -> Result
{
    written=0;
    if (!snapshots || capacity==0 || !spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure!=Result::Ok) return impl_->failure;
    if (scope.kind==SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->readField(field,first,snapshots,timings,capacity,written) : Result::InvalidHandle;
    const auto state=impl_->findTemplate(scope.containerId);
    const auto instance=state ? impl_->findInstance(*state,scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->readField(field,first,snapshots,timings,capacity,written) : Result::InvalidHandle;
}

auto SpawnableHost::cpuBrokenLinks(const SpawnableScope& scope, const std::uint8_t system[16], std::int64_t field,
    std::uint32_t constraints, std::vector<std::uint64_t>& pairs) const noexcept -> Result
{
    pairs.clear();
    if (!spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (scope.kind == SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->readBrokenLinks(system, field, constraints, pairs) : Result::InvalidHandle;
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->readBrokenLinks(system, field, constraints, pairs) : Result::InvalidHandle;
}

auto SpawnableHost::cpuSurfaceEdges(const SpawnableScope& scope, std::size_t set,
    std::shared_ptr<const point_set::SurfaceEdges>& edges) const noexcept -> Result
{
    edges.reset();
    if (!spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (scope.kind == SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->surfaceEdges(set, edges) : Result::InvalidHandle;
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->surfaceEdges(set, edges) : Result::InvalidHandle;
}

auto SpawnableHost::worldFieldGpuData(const SpawnableScope& scope, const std::uint32_t*& data, std::size_t& words) const noexcept -> Result
{
    data=nullptr; words=0;
    if (!spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure!=Result::Ok) return impl_->failure;
    const CpuParticleWorld* world=nullptr;
    if (scope.kind==SpawnableScopeKind::Effect) world=impl_->cpuParticles.get();
    else
    {
        const auto state=impl_->findTemplate(scope.containerId);
        const auto instance=state ? impl_->findInstance(*state,scope.instanceId) : nullptr;
        world=instance ? instance->cpuParticles.get() : nullptr;
    }
    if (!world) return Result::InvalidHandle;
    data=world->gpuFieldData().data();
    words=world->gpuFieldData().size();
    return Result::Ok;
}

auto SpawnableHost::cpuParticleReadMaterial(const SpawnableScope& scope, const std::uint8_t id[16], std::size_t first,
    LiberaParticleMaterialValues* values, std::size_t capacity, std::size_t& written, const std::uint32_t* customSlots) const noexcept -> Result
{
    written = 0;
    if (!id || !values || capacity == 0 || !spawnable_host_detail::validScope(scope))
    {
        return Result::InvalidArgument;
    }
    if (impl_->operationActive)
    {
        return Result::Busy;
    }
    if (impl_->failure != Result::Ok)
    {
        return impl_->failure;
    }
    if (scope.kind == SpawnableScopeKind::Effect)
    {
        return impl_->cpuParticles ? impl_->cpuParticles->readMaterial(id, first, values, capacity, written, customSlots, impl_->renderBlend()) : Result::InvalidHandle;
    }
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->readMaterial(id, first, values, capacity, written, customSlots, impl_->renderBlend()) : Result::InvalidHandle;
}

auto SpawnableHost::cpuParticleReadMaterialRandom(const SpawnableScope& scope, const std::uint8_t id[16], std::size_t first,
    float* randoms, std::size_t capacity, std::size_t& written) const noexcept -> Result
{
    written = 0;
    if (!spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (scope.kind == SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->readMaterialRandom(id, first, randoms, capacity, written) : Result::InvalidHandle;
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->readMaterialRandom(id, first, randoms, capacity, written) : Result::InvalidHandle;
}

auto SpawnableHost::cpuParticleReadMaterialCustom(const SpawnableScope& scope, const std::uint8_t id[16], std::size_t first,
    const std::uint32_t* slots, std::size_t slotCount, float* values,
    std::size_t capacity, std::size_t& written) const noexcept -> Result
{
    written = 0;
    if (!spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (scope.kind == SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->readMaterialCustom(id, first, slots, slotCount, values, capacity, written) : Result::InvalidHandle;
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->readMaterialCustom(id, first, slots, slotCount, values, capacity, written) : Result::InvalidHandle;
}

auto SpawnableHost::cpuParticleReadRender(const SpawnableScope& scope, const std::uint8_t id[16], std::size_t first,
    RenderParticle* particles, std::size_t capacity, std::size_t& written,
    double* custom, std::size_t customStride) const noexcept -> Result
{
    written = 0;
    if (!spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (scope.kind == SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->readRender(id, first, particles, capacity, written, custom, customStride, impl_->renderBlend()) : Result::InvalidHandle;
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->readRender(id, first, particles, capacity, written, custom, customStride, impl_->renderBlend()) : Result::InvalidHandle;
}
}
