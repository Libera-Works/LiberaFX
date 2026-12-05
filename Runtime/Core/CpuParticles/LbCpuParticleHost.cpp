#include "../LbSpawnableHostInternal.h"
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
    const auto outputStatus = impl_->cpuRibbonOutputStatus();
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
    const auto outputStatus = impl_->cpuRibbonOutputStatus();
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
    const auto outputStatus = impl_->cpuRibbonOutputStatus();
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
    const auto outputStatus = impl_->cpuRibbonOutputStatus();
    if (outputStatus != Result::Ok) return outputStatus;
    if (impl_->failure!=Result::Ok) return impl_->failure;
    if (scope.kind==SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->read(id,first,snapshots,timings,capacity,written) : Result::InvalidHandle;
    const auto state=impl_->findTemplate(scope.containerId);
    const auto instance=state ? impl_->findInstance(*state,scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->read(id,first,snapshots,timings,capacity,written) : Result::InvalidHandle;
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
    const auto outputStatus = impl_->cpuRibbonOutputStatus();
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
    const std::uint8_t id[16], CpuParticleWorld*& world, std::size_t& pending,
    const topology::SpawnableCpuRibbonSource* source) noexcept -> Result
{
    world = nullptr;
    pending = 0;
    if (!id || !spawnable_host_detail::validScope(target.scope))
    {
        return Result::InvalidArgument;
    }
    if (operationActive && (!source || source != cpuRibbonAuthorizedSource || !cpuRibbonFailOnPending))
    {
        return Result::Busy;
    }
    if (operationActive &&
        (!cpuRibbonBarrierActive || target.hostGeneration != cpuRibbonBarrierTarget.hostGeneration ||
         target.scope.kind != cpuRibbonBarrierTarget.scope.kind ||
         target.scope.instanceId != cpuRibbonBarrierTarget.scope.instanceId ||
         !spawnable_host_detail::sameId(target.scope.containerId, cpuRibbonBarrierTarget.scope.containerId)))
    {
        return Result::InvalidHandle;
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
    CpuParticleWorld*& world, const topology::SpawnableCpuRibbonSource* source) noexcept -> Result
{
    auto pending = std::size_t{};
    const auto result = topologyJournalWorld(target, id, world, pending, source);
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

auto SpawnableHost::cpuRibbonReadCapturedParticles(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator, std::uint64_t token,
    CpuParticleSnapshot* particles, std::size_t capacity, std::size_t expectedCount,
    const topology::SpawnableCpuRibbonSource* source) noexcept -> Result
{
    if (capacity && !particles)
    {
        return Result::InvalidArgument;
    }
    auto world = static_cast<CpuParticleWorld*>(nullptr);
    auto result = impl_->topologyCapturedWorld(target, id, coordinator, token, world, source);
    if (result != Result::Ok)
    {
        return result;
    }
    auto count = std::size_t{};
    result = world->count(id, count);
    if (result != Result::Ok)
    {
        return result;
    }
    if (count != expectedCount)
    {
        return Result::InvalidHandle;
    }
    if (capacity < count)
    {
        return Result::InsufficientWork;
    }
    if (!count)
    {
        return Result::Ok;
    }
    auto written = std::size_t{};
    result = world->read(id, 0, particles, nullptr, count, written);
    return result != Result::Ok ? result : written == count ? Result::Ok : Result::InvalidHandle;
}

auto SpawnableHost::cpuRibbonCapturedEffectTime(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator, std::uint64_t token, double& effectTime,
    const topology::SpawnableCpuRibbonSource* source) noexcept -> Result
{
    effectTime = 0;
    auto world = static_cast<CpuParticleWorld*>(nullptr);
    const auto result = impl_->topologyCapturedWorld(target, id, coordinator, token, world, source);
    if (result != Result::Ok)
    {
        return result;
    }
    effectTime = impl_->rootAge;
    if (target.scope.kind != SpawnableScopeKind::Effect)
    {
        // A Spawnable instance's Ribbon clock is its own age (effect time
        // since its spawn), just as the root scope's clock is the root age.
        // Each instance therefore animates its width wave and stamps its
        // Trail history independently of siblings born at other times.
        auto state = impl_->findTemplate(target.scope.containerId);
        auto instance = state ? impl_->findInstance(*state, target.scope.instanceId) : nullptr;
        if (!instance)
        {
            return Result::InvalidHandle;
        }
        effectTime = (std::max)(0.0, impl_->rootAge - instance->start);
    }
    if (!std::isfinite(effectTime))
    {
        return Result::NonFinite;
    }
    return effectTime >= 0 ? Result::Ok : Result::InvalidArgument;
}

auto SpawnableHost::validateCpuTopologyJournal(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], std::uint64_t epoch) noexcept -> Result
{
    return validateCpuTopologyJournal(target, id, CpuTopologyCoordinator{}, epoch);
}

auto SpawnableHost::claimCpuTopologyCoordinator(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator& coordinator) noexcept -> Result
{
    return cpuRibbonClaim(target, id, coordinator, nullptr);
}

auto SpawnableHost::cpuRibbonClaim(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator& coordinator,
    const topology::SpawnableCpuRibbonSource* source) noexcept -> Result
{
    coordinator = {};
    if (!impl_->options.cpuTopologyRequireCoordinator)
    {
        return Result::NotReady;
    }
    auto world = static_cast<CpuParticleWorld*>(nullptr);
    auto pending = std::size_t{};
    auto result = impl_->topologyJournalWorld(target, id, world, pending, source);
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
    return cpuRibbonValidate(target, id, coordinator, epoch, nullptr);
}

auto SpawnableHost::cpuRibbonValidate(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator, std::uint64_t epoch,
    const topology::SpawnableCpuRibbonSource* source) noexcept -> Result
{
    auto world = static_cast<CpuParticleWorld*>(nullptr);
    auto pending = std::size_t{};
    auto result = impl_->topologyJournalWorld(target, id, world, pending, source);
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
    return cpuRibbonInspect(target, id, coordinator, inspection, nullptr);
}

auto SpawnableHost::cpuRibbonInspect(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator,
    CpuTopologyJournalInspection& inspection, const topology::SpawnableCpuRibbonSource* source) noexcept -> Result
{
    inspection = {};
    auto world = static_cast<CpuParticleWorld*>(nullptr);
    auto pending = std::size_t{};
    auto result = impl_->topologyJournalWorld(target, id, world, pending, source);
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
    return cpuRibbonCapture(target, id, coordinator, events, eventCapacity, eventCount,
        nodes, nodeCapacity, nodeCount, epoch, token, nullptr);
}

auto SpawnableHost::cpuRibbonCapture(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator,
    CpuParticleLifecycleEvent* events, std::size_t eventCapacity,
    std::size_t& eventCount, topology::Node* nodes, std::size_t nodeCapacity,
    std::size_t& nodeCount, std::uint64_t& epoch, std::uint64_t& token,
    const topology::SpawnableCpuRibbonSource* source) noexcept -> Result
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
    auto result = impl_->topologyJournalWorld(target, id, world, pending, source);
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
    return cpuRibbonCommit(target, id, coordinator, token, nullptr);
}

auto SpawnableHost::cpuRibbonCommit(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator, std::uint64_t token,
    const topology::SpawnableCpuRibbonSource* source) noexcept -> Result
{
    if (!id || !spawnable_host_detail::validScope(target.scope))
    {
        return Result::InvalidArgument;
    }
    if (impl_->operationActive &&
        (!source || source != impl_->cpuRibbonAuthorizedSource || !impl_->cpuRibbonFailOnPending ||
         !impl_->cpuRibbonBarrierActive ||
         target.hostGeneration != impl_->cpuRibbonBarrierTarget.hostGeneration ||
         target.scope.kind != impl_->cpuRibbonBarrierTarget.scope.kind ||
         target.scope.instanceId != impl_->cpuRibbonBarrierTarget.scope.instanceId ||
         !spawnable_host_detail::sameId(target.scope.containerId,
                                        impl_->cpuRibbonBarrierTarget.scope.containerId)))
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
    return cpuRibbonAbort(target, id, coordinator, token, nullptr);
}

auto SpawnableHost::cpuRibbonAbort(const SpawnableDebugTarget& target,
    const std::uint8_t id[16], CpuTopologyCoordinator coordinator, std::uint64_t token,
    const topology::SpawnableCpuRibbonSource* source) noexcept -> Result
{
    auto result = cpuRibbonCommit(target, id, coordinator, token, source);
    if (result == Result::Ok)
    {
        impl_->failure = Result::NotReady;
    }
    return result;
}

auto SpawnableHost::cpuParticleReadMaterial(const SpawnableScope& scope, const std::uint8_t id[16], std::size_t first,
    LibraParticleMaterialValues* values, std::size_t capacity, std::size_t& written, const std::uint32_t* customSlots) const noexcept -> Result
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
    const auto outputStatus = impl_->cpuRibbonOutputStatus();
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
    const auto outputStatus = impl_->cpuRibbonOutputStatus();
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
    const auto outputStatus = impl_->cpuRibbonOutputStatus();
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
    if (impl_->operationActive ||
        !spawnable_host_detail::validScope(scope) ||
        impl_->cpuRibbonOutputStatus() != Result::Ok ||
        impl_->failure != Result::Ok)
    {
        return false;
    }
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
