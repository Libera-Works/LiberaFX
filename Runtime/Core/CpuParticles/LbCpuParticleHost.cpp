#include "../LbSpawnableHostInternal.h"
#include "liberafx/LbPointSet.h"
#include <cstring>
#include <algorithm>
#include <cmath>

namespace liberafx {
auto SpawnableHost::cpuParticleCount(const std::uint8_t id[16], std::size_t& out) const noexcept -> Result
{
    return cpuParticleCount(SpawnableScope{}, id, out);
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
    const auto outputStatus = impl_->topologyOutputStatus();
    if (outputStatus != Result::Ok)
    {
        return outputStatus;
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
    const auto outputStatus = impl_->topologyOutputStatus();
    if (outputStatus != Result::Ok)
    {
        return outputStatus;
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
                   ? impl_->cpuParticles->at(id, index, out)
                   : Result::InvalidHandle;
    }
    auto state = impl_->findTemplate(scope.containerId);
    auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles
               ? instance->cpuParticles->at(id, index, out)
               : Result::InvalidHandle;
}
auto SpawnableHost::cpuParticleTiming(const SpawnableScope& scope, const std::uint8_t id[16],
    std::size_t index, CpuParticleTiming& out) const noexcept -> Result
{
    out = {};
    if (!id || !spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    const auto outputStatus = impl_->topologyOutputStatus();
    if (outputStatus != Result::Ok) return outputStatus;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (scope.kind == SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->timing(id,index,out) : Result::InvalidHandle;
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state,scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->timing(id,index,out) : Result::InvalidHandle;
}

auto SpawnableHost::cpuParticleRead(const SpawnableScope& scope, const std::uint8_t id[16], std::size_t first,
    CpuParticleSnapshot* snapshots, CpuParticleTiming* timings, std::size_t capacity, std::size_t& written) const noexcept -> Result
{
    written=0;
    if (!id || !snapshots || capacity==0 || !spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    const auto outputStatus = impl_->topologyOutputStatus();
    if (outputStatus != Result::Ok) return outputStatus;
    if (impl_->failure!=Result::Ok) return impl_->failure;
    if (scope.kind==SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->read(id,first,snapshots,timings,capacity,written) : Result::InvalidHandle;
    const auto state=impl_->findTemplate(scope.containerId);
    const auto instance=state ? impl_->findInstance(*state,scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->read(id,first,snapshots,timings,capacity,written) : Result::InvalidHandle;
}

std::vector<std::string> SpawnableHost::pointSetMeshIdentities() const
{
    auto identities = std::vector<std::string>{};
    auto add = [&](const CpuParticleWorld* world) {
        if (!world) return;
        for (auto& identity : world->pointSetMeshIdentities())
            if (std::find(identities.begin(), identities.end(), identity) == identities.end()) identities.push_back(std::move(identity));
    };
    add(impl_->cpuParticles.get());
    for (const auto& state : impl_->templates) add(state->cpuDescriptorWorld.get());
    return identities;
}

namespace {
// The registry is copy-on-write: each change publishes a new snapshot the worlds pick up at their next step.
void publishPointSetMesh(std::shared_ptr<const PointSetMeshes>& slot, const char* identity, std::shared_ptr<const point_set::PointSet> set)
{
    auto next = std::make_shared<PointSetMeshes>(*slot);
    auto replaced = false;
    for (auto& [name, existing] : next->sets)
        if (name == identity) { existing = set; replaced = true; }
    if (!replaced) next->sets.emplace_back(identity, std::move(set));
    next->revision = slot->revision + 1;
    slot = std::move(next);
}

std::shared_ptr<const point_set::PointSet> findPointSetMesh(const std::shared_ptr<const PointSetMeshes>& slot, const char* identity)
{
    for (const auto& [name, set] : slot->sets)
        if (name == identity) return set;
    return {};
}
}

auto SpawnableHost::setPointSetMesh(const char* identity, const LiberaProceduralModelVertex* vertices, std::uint32_t vertexCount,
    const std::uint32_t* indices, std::uint32_t indexCount) noexcept -> Result
{
    if (!identity || !*identity || std::strlen(identity) > 1024) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    try
    {
        // Host space (the engine's mesh units and axes) to effect space through the host's coordinate basis.
        auto converted = std::vector<LiberaProceduralModelVertex>(vertices, vertices + vertexCount);
        for (auto& vertex : converted)
        {
            double position[3] = {vertex.position[0], vertex.position[1], vertex.position[2]};
            double normal[3] = {vertex.normal[0], vertex.normal[1], vertex.normal[2]};
            double tangent[3] = {vertex.tangent[0], vertex.tangent[1], vertex.tangent[2]};
            if (convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Position, false, position, 3, position) != Result::Ok ||
                convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Normal, false, normal, 3, normal) != Result::Ok ||
                convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Direction, false, tangent, 3, tangent) != Result::Ok)
                return Result::InvalidArgument;
            for (auto lane = 0; lane < 3; ++lane)
            {
                vertex.position[lane] = static_cast<float>(position[lane]);
                vertex.normal[lane] = static_cast<float>(normal[lane]);
                vertex.tangent[lane] = static_cast<float>(tangent[lane]);
            }
        }
        auto set = std::make_shared<point_set::PointSet>();
        auto view = LiberaProceduralModelView{};
        view.vertices = converted.data();
        view.vertexCount = vertexCount;
        view.indices = indices;
        view.indexCount = indexCount;
        if (const auto result = set->configure(view); result != Result::Ok) return result;
        publishPointSetMesh(impl_->pointSetMeshes, identity, std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

std::vector<std::string> SpawnableHost::pointSetSkinnedMeshIdentities() const
{
    auto identities = std::vector<std::string>{};
    auto add = [&](const CpuParticleWorld* world) {
        if (!world) return;
        for (auto& identity : world->pointSetSkinnedMeshIdentities())
            if (std::find(identities.begin(), identities.end(), identity) == identities.end()) identities.push_back(std::move(identity));
    };
    add(impl_->cpuParticles.get());
    for (const auto& state : impl_->templates) add(state->cpuDescriptorWorld.get());
    return identities;
}

auto SpawnableHost::setPointSetMeshSkin(const char* identity, const std::uint16_t* bones, const float* weights,
    std::uint32_t vertexCount, std::uint32_t boneCount, const char* boneNames, std::uint32_t boneNamesBytes) noexcept -> Result
{
    if (!identity || !*identity || (!boneNames && boneNamesBytes)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    const auto current = findPointSetMesh(impl_->pointSetMeshes, identity);
    if (!current || current->count(point_set::Domain::Point) != vertexCount) return Result::InvalidArgument;
    try
    {
        // Bone names: boneCount '\0'-terminated strings filling boneNamesBytes exactly.
        auto names = std::vector<std::string>{};
        for (auto at = std::uint32_t{}; at < boneNamesBytes;)
        {
            const auto* end = static_cast<const char*>(std::memchr(boneNames + at, 0, boneNamesBytes - at));
            if (!end) return Result::InvalidArgument;
            names.emplace_back(boneNames + at, end);
            at = static_cast<std::uint32_t>(end - boneNames) + 1;
        }
        if (boneNamesBytes && names.size() != boneCount) return Result::InvalidArgument;
        auto set = std::make_shared<point_set::PointSet>(*current);
        if (const auto result = set->setSkin(bones, weights, boneCount, names); result != Result::Ok) return result;
        publishPointSetMesh(impl_->pointSetMeshes, identity, std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto SpawnableHost::setPointSetMeshMorphs(const char* identity, const float* deltas, std::uint32_t vertexCount,
    std::uint32_t morphCount) noexcept -> Result
{
    if (!identity || !*identity || (!deltas && vertexCount)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    const auto current = findPointSetMesh(impl_->pointSetMeshes, identity);
    if (!current || current->count(point_set::Domain::Point) != vertexCount || morphCount == 0 || morphCount > point_set::kMaxMorphs)
        return Result::InvalidArgument;
    try
    {
        // Host space to effect space: position deltas are displacements (units), normal deltas directions.
        const auto count = std::size_t{vertexCount} * morphCount;
        auto converted = std::vector<float>(count * 6);
        for (auto i = std::size_t{}; i < count; ++i)
        {
            double position[3], normal[3];
            for (auto lane = 0; lane < 3; ++lane) { position[lane] = deltas[i * 6 + lane]; normal[lane] = deltas[i * 6 + 3 + lane]; }
            if (convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Vector, false, position, 3, position) != Result::Ok ||
                convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Direction, false, normal, 3, normal) != Result::Ok)
                return Result::InvalidArgument;
            for (auto lane = 0; lane < 3; ++lane)
            {
                converted[i * 6 + lane] = static_cast<float>(position[lane]);
                converted[i * 6 + 3 + lane] = static_cast<float>(normal[lane]);
            }
        }
        auto set = std::make_shared<point_set::PointSet>(*current);
        if (const auto result = set->setMorphs(converted.data(), morphCount); result != Result::Ok) return result;
        publishPointSetMesh(impl_->pointSetMeshes, identity, std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto SpawnableHost::setPointSetMeshMorphWeights(const char* identity, const float* weights, std::uint32_t morphCount) noexcept -> Result
{
    if (!identity || !*identity || !weights) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    const auto current = findPointSetMesh(impl_->pointSetMeshes, identity);
    if (!current || current->morphCount() != morphCount) return Result::InvalidArgument;
    try
    {
        auto set = std::make_shared<point_set::PointSet>(*current);
        if (const auto result = set->setMorphWeights(weights, morphCount); result != Result::Ok) return result;
        publishPointSetMesh(impl_->pointSetMeshes, identity, std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto SpawnableHost::setPointSetMeshPose(const char* identity, const float* matrices, std::uint32_t boneCount) noexcept -> Result
{
    if (!identity || !*identity || !matrices) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    const auto current = findPointSetMesh(impl_->pointSetMeshes, identity);
    if (!current || !current->skinned() || current->boneCount() != boneCount) return Result::InvalidArgument;
    try
    {
        // Host space to effect space: each matrix is conjugated by the coordinate basis (Transform).
        auto converted = std::vector<float>(std::size_t{boneCount} * 12);
        for (auto bone = std::size_t{}; bone < boneCount; ++bone)
        {
            double matrix[16] = {};
            for (auto i = 0; i < 12; ++i) matrix[i] = matrices[bone * 12 + i];
            matrix[15] = 1;
            if (convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Transform, false, matrix, 16, matrix) != Result::Ok)
                return Result::InvalidArgument;
            for (auto i = 0; i < 12; ++i) converted[bone * 12 + i] = static_cast<float>(matrix[i]);
        }
        auto set = std::make_shared<point_set::PointSet>(*current);
        if (const auto result = set->setPose(converted.data(), boneCount); result != Result::Ok) return result;
        publishPointSetMesh(impl_->pointSetMeshes, identity, std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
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

auto SpawnableHost::cpuTopologySnapshot(const SpawnableDebugTarget& target, const std::uint8_t id[16],
    topology::Node* nodes, std::size_t capacity, std::size_t& written) const noexcept -> Result
{
    written = 0;
    if (!id || (capacity && !nodes) || !spawnable_host_detail::validScope(target.scope))
    {
        return Result::InvalidArgument;
    }
    if (impl_->operationActive)
    {
        return Result::Busy;
    }
    const auto outputStatus = impl_->topologyOutputStatus();
    if (outputStatus != Result::Ok)
    {
        return outputStatus;
    }
    if (impl_->failure != Result::Ok)
    {
        return impl_->failure;
    }
    if (!target.hostGeneration || target.hostGeneration != impl_->debugGeneration)
    {
        return Result::InvalidHandle;
    }
    auto identity = topology::NodeRef{};
    identity.scope = target.hostGeneration;
    identity.generation = 1;
    std::memcpy(identity.system, id, 16);
    auto world = static_cast<const CpuParticleWorld*>(nullptr);
    if (target.scope.kind == SpawnableScopeKind::Effect)
    {
        world = impl_->cpuParticles.get();
    }
    else
    {
        std::memcpy(identity.owner, target.scope.containerId, 16);
        identity.instance = target.scope.instanceId;
        auto state = impl_->findTemplate(target.scope.containerId);
        auto instance = state ? impl_->findInstance(*state, target.scope.instanceId) : nullptr;
        world = instance ? instance->cpuParticles.get() : nullptr;
    }
    return world ? world->topologySnapshot(id, identity, nodes, capacity, written) : Result::InvalidHandle;
}

auto SpawnableHost::Impl::topologyJournalWorld(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuParticleWorld*& world, std::size_t& pending) noexcept -> Result
{
    world = nullptr;
    pending = 0;
    if (!id || !spawnable_host_detail::validScope(target.scope))
    {
        return Result::InvalidArgument;
    }
    if (operationActive)
    {
        return Result::Busy;
    }
    if (!target.hostGeneration || target.hostGeneration != debugGeneration)
    {
        return Result::InvalidHandle;
    }
    if (failure != Result::Ok)
    {
        clearTopologyCapture();
        return failure;
    }
    if (!options.cpuTopologyJournal)
    {
        return Result::NotReady;
    }
    if (pendingPump)
    {
        return Result::NotReady;
    }
    if (rootStopped || rootForced)
    {
        return Result::InvalidHandle;
    }
    if (target.scope.kind == SpawnableScopeKind::Effect)
    {
        if (rootFinished)
        {
            return Result::InvalidHandle;
        }
        world = cpuParticles.get();
    }
    else
    {
        auto state = findTemplate(target.scope.containerId);
        auto instance = state ? findInstance(*state, target.scope.instanceId) : nullptr;
        world = instance ? instance->cpuParticles.get() : nullptr;
    }
    if (!world)
    {
        return Result::InvalidHandle;
    }
    auto result = world->lifecycleJournalsStatus();
    if (result != Result::Ok)
    {
        failure = result;
        clearTopologyCapture();
        return result;
    }
    result = world->lifecycleJournalStatus(id, pending);
    if (result != Result::Ok && result != Result::InvalidHandle)
    {
        failure = result;
        clearTopologyCapture();
    }
    return result;
}

auto SpawnableHost::Impl::topologyCapturedWorld(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator, std::uint64_t token,
    CpuParticleWorld*& world) noexcept -> Result
{
    auto pending = std::size_t{};
    const auto result = topologyJournalWorld(target, id, world, pending);
    if (result != Result::Ok)
    {
        return result;
    }
    const auto& captured = topologyCaptureTarget;
    if (!token || token != topologyCaptureToken || !topologyCoordinatorMatches(target, id, coordinator) ||
        topologyCaptureCoordinator != coordinator.serial ||
        target.hostGeneration != captured.hostGeneration ||
        target.scope.kind != captured.scope.kind ||
        target.scope.instanceId != captured.scope.instanceId ||
        std::memcmp(target.scope.containerId, captured.scope.containerId, 16) != 0 ||
        std::memcmp(id, topologyCaptureSystem.data(), 16) != 0)
    {
        world = nullptr;
        return Result::InvalidHandle;
    }
    return Result::Ok;
}
auto SpawnableHost::validateCpuTopologyJournal(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], std::uint64_t epoch) noexcept -> Result
{
    return validateCpuTopologyJournal(target, id, CpuTopologyCoordinator{}, epoch);
}

auto SpawnableHost::claimCpuTopologyCoordinator(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator& coordinator) noexcept -> Result
{
    coordinator = {};
    if (!impl_->options.cpuTopologyRequireCoordinator)
    {
        return Result::NotReady;
    }
    auto world = static_cast<CpuParticleWorld*>(nullptr);
    auto pending = std::size_t{};
    auto result = impl_->topologyJournalWorld(target, id, world, pending);
    if (result != Result::Ok)
    {
        return result;
    }
    if (impl_->topologyCaptureToken)
    {
        return Result::Busy;
    }
    impl_->reclaimRetiredTopologyCoordinators();
    auto freeEntry = static_cast<Impl::TopologyCoordinatorEntry*>(nullptr);
    for (auto& entry : impl_->topologyCoordinators)
    {
        if (entry.serial && entry.target.hostGeneration == target.hostGeneration &&
            entry.target.scope.kind == target.scope.kind &&
            entry.target.scope.instanceId == target.scope.instanceId &&
            spawnable_host_detail::sameId(entry.target.scope.containerId, target.scope.containerId) &&
            spawnable_host_detail::sameId(entry.system.data(), id))
        {
            return Result::InvalidHandle;
        }
        if (!entry.serial && !freeEntry)
        {
            freeEntry = &entry;
        }
    }
    if (!freeEntry)
    {
        return Result::InsufficientWork;
    }
    if (impl_->topologyCoordinatorSequence == std::numeric_limits<std::uint64_t>::max())
    {
        impl_->failure = Result::CounterOverflow;
        return impl_->failure;
    }
    freeEntry->target = target;
    std::memcpy(freeEntry->system.data(), id, freeEntry->system.size());
    freeEntry->serial = ++impl_->topologyCoordinatorSequence;
    coordinator = {target.hostGeneration, freeEntry->serial};
    return Result::Ok;
}

auto SpawnableHost::abandonCpuTopologyCoordinator(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator) noexcept -> Result
{
    if (!id || !spawnable_host_detail::validScope(target.scope))
    {
        return Result::InvalidArgument;
    }
    if (impl_->operationActive)
    {
        return Result::Busy;
    }
    if (!target.hostGeneration || target.hostGeneration != impl_->debugGeneration)
    {
        return Result::InvalidHandle;
    }
    if (impl_->failure != Result::Ok)
    {
        impl_->clearTopologyCapture();
        return impl_->failure;
    }
    if (!impl_->options.cpuTopologyRequireCoordinator)
    {
        return Result::NotReady;
    }
    impl_->reclaimRetiredTopologyCoordinators();
    auto entry = impl_->findTopologyCoordinator(target, id, coordinator);
    if (!entry)
    {
        return Result::InvalidHandle;
    }
    if (!entry->captureStarted &&
        (!impl_->topologyCaptureToken || impl_->topologyCaptureCoordinator != entry->serial))
    {
        *entry = {};
        return Result::Ok;
    }
    impl_->clearTopologyCapture();
    impl_->failure = Result::NotReady;
    return Result::Ok;
}

auto SpawnableHost::releaseCpuTopologyCoordinatorForOwner(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator) noexcept -> Result
{
    if (!impl_->operationActive)
    {
        return abandonCpuTopologyCoordinator(target, id, coordinator);
    }
    if (!id || !spawnable_host_detail::validScope(target.scope))
    {
        return Result::InvalidArgument;
    }
    if (!target.hostGeneration || target.hostGeneration != impl_->debugGeneration)
    {
        return Result::InvalidHandle;
    }
    if (impl_->failure != Result::Ok)
    {
        return impl_->failure;
    }
    if (!impl_->options.cpuTopologyRequireCoordinator)
    {
        return Result::NotReady;
    }
    auto entry = impl_->findTopologyCoordinator(target, id, coordinator);
    if (!entry)
    {
        return Result::InvalidHandle;
    }
    entry->releaseRequested = true;
    if (entry->captureStarted ||
        (impl_->topologyCaptureToken && impl_->topologyCaptureCoordinator == entry->serial))
    {
        impl_->failure = Result::NotReady;
    }
    return Result::Ok;
}

auto SpawnableHost::validateCpuTopologyJournal(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator, std::uint64_t epoch) noexcept -> Result
{
    auto world = static_cast<CpuParticleWorld*>(nullptr);
    auto pending = std::size_t{};
    auto result = impl_->topologyJournalWorld(target, id, world, pending);
    if (result != Result::Ok)
    {
        return result;
    }
    if (!impl_->topologyCoordinatorMatches(target, id, coordinator))
    {
        return Result::InvalidHandle;
    }
    if (impl_->topologyCaptureToken)
    {
        return Result::Busy;
    }
    return epoch && epoch == impl_->topologyEpoch && impl_->hasTopologyStream(target, id)
        ? Result::Ok : Result::NotReady;
}

auto SpawnableHost::validateCpuTopologyCoordinator(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator) noexcept -> Result
{
    auto world = static_cast<CpuParticleWorld*>(nullptr);
    auto pending = std::size_t{};
    const auto result = impl_->topologyJournalWorld(target, id, world, pending);
    if (result != Result::Ok)
    {
        return result;
    }
    if (!impl_->options.cpuTopologyRequireCoordinator ||
        !impl_->findTopologyCoordinator(target, id, coordinator))
    {
        return Result::InvalidHandle;
    }
    return impl_->topologyCaptureToken ? Result::Busy : Result::Ok;
}

auto SpawnableHost::captureCpuTopologyJournal(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuParticleLifecycleEvent* events, std::size_t eventCapacity,
    std::size_t& eventCount, topology::Node* nodes, std::size_t nodeCapacity,
    std::size_t& nodeCount, std::uint64_t& epoch, std::uint64_t& token) noexcept -> Result
{
    return captureCpuTopologyJournal(target, id, CpuTopologyCoordinator{}, events, eventCapacity,
        eventCount, nodes, nodeCapacity, nodeCount, epoch, token);
}

auto SpawnableHost::inspectCpuTopologyJournal(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator,
    std::size_t& pendingEvents, std::size_t& liveNodes) noexcept -> Result
{
    pendingEvents = 0;
    if (&pendingEvents == &liveNodes)
    {
        return Result::InvalidArgument;
    }
    liveNodes = 0;
    auto inspection = CpuTopologyJournalInspection{};
    const auto result = inspectCpuTopologyJournal(target, id, coordinator, inspection);
    if (result == Result::Ok)
    {
        pendingEvents = inspection.pendingEvents;
        liveNodes = inspection.liveNodes;
    }
    return result;
}

auto SpawnableHost::inspectCpuTopologyJournal(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator,
    CpuTopologyJournalInspection& inspection) noexcept -> Result
{
    inspection = {};
    auto world = static_cast<CpuParticleWorld*>(nullptr);
    auto pending = std::size_t{};
    auto result = impl_->topologyJournalWorld(target, id, world, pending);
    if (result != Result::Ok)
    {
        return result;
    }
    if (!impl_->topologyCoordinatorMatches(target, id, coordinator))
    {
        return Result::InvalidHandle;
    }
    if (impl_->topologyCaptureToken)
    {
        return Result::Busy;
    }
    if (impl_->hasTopologyStream(target, id))
    {
        return Result::InvalidArgument;
    }
    auto live = std::size_t{};
    result = world->count(id, live);
    if (result != Result::Ok)
    {
        return result;
    }
    inspection.pendingEvents = pending;
    inspection.liveNodes = live;
    inspection.streamsUsed = impl_->topologyStreamCount;
    inspection.streamCapacity = impl_->topologyStreams.size();
    inspection.valid = true;
    inspection.streamCountsValid = true;
    inspection.streamTableFull = inspection.streamsUsed == inspection.streamCapacity;
    return inspection.streamTableFull ? Result::InsufficientWork : Result::Ok;
}

auto SpawnableHost::captureCpuTopologyJournal(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator,
    CpuParticleLifecycleEvent* events, std::size_t eventCapacity,
    std::size_t& eventCount, topology::Node* nodes, std::size_t nodeCapacity,
    std::size_t& nodeCount, std::uint64_t& epoch, std::uint64_t& token) noexcept -> Result
{
    eventCount = 0;
    nodeCount = 0;
    epoch = 0;
    token = 0;
    if ((eventCapacity && !events) || (nodeCapacity && !nodes))
    {
        return Result::InvalidArgument;
    }
    auto world = static_cast<CpuParticleWorld*>(nullptr);
    auto pending = std::size_t{};
    auto result = impl_->topologyJournalWorld(target, id, world, pending);
    if (result != Result::Ok)
    {
        return result;
    }
    auto reservation = impl_->options.cpuTopologyRequireCoordinator
        ? impl_->findTopologyCoordinator(target, id, coordinator) : nullptr;
    if (impl_->options.cpuTopologyRequireCoordinator
            ? !reservation : !impl_->topologyCoordinatorMatches(target, id, coordinator))
    {
        return Result::InvalidHandle;
    }
    if (impl_->topologyCaptureToken)
    {
        return Result::Busy;
    }
    if (impl_->hasTopologyStream(target, id))
    {
        return Result::InvalidArgument;
    }
    if (impl_->topologyStreamCount == impl_->topologyStreams.size())
    {
        return Result::InsufficientWork;
    }
    if (impl_->topologyCaptureSequence == std::numeric_limits<std::uint64_t>::max())
    {
        impl_->failure = Result::CounterOverflow;
        return impl_->failure;
    }
    auto live = std::size_t{};
    result = world->count(id, live);
    if (result != Result::Ok)
    {
        return result;
    }
    if (eventCapacity < pending || nodeCapacity < live)
    {
        return Result::InsufficientWork;
    }
    auto identity = topology::NodeRef{};
    identity.scope = target.hostGeneration;
    identity.generation = 1;
    identity.instance = target.scope.instanceId;
    std::memcpy(identity.owner, target.scope.containerId, 16);
    std::memcpy(identity.system, id, 16);
    // From here onward a failed operation may have partially consumed or
    // invalidated history. Never allow this reservation to be replaced.
    if (reservation)
    {
        reservation->captureStarted = true;
    }
    auto snapshotCount = std::size_t{};
    result = world->topologySnapshot(id, identity, nodes, nodeCapacity, snapshotCount);
    if (result != Result::Ok)
    {
        // Capacity was checked before touching either buffer; a failure here
        // means this history cannot safely be published as topology.
        impl_->failure = result;
        return impl_->failure;
    }
    auto drained = std::size_t{};
    result = world->drainLifecycleJournal(id, events, eventCapacity, drained);
    if (result != Result::Ok)
    {
        impl_->failure = result;
        return impl_->failure;
    }
    if (drained != pending || snapshotCount != live)
    {
        impl_->failure = Result::InvalidBinary;
        return impl_->failure;
    }
    eventCount = drained;
    nodeCount = snapshotCount;
    epoch = impl_->topologyEpoch;
    token = ++impl_->topologyCaptureSequence;
    auto& stream = impl_->topologyStreams[impl_->topologyStreamCount++];
    stream.target = target;
    std::memcpy(stream.system.data(), id, 16);
    impl_->topologyCaptureToken = token;
    impl_->topologyCaptureCoordinator = coordinator.serial;
    impl_->topologyCaptureTarget = target;
    std::memcpy(impl_->topologyCaptureSystem.data(), id, 16);
    return Result::Ok;
}

auto SpawnableHost::commitCpuTopologyJournal(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], std::uint64_t token) noexcept -> Result
{
    return commitCpuTopologyJournal(target, id, CpuTopologyCoordinator{}, token);
}

auto SpawnableHost::commitCpuTopologyJournal(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator, std::uint64_t token) noexcept -> Result
{
    if (!id || !spawnable_host_detail::validScope(target.scope))
    {
        return Result::InvalidArgument;
    }
    if (impl_->operationActive)
    {
        return Result::Busy;
    }
    if (impl_->failure != Result::Ok)
    {
        impl_->clearTopologyCapture();
        return impl_->failure;
    }
    if (!impl_->topologyCoordinatorMatches(target, id, coordinator))
    {
        return Result::InvalidHandle;
    }
    const auto& captured = impl_->topologyCaptureTarget;
    if (!token || token != impl_->topologyCaptureToken ||
        coordinator.serial != impl_->topologyCaptureCoordinator ||
        target.hostGeneration != captured.hostGeneration ||
        target.scope.kind != captured.scope.kind ||
        target.scope.instanceId != captured.scope.instanceId ||
        std::memcmp(target.scope.containerId, captured.scope.containerId, 16) != 0 ||
        std::memcmp(id, impl_->topologyCaptureSystem.data(), 16) != 0)
    {
        return Result::InvalidHandle;
    }
    impl_->clearTopologyCapture();
    return Result::Ok;
}

auto SpawnableHost::abortCpuTopologyJournal(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], std::uint64_t token) noexcept -> Result
{
    return abortCpuTopologyJournal(target, id, CpuTopologyCoordinator{}, token);
}

auto SpawnableHost::abortCpuTopologyJournal(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator, std::uint64_t token) noexcept -> Result
{
    auto result = commitCpuTopologyJournal(target, id, coordinator, token);
    if (result == Result::Ok)
    {
        impl_->failure = Result::NotReady;
    }
    return result;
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
    const auto outputStatus = impl_->topologyOutputStatus();
    if (outputStatus != Result::Ok)
    {
        return outputStatus;
    }
    if (impl_->failure != Result::Ok)
    {
        return impl_->failure;
    }
    if (scope.kind == SpawnableScopeKind::Effect)
    {
        return impl_->cpuParticles ? impl_->cpuParticles->readMaterial(id, first, values, capacity, written, customSlots) : Result::InvalidHandle;
    }
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->readMaterial(id, first, values, capacity, written, customSlots) : Result::InvalidHandle;
}

auto SpawnableHost::cpuParticleReadMaterialCustom(const SpawnableScope& scope, const std::uint8_t id[16], std::size_t first,
    const std::uint32_t* slots, std::size_t slotCount, float* values,
    std::size_t capacity, std::size_t& written) const noexcept -> Result
{
    written = 0;
    if (!spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    const auto outputStatus = impl_->topologyOutputStatus();
    if (outputStatus != Result::Ok) return outputStatus;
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
    const auto outputStatus = impl_->topologyOutputStatus();
    if (outputStatus != Result::Ok) return outputStatus;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (scope.kind == SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->readRender(id, first, particles, capacity, written, custom, customStride) : Result::InvalidHandle;
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->readRender(id, first, particles, capacity, written, custom, customStride) : Result::InvalidHandle;
}

auto SpawnableHost::popCpuParticleEvent(CpuParticleEvent& out) noexcept -> bool
{
    return popCpuParticleEvent(SpawnableScope{}, out);
}
auto SpawnableHost::popCpuParticleEvent(const SpawnableScope& scope,
                                        CpuParticleEvent& out) noexcept -> bool
{
    out = {};
    if (scope.kind == SpawnableScopeKind::Effect)
    {
        return impl_->cpuParticles && impl_->cpuParticles->popEvent(out);
    }
    auto state = impl_->findTemplate(scope.containerId);
    auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    if (instance && instance->cpuParticles &&
        instance->cpuParticles->popEvent(out))
    {
        return true;
    }
    const auto found = std::find_if(
        impl_->retiredCpuEvents.begin(), impl_->retiredCpuEvents.end(),
        [&](const auto& item) {
            return item.instanceId == scope.instanceId &&
                   spawnable_host_detail::sameId(item.containerId.data(),
                                                 scope.containerId);
        });
    if (found == impl_->retiredCpuEvents.end())
    {
        return false;
    }
    out = found->event;
    impl_->retiredCpuEvents.erase(found);
    return true;
}
}
