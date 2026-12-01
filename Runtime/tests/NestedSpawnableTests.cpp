#include "liberafx/LbCpuParticles.h"
#include "liberafx/LbCpuRibbonOwner.h"
#include "../Core/LbCpuRibbonPlaybackInternal.h"
#include "liberafx/LbCpuTopologyEvents.h"
#include "liberafx/LbSpawnableHost.h"
#include "liberafx/host/LbPreparedPlayback.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace liberafx::nested_spawnable_tests {
using Id = std::array<std::uint8_t, 16>;
static bool prepared = false;
static std::map<std::string, std::shared_ptr<SpawnableHostPool>> pools;

void require(bool condition, const char* message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

auto parseId(const char* text) -> Id
{
    auto result = Id{};
    auto output = std::size_t{};
    auto high = -1;
    for (auto index = std::size_t{}; text[index]; ++index)
    {
        if (text[index] == '-')
        {
            continue;
        }
        auto digit = 0;
        if (text[index] >= '0' && text[index] <= '9')
        {
            digit = text[index] - '0';
        }
        else if (text[index] >= 'a' && text[index] <= 'f')
        {
            digit = text[index] - 'a' + 10;
        }
        else if (text[index] >= 'A' && text[index] <= 'F')
        {
            digit = text[index] - 'A' + 10;
        }
        else
        {
            throw std::runtime_error("Invalid UUID fixture constant.");
        }
        if (high < 0)
        {
            high = digit;
        }
        else
        {
            require(output < result.size(), "UUID fixture constant is too long.");
            result[output++] = static_cast<std::uint8_t>((high << 4) | digit);
            high = -1;
        }
    }
    require(output == result.size() && high < 0,
            "UUID fixture constant has an invalid length.");
    return result;
}

auto read(const std::string& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    require(file.good(), "Missing compiler-produced nested fixture.");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

auto registry() -> std::vector<CustomNodeDescriptor>
{
    auto result = std::vector<CustomNodeDescriptor>{};
    auto emitterCount = std::size_t{};
    const auto* emitters = cpuEmitterNodes(emitterCount);
    if (emitterCount)
    {
        result.insert(result.end(), emitters, emitters + emitterCount);
    }
    return result;
}

auto createHost(const std::string &path, host::PlaybackHost &host) -> SpawnablePackage
{
    const auto bytes = read(path);
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), package) ==
                Result::Ok &&
                package.packageVersion == 13,
            "Native reader rejected a compiler-produced nested package.");
    const auto descriptors = registry();
    auto result = Result::Ok;
    if (prepared)
    {
        auto &pool = pools[path];
        if (!pool)
        {
            auto options = SpawnableHostPoolOptions{};
            options.capacity = 2;
            options.registry = descriptors.data();
            options.registryCount = descriptors.size();
            auto created = std::unique_ptr<SpawnableHostPool>{};
            result = SpawnableHostPool::create(package, options, created);
            pool = std::move(created);
        }
        if (result == Result::Ok)
        {
            auto lease = SpawnableHostLease{};
            SpawnableHost *value = nullptr;
            result = pool->acquire(lease, value);
            if (result == Result::Ok)
            {
                host = host::PlaybackHost(value, {pool, lease});
            }
        }
    }
    else
    {
        auto ordinary = std::unique_ptr<SpawnableHost>{};
        result = SpawnableHost::create(std::move(package), {}, descriptors.data(), descriptors.size(), ordinary);
        host.reset(ordinary.release());
    }
    if (result != Result::Ok)
    {
        throw std::runtime_error("Native host rejected nested package with result " +
                                 std::to_string(static_cast<unsigned>(result)));
    }
    return host->package();
}

auto countScope(const SpawnableHost& host, const Id& container,
                GeneratorInstanceId instance, const Id& system) -> std::size_t
{
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::copy(container.begin(), container.end(), scope.containerId);
    scope.instanceId = instance;
    auto count = std::size_t{};
    require(host.cpuParticleCount(scope, system.data(), count) == Result::Ok,
            "Could not query the scoped CPU world.");
    return count;
}

auto childSpawn(const SpawnableHostEvent& event, const Id& container)
    -> bool
{
    return event.kind == SpawnableHostEventKind::Spawn &&
           std::memcmp(event.containerId, container.data(), 16) == 0;
}

struct JournalReentrant final {
    SpawnableHost* host = nullptr;
    SpawnableDebugTarget target{};
    Id system{};
    bool busy = false;
};

auto journalBeforeNode(void* context, const DebugNodeVisit&) noexcept -> Result
{
    auto& probe = *static_cast<JournalReentrant*>(context);
    auto written = std::size_t{};
    auto required = std::size_t{};
    probe.busy = probe.host->validateCpuTopologyJournal(probe.target, probe.system.data(), 1) == Result::Busy &&
        probe.host->cpuTopologyStreams(nullptr, 0, written, required) == Result::Busy &&
        written == 0 && required == 0;
    return probe.busy ? Result::Ok : Result::InvalidArgument;
}

struct RibbonOwnerDrop final {
    std::unique_ptr<topology::CpuRibbonOwner>* owner = nullptr;
    bool called = false;
};

auto dropRibbonOwnerBeforeNode(void* context, const DebugNodeVisit&) noexcept -> Result
{
    auto& probe = *static_cast<RibbonOwnerDrop*>(context);
    if (!probe.called)
    {
        probe.called = true;
        probe.owner->reset();
    }
    return Result::Ok;
}

void verifyHostTopologyJournal(const std::string& path, bool batching)
{
    const auto bytes = read(path);
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok,
            "Could not load journal host fixture.");
    const auto parent = std::find_if(package.templates.begin(), package.templates.end(),
                                     [](const auto& value) { return !value.parentContainerId; });
    require(parent != package.templates.end() && parent->cpuPrograms.size() > 24,
            "Journal fixture has no parent CPU system.");
    const auto container = parent->containerId;
    auto system = Id{};
    std::copy_n(parent->cpuPrograms.data() + 8, 16, system.data());
    package.cpuPrograms = parent->cpuPrograms;
    package.autoDestroyWhenIdle = false;
    auto descriptors = registry();
    auto options = SpawnableHostOptions{};
    options.cpuParticleBatching = batching;
    options.cpuTopologyJournal = true;
    options.cpuTopologyJournalCapacityPerSystem = 64;
    auto host = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, options, descriptors.data(), descriptors.size(), host) == Result::Ok,
            "Could not create journal host.");
    auto root = SpawnableDebugTarget{};
    require(host->debugTarget({}, root) == Result::Ok &&
                host->validateCpuTopologyJournal(root, system.data(), 1) == Result::NotReady,
            "Root target unavailable or an uncaptured epoch was accepted.");
    auto probe = JournalReentrant{host.get(), root, system};
    require(host->setDebugHooks(root, {&probe, journalBeforeNode}) == Result::Ok &&
                host->advance(0, 0) == Result::Ok && probe.busy,
            "Journal validation was not guarded during execution.");
    require(host->setDebugHooks(root, {}) == Result::Ok, "Could not detach journal probe.");
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::copy(container.begin(), container.end(), scope.containerId);
    auto notice = SpawnableHostEvent{};
    while (host->popEvent(notice))
    {
        if (childSpawn(notice, container))
        {
            scope.instanceId = notice.instanceId;
        }
    }
    auto child = SpawnableDebugTarget{};
    require(scope.instanceId && host->debugTarget(scope, child) == Result::Ok,
            "Journal child target unavailable.");
    auto events = std::array<CpuParticleLifecycleEvent, 64>{};
    auto nodes = std::array<topology::Node, 8>{};
    auto eventCount = std::size_t{};
    auto nodeCount = std::size_t{};
    auto epoch = std::uint64_t{};
    auto token = std::uint64_t{};
    require(host->captureCpuTopologyJournal(root, system.data(), events.data(), 2, eventCount,
                nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::InsufficientWork &&
                eventCount == 0 && nodeCount == 0 && epoch == 0 && token == 0,
            "Short journal buffer was accepted.");
    require(host->captureCpuTopologyJournal(root, system.data(), events.data(), events.size(), eventCount,
                nodes.data(), 2, nodeCount, epoch, token) == Result::InsufficientWork &&
                eventCount == 0 && nodeCount == 0 && epoch == 0 && token == 0,
            "Short snapshot buffer was accepted.");
    require(host->captureCpuTopologyJournal(root, system.data(), events.data(), events.size(), eventCount,
                nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                eventCount == 3 && nodeCount == 3 && token != 0,
            "Root initial births or snapshot were lost on retry.");
    const auto rootEpoch = epoch;
    auto otherEventCount = std::size_t{};
    auto otherNodeCount = std::size_t{};
    auto otherEpoch = std::uint64_t{};
    auto otherToken = std::uint64_t{};
    auto otherSystem = system;
    otherSystem[0] ^= 1;
    require(host->advance(1, 1) == Result::Busy &&
                host->dispatchSignal(system.data()) == Result::Busy &&
                host->fireGameSignal("unused") == Result::Busy &&
                host->requestNaturalEnd() == Result::Busy &&
                host->notifyEndRequest(scope, system.data()) == Result::Busy &&
                host->notifyEndRequest({}, system.data()) == Result::Busy &&
                host->validateCpuTopologyJournal(root, system.data(), rootEpoch) == Result::Busy &&
                host->captureCpuTopologyJournal(root, system.data(), nullptr, 0, otherEventCount,
                    nullptr, 0, otherNodeCount, otherEpoch, otherToken) == Result::Busy &&
                host->commitCpuTopologyJournal(root, system.data(), token + 1) == Result::InvalidHandle &&
                host->commitCpuTopologyJournal(child, system.data(), token) == Result::InvalidHandle &&
                host->commitCpuTopologyJournal(root, otherSystem.data(), token) == Result::InvalidHandle &&
                host->abortCpuTopologyJournal(child, system.data(), token) == Result::InvalidHandle &&
                host->abortCpuTopologyJournal(root, otherSystem.data(), token) == Result::InvalidHandle,
            "Uncommitted journal did not block simulation and submission.");
    auto converted = std::array<topology::SequentialEvent, 64>{};
    auto convertedCount = std::size_t{};
    auto domain = nodes[0].ref;
    domain.particle = 0;
    require(topology::convertCpuTopologyEvents(domain, events.data(), eventCount, converted.data(),
                converted.size(), convertedCount) == Result::Ok && convertedCount == 3 &&
                converted[0].kind == topology::SequentialEventKind::Spawn,
            "Host root journal did not convert.");
    auto topologyNodes = std::array<topology::Node, 8>{};
    auto topologyEdges = std::array<topology::Edge, 8>{};
    auto topologyTails = std::array<topology::SequentialTail, 1>{};
    auto emptyState = topology::SequentialState{};
    auto state = topology::SequentialState{};
    require(topology::resetSequential(domain, 7, emptyState) == Result::Ok &&
                topology::updateSequential(emptyState, converted.data(), convertedCount, nodes.data(), nodeCount,
                    {topologyNodes.data(), topologyNodes.size(), topologyEdges.data(), topologyEdges.size(),
                     topologyTails.data(), topologyTails.size()}, state) == Result::Ok && state.view.edgeCount == 2,
            "Host journal and matching snapshot did not build sequential topology.");
    require(host->commitCpuTopologyJournal(root, system.data(), token) == Result::Ok,
            "Could not commit root topology capture.");
    require(host->captureCpuTopologyJournal(root, system.data(), nullptr, 0, otherEventCount,
                nullptr, 0, otherNodeCount, otherEpoch, otherToken) == Result::InvalidArgument,
            "A second consumer silently drained an already captured stream.");
    require(host->validateCpuTopologyJournal(root, system.data(), rootEpoch) == Result::Ok &&
                host->validateCpuTopologyJournal(root, system.data(), rootEpoch) == Result::Ok,
            "Two root Draws could not validate the shared snapshot.");
    require(host->captureCpuTopologyJournal(child, system.data(), events.data(), events.size(), eventCount,
                nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                eventCount == 3 && nodeCount == 3 && nodes[0].ref.instance == scope.instanceId &&
                nodes[0].ref.scope == root.hostGeneration &&
                std::memcmp(nodes[0].ref.owner, container.data(), 16) == 0,
            "Child first-tick journal or identity was lost.");
    const auto childEpoch = epoch;
    auto childDomain = nodes[0].ref;
    childDomain.particle = 0;
    auto childNodes = std::array<topology::Node, 8>{};
    auto childEdges = std::array<topology::Edge, 8>{};
    auto childTails = std::array<topology::SequentialTail, 1>{};
    auto childEmpty = topology::SequentialState{};
    auto childState = topology::SequentialState{};
    require(topology::convertCpuTopologyEvents(childDomain, events.data(), eventCount, converted.data(),
                converted.size(), convertedCount) == Result::Ok &&
                topology::resetSequential(childDomain, 7, childEmpty) == Result::Ok &&
                topology::updateSequential(childEmpty, converted.data(), convertedCount, nodes.data(), nodeCount,
                    {childNodes.data(), childNodes.size(), childEdges.data(), childEdges.size(),
                     childTails.data(), childTails.size()}, childState) == Result::Ok &&
                host->commitCpuTopologyJournal(child, system.data(), token) == Result::Ok,
            "Could not build and commit child topology.");
    require(host->advance(0.5, 0.5) == Result::Ok &&
                host->validateCpuTopologyJournal(root, system.data(), rootEpoch) == Result::NotReady &&
                host->validateCpuTopologyJournal(child, system.data(), childEpoch) == Result::NotReady,
            "Advance did not invalidate prior root and child epochs.");
    require(host->forceTerminate(scope) == Result::Ok &&
                host->validateCpuTopologyJournal(child, system.data(), childEpoch) == Result::InvalidHandle &&
                host->validateCpuTopologyJournal(child, system.data(), childEpoch) == Result::InvalidHandle &&
                host->validateCpuTopologyJournal(root, system.data(), rootEpoch) == Result::NotReady,
            "Force termination failed to invalidate all affected or stale Draws.");
    require(host->captureCpuTopologyJournal(root, system.data(), events.data(), events.size(), eventCount,
                nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok && eventCount == 0 && nodeCount == 3,
            "Surviving root could not be recaptured.");
    require(host->stop() == Result::Ok &&
                host->validateCpuTopologyJournal(root, system.data(), epoch) == Result::InvalidHandle &&
                host->commitCpuTopologyJournal(root, system.data(), token) == Result::InvalidHandle,
            "Stopped root geometry remained valid.");

    options.cpuTopologyJournalCapacityPerSystem = 2;
    auto overflow = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, options, descriptors.data(), descriptors.size(), overflow) == Result::Ok,
            "Could not create overflow fixture.");
    auto overflowRoot = SpawnableDebugTarget{};
    require(overflow->debugTarget({}, overflowRoot) == Result::Ok &&
                overflow->advance(0, 0) == Result::InsufficientWork &&
                overflow->validateCpuTopologyJournal(overflowRoot, system.data(), 1) == Result::InsufficientWork &&
                overflow->validateCpuTopologyJournal(overflowRoot, system.data(), 1) == Result::InsufficientWork,
            "Overflow was not durably visible to both consumers.");

    // The root has no CPU systems, so the first journal overflow must come
    // from the parent child world's first three-particle tick, not the root.
    auto childOverflowPackage = package;
    childOverflowPackage.cpuPrograms.clear();
    auto childOverflow = std::unique_ptr<SpawnableHost>{};
    auto childOverflowRoot = SpawnableDebugTarget{};
    auto childOverflowScope = SpawnableScope{};
    childOverflowScope.kind = SpawnableScopeKind::Instance;
    std::copy(container.begin(), container.end(), childOverflowScope.containerId);
    // A new GeneratorPool issues instance IDs from one; the failed first
    // step happens before the public Spawn notice is appended.
    childOverflowScope.instanceId = 1;
    auto childOverflowTarget = SpawnableDebugTarget{};
    require(SpawnableHost::create(std::move(childOverflowPackage), options, descriptors.data(), descriptors.size(),
                childOverflow) == Result::Ok && childOverflow->debugTarget({}, childOverflowRoot) == Result::Ok &&
                childOverflow->advance(0, 0) == Result::InsufficientWork &&
                childOverflow->debugTarget(childOverflowScope, childOverflowTarget) == Result::Ok &&
                childOverflow->validateCpuTopologyJournal(childOverflowRoot, system.data(), 1) == Result::InsufficientWork &&
                childOverflow->validateCpuTopologyJournal(childOverflowTarget, system.data(), 1) == Result::InsufficientWork &&
                childOverflow->validateCpuTopologyJournal(childOverflowTarget, system.data(), 1) == Result::InsufficientWork,
            "Child first-step overflow was not latched for all consumers.");

    auto aborted = std::unique_ptr<SpawnableHost>{};
    options.cpuTopologyJournalCapacityPerSystem = 64;
    require(SpawnableHost::create(package, options, descriptors.data(), descriptors.size(), aborted) == Result::Ok &&
                aborted->debugTarget({}, root) == Result::Ok && aborted->advance(0, 0) == Result::Ok &&
                aborted->captureCpuTopologyJournal(root, system.data(), events.data(), events.size(), eventCount,
                    nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                aborted->abortCpuTopologyJournal(root, system.data(), token) == Result::Ok &&
                aborted->validateCpuTopologyJournal(root, system.data(), epoch) == Result::NotReady &&
                aborted->validateCpuTopologyJournal(root, system.data(), epoch) == Result::NotReady &&
                aborted->advance(1, 1) == Result::NotReady,
            "Abandoned journal did not invalidate the host.");
    auto noRootSystems = package;
    noRootSystems.cpuPrograms.clear();
    auto empty = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(std::move(noRootSystems), options, descriptors.data(), descriptors.size(), empty) ==
                Result::Ok && empty->debugTarget({}, root) == Result::Ok &&
                empty->validateCpuTopologyJournal(root, system.data(), 1) == Result::InvalidHandle,
            "Empty root world did not reject an absent system.");
    auto disabledOptions = options;
    disabledOptions.cpuTopologyJournal = false;
    auto disabled = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, disabledOptions, descriptors.data(), descriptors.size(), disabled) ==
                Result::Ok && disabled->debugTarget({}, root) == Result::Ok &&
                disabled->validateCpuTopologyJournal(root, system.data(), 1) == Result::NotReady,
            "Disabled host journal appeared available.");

    auto interrupted = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, options, descriptors.data(), descriptors.size(), interrupted) == Result::Ok &&
                interrupted->debugTarget({}, root) == Result::Ok && interrupted->advance(0, 0) == Result::Ok,
            "Could not start interrupted journal fixture.");
    scope.instanceId = 0;
    while (interrupted->popEvent(notice))
    {
        if (childSpawn(notice, container))
        {
            scope.instanceId = notice.instanceId;
        }
    }
    require(scope.instanceId && interrupted->captureCpuTopologyJournal(root, system.data(), events.data(),
                events.size(), eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                interrupted->forceTerminate(scope) == Result::Ok &&
                interrupted->validateCpuTopologyJournal(root, system.data(), epoch) == Result::NotReady &&
                interrupted->commitCpuTopologyJournal(root, system.data(), token) == Result::NotReady,
            "Force during another scope's capture did not fail closed.");

    auto poolOptions = SpawnableHostPoolOptions{};
    poolOptions.capacity = 1;
    poolOptions.host.cpuParticleBatching = batching;
    poolOptions.host.cpuTopologyJournal = true;
    poolOptions.host.cpuTopologyJournalCapacityPerSystem = 64;
    poolOptions.registry = descriptors.data();
    poolOptions.registryCount = descriptors.size();
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    require(SpawnableHostPool::create(package, poolOptions, pool) == Result::Ok,
            "Could not prepare journal host pool.");
    auto applyInitial = [&](SpawnableHost* value, const SpawnableDebugTarget& target) {
        if (eventCount != 3 || nodeCount != 3)
        {
            return false;
        }
        auto currentDomain = nodes[0].ref;
        currentDomain.particle = 0;
        auto localEvents = std::array<topology::SequentialEvent, 64>{};
        auto localCount = std::size_t{};
        auto localNodes = std::array<topology::Node, 8>{};
        auto localEdges = std::array<topology::Edge, 8>{};
        auto localTails = std::array<topology::SequentialTail, 1>{};
        auto previous = topology::SequentialState{};
        auto next = topology::SequentialState{};
        return topology::convertCpuTopologyEvents(currentDomain, events.data(), eventCount,
                   localEvents.data(), localEvents.size(), localCount) == Result::Ok &&
            topology::resetSequential(currentDomain, 7, previous) == Result::Ok &&
            topology::updateSequential(previous, localEvents.data(), localCount, nodes.data(), nodeCount,
                {localNodes.data(), localNodes.size(), localEdges.data(), localEdges.size(),
                 localTails.data(), localTails.size()}, next) == Result::Ok &&
            next.view.edgeCount == 2 &&
            value->commitCpuTopologyJournal(target, system.data(), token) == Result::Ok;
    };
    auto boundedOptions = options;
    boundedOptions.cpuTopologyMaxStreamsPerEpoch = 1;
    auto bounded = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, boundedOptions, descriptors.data(), descriptors.size(), bounded) ==
                Result::Ok && bounded->debugTarget({}, root) == Result::Ok && bounded->advance(0, 0) == Result::Ok &&
                bounded->captureCpuTopologyJournal(root, system.data(), events.data(), events.size(), eventCount,
                    nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok && applyInitial(bounded.get(), root),
            "Could not initialize bounded stream fixture.");
    const auto boundedRootEpoch = epoch;
    scope.instanceId = 0;
    while (bounded->popEvent(notice))
    {
        if (childSpawn(notice, container))
        {
            scope.instanceId = notice.instanceId;
        }
    }
    auto inspection = CpuTopologyJournalInspection{};
    auto legacyPending = std::size_t{99};
    auto legacyLive = std::size_t{99};
    require(scope.instanceId && bounded->debugTarget(scope, child) == Result::Ok &&
                bounded->inspectCpuTopologyJournal(child, system.data(), {}, inspection) ==
                    Result::InsufficientWork && inspection.valid && inspection.streamCountsValid &&
                inspection.streamTableFull && inspection.streamsUsed == 1 && inspection.streamCapacity == 1 &&
                inspection.pendingEvents == 3 && inspection.liveNodes == 3 &&
                bounded->inspectCpuTopologyJournal(child, system.data(), {}, legacyPending, legacyLive) ==
                    Result::InsufficientWork && !legacyPending && !legacyLive &&
                bounded->captureCpuTopologyJournal(child, system.data(), events.data(), events.size(), eventCount,
                    nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::InsufficientWork &&
                bounded->validateCpuTopologyJournal(root, system.data(), boundedRootEpoch) == Result::Ok &&
                bounded->validateCpuTopologyJournal(child, system.data(), boundedRootEpoch) == Result::NotReady,
            "Stream table preflight disturbed an existing stream.");
    require(bounded->advance(0, 0) == Result::Ok &&
                bounded->inspectCpuTopologyJournal(child, system.data(), {}, inspection) == Result::Ok &&
                inspection.valid && inspection.streamCountsValid && !inspection.streamTableFull &&
                inspection.streamsUsed == 0 && inspection.streamCapacity == 1 &&
                inspection.pendingEvents == 3 && inspection.liveNodes == 3 &&
                bounded->captureCpuTopologyJournal(child, system.data(), events.data(), events.size(), eventCount,
                    nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                applyInitial(bounded.get(), child),
            "Stream table retry lost the child's journal.");
    auto oldTarget = SpawnableDebugTarget{};
    for (auto cycle = 0; cycle < 2; ++cycle)
    {
        auto lease = SpawnableHostLease{};
        auto value = static_cast<SpawnableHost*>(nullptr);
        require(pool->acquire(lease, value) == Result::Ok && value,
                "Could not acquire journal host.");
        if (cycle)
        {
            require(value->validateCpuTopologyJournal(oldTarget, system.data(), 1) == Result::InvalidHandle,
                    "Pool reset revived an old target.");
        }
        require(value->debugTarget({}, root) == Result::Ok && value->advance(0, 0) == Result::Ok &&
                    value->captureCpuTopologyJournal(root, system.data(), events.data(), events.size(), eventCount,
                        nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                    applyInitial(value, root),
                "Reused root lost initial journal events.");
        scope.instanceId = 0;
        while (value->popEvent(notice))
        {
            if (childSpawn(notice, container))
            {
                scope.instanceId = notice.instanceId;
            }
        }
        require(scope.instanceId && value->debugTarget(scope, child) == Result::Ok &&
                    value->captureCpuTopologyJournal(child, system.data(), events.data(), events.size(), eventCount,
                        nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                    applyInitial(value, child),
                "Reused child lost initial journal events.");
        require(value->advance(10, 10) == Result::Ok &&
                    value->validateCpuTopologyJournal(child, system.data(), epoch) == Result::InvalidHandle,
                "Natural retirement did not invalidate the child.");
        require(value->captureCpuTopologyJournal(root, system.data(), events.data(), events.size(), eventCount,
                    nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                    nodeCount == 0 && eventCount == 3 &&
                    events[0].kind == CpuParticleLifecycleKind::Death &&
                    events[1].kind == CpuParticleLifecycleKind::Death &&
                    events[2].kind == CpuParticleLifecycleKind::Death,
                "Could not capture root before pool reset.");
        oldTarget = root;
        require(pool->release(lease) == Result::Ok, "Could not release journal host.");
    }

    // A coordinator that has started capture owns the scope/system for its
    // entire lifetime, not just for one epoch. Existing clients remain opt-out.
    auto strictOptions = options;
    strictOptions.cpuTopologyRequireCoordinator = true;
    strictOptions.cpuTopologyMaxCoordinators = 2;
    auto invalidOptions = strictOptions;
    invalidOptions.cpuTopologyJournal = false;
    auto invalid = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, invalidOptions, descriptors.data(), descriptors.size(), invalid) ==
                Result::InvalidArgument,
            "Coordinator mode without journals was accepted.");
    auto strict = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, strictOptions, descriptors.data(), descriptors.size(), strict) == Result::Ok &&
                strict->debugTarget({}, root) == Result::Ok && strict->advance(0, 0) == Result::Ok,
            "Could not create strict coordinator host.");
    scope.instanceId = 0;
    while (strict->popEvent(notice))
    {
        if (childSpawn(notice, container))
        {
            scope.instanceId = notice.instanceId;
        }
    }
    require(scope.instanceId && strict->debugTarget(scope, child) == Result::Ok,
            "Strict coordinator child target unavailable.");
    auto rootCoordinator = CpuTopologyCoordinator{};
    auto childCoordinator = CpuTopologyCoordinator{};
    auto duplicate = CpuTopologyCoordinator{};
    auto pendingEvents = std::size_t{};
    auto liveNodes = std::size_t{};
    require(strict->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                strict->claimCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::Ok &&
                strict->claimCpuTopologyCoordinator(root, system.data(), duplicate) == Result::InvalidHandle &&
                !duplicate.serial &&
                strict->captureCpuTopologyJournal(root, system.data(), events.data(), events.size(), eventCount,
                    nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::InvalidHandle &&
                strict->captureCpuTopologyJournal(root, system.data(), childCoordinator, events.data(), events.size(),
                    eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::InvalidHandle &&
                strict->captureCpuTopologyJournal(root, system.data(), rootCoordinator, events.data(), 2,
                    eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::InsufficientWork &&
                strict->validateCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                strict->inspectCpuTopologyJournal(root, system.data(), rootCoordinator, pendingEvents, liveNodes) ==
                    Result::Ok && pendingEvents == 3 && liveNodes == 3 &&
                strict->inspectCpuTopologyJournal(root, system.data(), rootCoordinator, pendingEvents, pendingEvents) ==
                    Result::InvalidArgument &&
                !eventCount && !nodeCount && !epoch && !token,
            "Strict claim, unowned bypass or short-buffer contract failed.");
    require(strict->captureCpuTopologyJournal(root, system.data(), rootCoordinator, events.data(), events.size(),
                eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                eventCount == 3 && nodeCount == 3 &&
                strict->claimCpuTopologyCoordinator(root, system.data(), duplicate) == Result::Busy &&
                strict->validateCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::Busy &&
                strict->inspectCpuTopologyJournal(child, system.data(), childCoordinator, pendingEvents, liveNodes) ==
                    Result::Busy && !pendingEvents && !liveNodes &&
                strict->commitCpuTopologyJournal(root, system.data(), token) == Result::InvalidHandle &&
                strict->commitCpuTopologyJournal(root, system.data(), childCoordinator, token) == Result::InvalidHandle &&
                strict->abortCpuTopologyJournal(child, system.data(), childCoordinator, token) == Result::InvalidHandle &&
                strict->abandonCpuTopologyCoordinator(root, system.data(), childCoordinator) == Result::InvalidHandle &&
                strict->validateCpuTopologyJournal(root, system.data(), rootCoordinator, epoch) == Result::Busy &&
                strict->commitCpuTopologyJournal(root, system.data(), rootCoordinator, token) == Result::Ok &&
                strict->validateCpuTopologyJournal(root, system.data(), rootCoordinator, epoch) == Result::Ok &&
                strict->validateCpuTopologyJournal(root, system.data(), rootCoordinator, epoch) == Result::Ok,
            "Wrong owner disturbed capture or shared Draw validation failed.");
    const auto strictEpoch = epoch;
    require(strict->advance(0.5, 0.5) == Result::Ok &&
                strict->validateCpuTopologyJournal(root, system.data(), rootCoordinator, strictEpoch) == Result::NotReady &&
                strict->claimCpuTopologyCoordinator(root, system.data(), duplicate) == Result::InvalidHandle &&
                strict->captureCpuTopologyJournal(child, system.data(), childCoordinator, events.data(), events.size(),
                    eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                strict->abandonCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                strict->commitCpuTopologyJournal(child, system.data(), childCoordinator, token) == Result::NotReady &&
                strict->validateCpuTopologyJournal(root, system.data(), rootCoordinator, strictEpoch) == Result::NotReady &&
                strict->advance(1, 1) == Result::NotReady,
            "Abandon during another capture did not fail the host closed.");

    auto reservations = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, strictOptions, descriptors.data(), descriptors.size(), reservations) ==
                Result::Ok && reservations->debugTarget({}, root) == Result::Ok &&
                reservations->advance(0, 0) == Result::Ok,
            "Could not create coordinator reservation fixture.");
    scope.instanceId = 0;
    while (reservations->popEvent(notice))
    {
        if (childSpawn(notice, container))
        {
            scope.instanceId = notice.instanceId;
        }
    }
    auto noCoordinator = CpuTopologyCoordinator{};
    require(scope.instanceId && reservations->debugTarget(scope, child) == Result::Ok &&
                reservations->abandonCpuTopologyCoordinator(root, system.data(), noCoordinator) ==
                    Result::InvalidHandle &&
                reservations->captureCpuTopologyJournal(root, system.data(), noCoordinator, events.data(), events.size(),
                    eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::InvalidHandle &&
                reservations->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                reservations->claimCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::Ok &&
                reservations->captureCpuTopologyJournal(root, system.data(), rootCoordinator, events.data(), 2,
                    eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::InsufficientWork,
            "Unclaimed access or short reservation capture behaved incorrectly.");
    auto releasedRoot = rootCoordinator;
    require(reservations->abandonCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                reservations->abandonCpuTopologyCoordinator(root, system.data(), releasedRoot) == Result::InvalidHandle &&
                reservations->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                rootCoordinator.serial != releasedRoot.serial &&
                reservations->captureCpuTopologyJournal(root, system.data(), releasedRoot, events.data(), events.size(),
                    eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::InvalidHandle &&
                reservations->captureCpuTopologyJournal(root, system.data(), rootCoordinator, events.data(), events.size(),
                    eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                eventCount == 3 && nodeCount == 3,
            "Unused reservation did not release and preserve the complete journal.");
    auto releasedChild = childCoordinator;
    require(reservations->abandonCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::Ok &&
                reservations->claimCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::Busy &&
                reservations->commitCpuTopologyJournal(root, system.data(), rootCoordinator, token) == Result::Ok &&
                reservations->validateCpuTopologyJournal(root, system.data(), rootCoordinator, epoch) == Result::Ok &&
                reservations->claimCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::Ok &&
                childCoordinator.serial != releasedChild.serial &&
                reservations->abandonCpuTopologyCoordinator(child, system.data(), releasedChild) ==
                    Result::InvalidHandle &&
                reservations->abandonCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                reservations->advance(1, 1) == Result::NotReady,
            "Unused sibling disturbed capture, or captured owner did not fail closed.");

    auto emptyCapture = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, strictOptions, descriptors.data(), descriptors.size(), emptyCapture) ==
                Result::Ok && emptyCapture->debugTarget({}, root) == Result::Ok &&
                emptyCapture->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                emptyCapture->captureCpuTopologyJournal(root, system.data(), rootCoordinator, nullptr, 0, eventCount,
                    nullptr, 0, nodeCount, epoch, token) == Result::Ok &&
                !eventCount && !nodeCount && token &&
                emptyCapture->abandonCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                emptyCapture->commitCpuTopologyJournal(root, system.data(), rootCoordinator, token) == Result::NotReady &&
                emptyCapture->advance(0, 0) == Result::NotReady,
            "Even an empty successful outstanding capture must fail closed on abandonment.");

    auto failedReservationOptions = strictOptions;
    failedReservationOptions.cpuTopologyJournalCapacityPerSystem = 2;
    auto failedReservation = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, failedReservationOptions, descriptors.data(), descriptors.size(),
                failedReservation) == Result::Ok &&
                failedReservation->debugTarget({}, root) == Result::Ok &&
                failedReservation->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                failedReservation->advance(0, 0) == Result::InsufficientWork &&
                failedReservation->abandonCpuTopologyCoordinator(root, system.data(), rootCoordinator) ==
                    Result::InsufficientWork &&
                failedReservation->claimCpuTopologyCoordinator(root, system.data(), duplicate) ==
                    Result::InsufficientWork,
            "A failed journal must not be made reusable by abandoning an untouched reservation.");

    auto boundedCoordinatorOptions = strictOptions;
    boundedCoordinatorOptions.cpuTopologyMaxCoordinators = 1;
    auto coordinatorOverflow = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, boundedCoordinatorOptions, descriptors.data(), descriptors.size(),
                coordinatorOverflow) == Result::Ok &&
                coordinatorOverflow->debugTarget({}, root) == Result::Ok &&
                coordinatorOverflow->advance(0, 0) == Result::Ok,
            "Could not create bounded coordinator host.");
    scope.instanceId = 0;
    while (coordinatorOverflow->popEvent(notice))
    {
        if (childSpawn(notice, container))
        {
            scope.instanceId = notice.instanceId;
        }
    }
    require(scope.instanceId && coordinatorOverflow->debugTarget(scope, child) == Result::Ok &&
                coordinatorOverflow->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                coordinatorOverflow->claimCpuTopologyCoordinator(child, system.data(), childCoordinator) ==
                    Result::InsufficientWork &&
                coordinatorOverflow->validateCpuTopologyJournal(root, system.data(), rootCoordinator, 1) ==
                    Result::NotReady &&
                coordinatorOverflow->abandonCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                coordinatorOverflow->claimCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::Ok &&
                coordinatorOverflow->captureCpuTopologyJournal(child, system.data(), childCoordinator,
                    events.data(), events.size(), eventCount, nodes.data(), nodes.size(),
                    nodeCount, epoch, token) == Result::Ok &&
                coordinatorOverflow->commitCpuTopologyJournal(child, system.data(), childCoordinator, token) == Result::Ok,
            "Full coordinator table disturbed history or prevented retry after release.");

    auto zeroOptions = strictOptions;
    zeroOptions.cpuTopologyMaxCoordinators = 0;
    auto zero = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, zeroOptions, descriptors.data(), descriptors.size(), zero) == Result::Ok &&
                zero->debugTarget({}, root) == Result::Ok &&
                zero->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::InsufficientWork &&
                zero->advance(0, 0) == Result::Ok,
            "Zero coordinator capacity unexpectedly poisoned the host.");

    auto strictAbort = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, strictOptions, descriptors.data(), descriptors.size(), strictAbort) ==
                Result::Ok && strictAbort->debugTarget({}, root) == Result::Ok &&
                strictAbort->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                strictAbort->advance(0, 0) == Result::Ok &&
                strictAbort->captureCpuTopologyJournal(root, system.data(), rootCoordinator, events.data(), events.size(),
                    eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                strictAbort->abortCpuTopologyJournal(root, system.data(), rootCoordinator, token + 1) ==
                    Result::InvalidHandle &&
                strictAbort->abortCpuTopologyJournal(root, system.data(), rootCoordinator, token) == Result::Ok &&
                strictAbort->validateCpuTopologyJournal(root, system.data(), rootCoordinator, epoch) == Result::NotReady,
            "Strict capture abort did not invalidate the host.");

    auto retired = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, boundedCoordinatorOptions, descriptors.data(), descriptors.size(), retired) ==
                Result::Ok && retired->debugTarget({}, root) == Result::Ok && retired->advance(0, 0) == Result::Ok,
            "Could not create retired coordinator fixture.");
    scope.instanceId = 0;
    while (retired->popEvent(notice))
    {
        if (childSpawn(notice, container))
        {
            scope.instanceId = notice.instanceId;
        }
    }
    require(scope.instanceId && retired->debugTarget(scope, child) == Result::Ok &&
                retired->claimCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::Ok &&
                retired->advance(10, 10) == Result::Ok &&
                retired->validateCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::Ok &&
                retired->captureCpuTopologyJournal(child, system.data(), childCoordinator,
                    events.data(), events.size(), eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) ==
                    Result::Ok && eventCount > 0 &&
                retired->commitCpuTopologyJournal(child, system.data(), childCoordinator, token) == Result::Ok &&
                retired->advance(10.1, 0.1) == Result::Ok &&
                retired->validateCpuTopologyJournal(child, system.data(), childCoordinator, epoch) == Result::InvalidHandle &&
                retired->abandonCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::InvalidHandle &&
                retired->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                retired->captureCpuTopologyJournal(root, system.data(), childCoordinator, events.data(), events.size(),
                    eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::InvalidHandle,
            "Natural retirement did not preserve and drain child history before reclaiming its slot.");

    auto forced = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, strictOptions, descriptors.data(), descriptors.size(), forced) == Result::Ok &&
                forced->debugTarget({}, root) == Result::Ok && forced->advance(0, 0) == Result::Ok,
            "Could not create coordinator force fixture.");
    scope.instanceId = 0;
    while (forced->popEvent(notice))
    {
        if (childSpawn(notice, container))
        {
            scope.instanceId = notice.instanceId;
        }
    }
    require(scope.instanceId && forced->debugTarget(scope, child) == Result::Ok &&
                forced->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                forced->claimCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::Ok &&
                forced->forceTerminate(scope) == Result::Ok &&
                forced->abandonCpuTopologyCoordinator(child, system.data(), childCoordinator) == Result::InvalidHandle &&
                forced->captureCpuTopologyJournal(root, system.data(), rootCoordinator, events.data(), events.size(),
                    eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                forced->forceTerminate({}) == Result::Ok &&
                forced->commitCpuTopologyJournal(root, system.data(), rootCoordinator, token) == Result::InvalidHandle &&
                forced->abandonCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::InvalidHandle,
            "Force did not retire coordinator identities and the pending capture.");

    auto stopped = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(package, strictOptions, descriptors.data(), descriptors.size(), stopped) == Result::Ok &&
                stopped->debugTarget({}, root) == Result::Ok &&
                stopped->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                stopped->advance(0, 0) == Result::Ok &&
                stopped->captureCpuTopologyJournal(root, system.data(), rootCoordinator, events.data(), events.size(),
                    eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
                stopped->stop() == Result::Ok &&
                stopped->commitCpuTopologyJournal(root, system.data(), rootCoordinator, token) == Result::InvalidHandle &&
                stopped->abandonCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::InvalidHandle,
            "Stop did not retire coordinator identities and the pending capture.");

    auto strictPoolOptions = poolOptions;
    strictPoolOptions.host.cpuTopologyRequireCoordinator = true;
    strictPoolOptions.host.cpuTopologyMaxCoordinators = 1;
    auto strictPool = std::unique_ptr<SpawnableHostPool>{};
    require(SpawnableHostPool::create(package, strictPoolOptions, strictPool) == Result::Ok,
            "Could not prepare coordinator pool.");
    auto oldCoordinator = CpuTopologyCoordinator{};
    auto oldCaptureToken = std::uint64_t{};
    oldTarget = {};
    for (auto cycle = 0; cycle < 2; ++cycle)
    {
        auto lease = SpawnableHostLease{};
        auto value = static_cast<SpawnableHost*>(nullptr);
        require(strictPool->acquire(lease, value) == Result::Ok && value &&
                    value->debugTarget({}, root) == Result::Ok,
                "Could not acquire coordinator pool host.");
        if (cycle)
        {
            require(value->validateCpuTopologyJournal(oldTarget, system.data(), oldCoordinator, 1) ==
                        Result::InvalidHandle &&
                    value->commitCpuTopologyJournal(oldTarget, system.data(), oldCoordinator, oldCaptureToken) ==
                        Result::InvalidHandle &&
                    value->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok &&
                    value->captureCpuTopologyJournal(root, system.data(), oldCoordinator, events.data(), events.size(),
                        eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::InvalidHandle,
                    "Pool reset revived an old coordinator or capture token.");
        }
        else
        {
            require(value->claimCpuTopologyCoordinator(root, system.data(), rootCoordinator) == Result::Ok,
                    "Could not claim first pool coordinator.");
        }
        require(value->advance(0, 0) == Result::Ok &&
                    value->captureCpuTopologyJournal(root, system.data(), rootCoordinator, events.data(), events.size(),
                        eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok,
                "Could not capture before coordinator pool reset.");
        oldTarget = root;
        oldCoordinator = rootCoordinator;
        oldCaptureToken = token;
        require(strictPool->release(lease) == Result::Ok,
                "Pool reset with outstanding coordinator capture failed.");
    }

    // A same-thread host callback may release an owner during a host operation.
    // Unused reservations must be reclaimed later, while used owners latch a
    // host failure even though ordinary abandon would return Busy here.
    const auto ribbonLimits = topology::CpuRibbonLimits{64, 8, 8, 2, 8, 16, 8, 16, 48};
    const auto ribbonPlane = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    {
        auto raw = std::unique_ptr<SpawnableHost>{};
        require(SpawnableHost::create(package, strictOptions, descriptors.data(), descriptors.size(), raw) == Result::Ok,
                "Could not create child Ribbon host.");
        auto sharedHost = std::shared_ptr<SpawnableHost>{std::move(raw)};
        require(sharedHost->debugTarget({}, root) == Result::Ok && sharedHost->advance(0, 0) == Result::Ok,
                "Could not start child Ribbon host.");
        scope.instanceId = 0;
        while (sharedHost->popEvent(notice))
        {
            if (childSpawn(notice, container))
            {
                scope.instanceId = notice.instanceId;
            }
        }
        auto rootOwner = std::unique_ptr<topology::CpuRibbonOwner>{};
        auto childOwner = std::unique_ptr<topology::CpuRibbonOwner>{};
        require(scope.instanceId && sharedHost->debugTarget(scope, child) == Result::Ok &&
                    topology::CpuRibbonOwner::createForHost(sharedHost, root, system.data(), 7, ribbonLimits,
                        rootOwner) == Result::Ok &&
                    topology::CpuRibbonOwner::createForHost(sharedHost, child, system.data(), 7, ribbonLimits,
                        childOwner) == Result::Ok,
                "Could not claim separate root and child Ribbon owners.");
        const auto childUpdate = childOwner->update(1, ribbonPlane);
        require(childUpdate == Result::Ok || childUpdate == Result::InvalidArgument,
                "Child Ribbon capture did not commit its topology.");
        require(sharedHost->forceTerminate(scope) == Result::Ok &&
                    childOwner->retire() == Result::InvalidHandle &&
                    sharedHost->advance(0.5, 0.5) == Result::Ok,
                "Retiring a dead child owner damaged the surviving root.");
    }
    for (auto used = 0; used != 2; ++used)
    {
        auto raw = std::unique_ptr<SpawnableHost>{};
        require(SpawnableHost::create(package, strictOptions, descriptors.data(), descriptors.size(), raw) == Result::Ok,
                "Could not create reentrant Ribbon host.");
        auto sharedHost = std::shared_ptr<SpawnableHost>{std::move(raw)};
        auto ribbonOwner = std::unique_ptr<topology::CpuRibbonOwner>{};
        require(sharedHost->debugTarget({}, root) == Result::Ok &&
                    topology::CpuRibbonOwner::createForHost(sharedHost, root, system.data(), 7, ribbonLimits,
                        ribbonOwner) == Result::Ok,
                "Could not reserve reentrant Ribbon owner.");
        if (used)
        {
            require(ribbonOwner->update(1, ribbonPlane) == Result::Ok,
                    "Could not capture empty initial Ribbon epoch.");
        }
        auto drop = RibbonOwnerDrop{&ribbonOwner, false};
        require(sharedHost->setDebugHooks(root, {&drop, dropRibbonOwnerBeforeNode}) == Result::Ok,
                "Could not install reentrant Ribbon drop.");
        const auto stepResult = sharedHost->advance(0, 0);
        require(drop.called && !ribbonOwner && (stepResult == Result::Ok || stepResult == Result::NotReady),
                "Reentrant Ribbon drop did not run.");
        if (used)
        {
            require(sharedHost->advance(1, 1) == Result::NotReady,
                    "Reentrant used-owner destruction did not fail the host closed.");
        }
        else
        {
            require(stepResult == Result::Ok &&
                        sharedHost->setDebugHooks(root, {}) == Result::Ok &&
                        topology::CpuRibbonOwner::createForHost(sharedHost, root, system.data(), 7, ribbonLimits,
                            ribbonOwner) == Result::Ok,
                    "Unused reentrant reservation could not be reclaimed.");
        }
    }
    {
        auto playbackOptions = strictOptions;
        playbackOptions.cpuTopologyMaxCoordinators = 128;
        auto raw = std::unique_ptr<SpawnableHost>{};
        require(SpawnableHost::create(package, playbackOptions, descriptors.data(), descriptors.size(), raw) ==
                    Result::Ok, "Could not create nested playback host.");
        auto sharedHost = std::shared_ptr<SpawnableHost>{std::move(raw)};
        auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
        require(topology::CpuRibbonPlayback::createForHost(sharedHost, 7, ribbonLimits, 0, playback) == Result::Ok &&
                    playback->synchronize() == Result::InsufficientWork,
                "Could not size the root playback stream set.");
        auto needed = playback->diagnostic().requiredStreams;
        require(needed > 0 && playback->growStreams(needed) == Result::Ok &&
                    playback->synchronize() == Result::Ok,
                "Could not synchronize the initial playback root.");
        require(playback->advance(0, 0) == Result::InsufficientWork,
                "New child streams did not trigger a bounded playback shortage.");
        const auto shortage = playback->diagnostic();
        require(!shortage.terminal && shortage.streamCapacityKnown && shortage.requiredStreams > needed &&
                    playback->growStreams(shortage.requiredStreams) == Result::Ok &&
                    playback->synchronize() == Result::Ok,
                "Could not recover the new child stream without advancing again.");
        auto streams = std::vector<SpawnableCpuTopologyStream>(shortage.requiredStreams);
        auto written = std::size_t{};
        auto required = std::size_t{};
        require(playback->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
                    written == streams.size(), "Nested playback stream list was incomplete.");
        const auto childStream = std::find_if(streams.begin(), streams.end(), [&](const auto& stream) {
            return stream.target.scope.kind == SpawnableScopeKind::Instance &&
                std::equal(container.begin(), container.end(), stream.target.scope.containerId) &&
                std::equal(system.begin(), system.end(), stream.systemId);
        });
        require(childStream != streams.end(), "Nested playback did not discover the child CPU system.");
        const auto childIdentity = *childStream;
        auto retireScope = childIdentity.target.scope;
        require(playback->forceTerminate(retireScope) == Result::Ok &&
                    playback->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok,
                "Nested playback could not retire a child scope.");
        require(std::none_of(streams.begin(), streams.begin() + written, [&](const auto& stream) {
                    return stream.target.scope.kind == SpawnableScopeKind::Instance &&
                        stream.target.scope.instanceId == childIdentity.target.scope.instanceId &&
                        std::equal(container.begin(), container.end(), stream.target.scope.containerId);
                }) &&
                    std::any_of(streams.begin(), streams.begin() + written, [&](const auto& stream) {
                        return stream.target.scope.kind == SpawnableScopeKind::Effect &&
                            std::equal(system.begin(), system.end(), stream.systemId);
                    }) &&
                    playback->advance(0.5, 0.5) == Result::Ok,
                "Retired child remained live or damaged the root coordinator.");
        require(playback->stop() == Result::Ok, "Could not stop nested playback.");
    }
}

void verifyCpuRetention(const std::string& path)
{
    auto host = host::PlaybackHost{};
    const auto package = createHost(path, host);
    const auto &parent = *std::find_if(package.templates.begin(), package.templates.end(),
                                       [](const auto &t) { return !t.parentContainerId; });
    const auto &child = *std::find_if(package.templates.begin(), package.templates.end(),
                                      [](const auto &t) { return t.parentContainerId.has_value(); });
    const auto parentId = parent.containerId, childId = child.containerId;
    auto systemId = Id{};
    require(parent.cpuPrograms.size() > 24, "Missing parent CPU system.");
    std::copy_n(parent.cpuPrograms.data() + 8, 16, systemId.data());
    require(package.templates.size() == 2,
            "Retention fixture did not contain both static templates.");
    require(host->advance(0, 0) == Result::Ok,
            "Could not evaluate nested retention fixture at start.");
    auto parentInstance = GeneratorInstanceId{};
    auto childCount = 0u;
    auto event = SpawnableHostEvent{};
    while (host->popEvent(event))
    {
        if (childSpawn(event, parentId))
        {
            parentInstance = event.instanceId;
        }
        if (childSpawn(event, childId))
        {
            ++childCount;
        }
    }
    require(parentInstance != 0 && childCount == 1,
            "Parent OnStart did not spawn its dynamically owned child.");
    require(countScope(*host, parentId, parentInstance, systemId) == 3,
            "Parent CPU system did not emit its finite three-particle burst.");
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::copy(parentId.begin(), parentId.end(), scope.containerId);
    scope.instanceId = parentInstance;
    auto target = SpawnableDebugTarget{};
    require(host->debugTarget(scope, target) == Result::Ok, "Child debug target unavailable.");
    auto childNodes = std::array<topology::Node, 3>{};
    auto written = std::size_t{};
    require(host->cpuTopologySnapshot(target, systemId.data(), childNodes.data(), childNodes.size(), written) == Result::Ok &&
                written == 3, "Child topology snapshot unavailable.");
    require(childNodes[0].ref.scope == target.hostGeneration &&
                childNodes[0].ref.instance == parentInstance &&
                std::memcmp(childNodes[0].ref.owner, parentId.data(), 16) == 0 &&
                std::memcmp(childNodes[0].ref.system, systemId.data(), 16) == 0,
            "Child topology identity lost its host, owner or system.");
    static auto previousPrepared = topology::NodeRef{};
    if (prepared)
    {
        if (previousPrepared.scope != 0)
        {
            require(childNodes[0].ref.particle == previousPrepared.particle &&
                        childNodes[0].ref.scope != previousPrepared.scope &&
                        topology::compare(childNodes[0].ref, previousPrepared) != 0,
                    "Reused child CPU world revived an old identity.");
        }
        previousPrepared = childNodes[0].ref;
    }
    require(host->cpuTopologySnapshot(target, systemId.data(), childNodes.data(), 2, written) == Result::InsufficientWork &&
                written == 0, "Child topology snapshot silently truncated.");
    auto duplicatePackage = package;
    duplicatePackage.cpuPrograms = parent.cpuPrograms;
    duplicatePackage.autoDestroyWhenIdle = false;
    auto descriptors = registry();
    auto comparisonHost = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(std::move(duplicatePackage), {}, descriptors.data(), descriptors.size(),
                                  comparisonHost) == Result::Ok &&
                comparisonHost->advance(0, 0) == Result::Ok, "Could not create root/child identity comparison.");
    auto rootTarget = SpawnableDebugTarget{};
    require(comparisonHost->debugTarget({}, rootTarget) == Result::Ok, "Root target unavailable.");
    auto rootNodes = std::array<topology::Node, 3>{};
    require(comparisonHost->cpuTopologySnapshot(rootTarget, systemId.data(), rootNodes.data(), rootNodes.size(), written) == Result::Ok &&
                written == 3, "Root snapshot unavailable.");
    auto comparisonEvent = SpawnableHostEvent{};
    auto comparisonScope = SpawnableScope{};
    comparisonScope.kind = SpawnableScopeKind::Instance;
    std::copy(parentId.begin(), parentId.end(), comparisonScope.containerId);
    while (comparisonHost->popEvent(comparisonEvent))
    {
        if (childSpawn(comparisonEvent, parentId))
        {
            comparisonScope.instanceId = comparisonEvent.instanceId;
        }
    }
    auto comparisonTarget = SpawnableDebugTarget{};
    require(comparisonHost->debugTarget(comparisonScope, comparisonTarget) == Result::Ok &&
                comparisonHost->cpuTopologySnapshot(comparisonTarget, systemId.data(), childNodes.data(), childNodes.size(), written) == Result::Ok &&
                written == 3, "Comparison child snapshot unavailable.");
    require(rootNodes[0].ref.particle == childNodes[0].ref.particle &&
                topology::compare(rootNodes[0].ref, childNodes[0].ref) != 0,
            "Root and child with the same system and particle ID aliased.");
    require(comparisonHost->forceTerminate(comparisonScope) == Result::Ok &&
                comparisonHost->cpuTopologySnapshot(comparisonTarget, systemId.data(), childNodes.data(), childNodes.size(), written) == Result::InvalidHandle,
            "Force-terminated child scope remained readable.");
    require(host->advance(1, 1) == Result::Ok,
            "Could not reach the parent's natural lifetime deadline.");
    require(host->cpuTopologySnapshot(target, systemId.data(), childNodes.data(), childNodes.size(), written) == Result::Ok &&
                written == 3, "Retiring child particle snapshot was not retained.");
    require(countScope(*host, parentId, parentInstance, systemId) == 3 &&
                host->activeCount() == 2,
            "Natural parent expiry did not retain its descendant and CPU particles.");
    require(host->advance(4, 3) == Result::Ok &&
                countScope(*host, parentId, parentInstance, systemId) == 0 &&
                host->activeCount() == 2,
            "Parent CPU particles did not finish independently after emissions stopped.");
    const auto atTen = host->advance(10, 6);
    const auto finalActive = host->activeCount();
    require(atTen == Result::Ok && finalActive == 0 && host->rootFinished(),
            "Parent was not retired after its nested child completed.");
    require(host->cpuTopologySnapshot(target, systemId.data(), childNodes.data(), childNodes.size(), written) == Result::InvalidHandle,
            "Retired child scope remained readable.");
}

void verifyCaptureIsolation(const std::string& path)
{
    auto host = host::PlaybackHost{};
    const auto package = createHost(path, host);
    auto parentTemplates = std::vector<const SpawnablePackageTemplate *>{};
    for (const auto &t : package.templates)
    {
        if (!t.parentContainerId)
        {
            parentTemplates.push_back(&t);
        }
    }
    require(parentTemplates.size() == 2, "Expected two parent templates.");
    const auto firstParent = parentTemplates[0]->containerId, secondParent = parentTemplates[1]->containerId;
    const auto &firstChildTemplate = *std::find_if(package.templates.begin(), package.templates.end(),
                                                   [&](const auto &t) { return t.parentContainerId == firstParent; });
    const auto &secondChildTemplate = *std::find_if(package.templates.begin(), package.templates.end(),
                                                    [&](const auto &t) { return t.parentContainerId == secondParent; });
    const auto firstChild = firstChildTemplate.containerId, secondChild = secondChildTemplate.containerId;
    require(host->advance(0, 0) == Result::Ok,
            "Could not evaluate nested capture fixture at start.");
    auto children = std::array<GeneratorInstanceId, 2>{};
    auto parents = std::array<GeneratorInstanceId, 2>{};
    auto event = SpawnableHostEvent{};
    while (host->popEvent(event))
    {
        if (childSpawn(event, firstParent))
        {
            parents[0] = event.instanceId;
        }
        else if (childSpawn(event, secondParent))
        {
            parents[1] = event.instanceId;
        }
        else if (childSpawn(event, firstChild))
        {
            children[0] = event.instanceId;
        }
        else if (childSpawn(event, secondChild))
        {
            children[1] = event.instanceId;
        }
    }
    require(parents[0] && parents[1] && children[0] && children[1],
            "The two parent instances did not each spawn their own child.");
    const auto assertCaptures = [&](const SpawnablePackageTemplate &child, GeneratorInstanceId instance,
                                    const Id &parent, GeneratorInstanceId parentInstance)
    {
        require(child.capturedInputs && child.capturedInputs->size() == 5, "Expected five captures.");
        for (const auto &capture : *child.capturedInputs)
        {
            double actual[4]{}, expected[4]{};
            std::uint8_t width = 0, parentWidth = 0;
            require(host->childValue(child.containerId.data(), instance, capture.targetNodeId.data(), actual, width) ==
                            Result::Ok &&
                        host->childValue(parent.data(), parentInstance, capture.sourceNodeId.data(), expected,
                                         parentWidth) == Result::Ok &&
                        width == 1 && std::abs(actual[0] - expected[capture.sourceComponent]) < 1e-8,
                    "Capture did not resolve its immediate parent instance.");
        }
    };
    assertCaptures(firstChildTemplate, children[0], firstParent, parents[0]);
    assertCaptures(secondChildTemplate, children[1], secondParent, parents[1]);
    require(host->advance(1, 1) == Result::Ok,
            "Could not update Live captures from each parent instance.");
    auto liveFirst = std::array<double, 4>{};
    auto liveSecond = std::array<double, 4>{};
    auto widthFirst = std::uint8_t{};
    auto widthSecond = std::uint8_t{};
    const auto liveFirstId = firstChildTemplate.liveInputs->at(0).targetNodeId;
    const auto liveSecondId = secondChildTemplate.liveInputs->at(0).targetNodeId;
    const auto firstLiveResult =
        host->childValue(firstChild.data(), children[0], liveFirstId.data(),
                         liveFirst.data(), widthFirst);
    const auto secondLiveResult =
        host->childValue(secondChild.data(), children[1],
                         liveSecondId.data(), liveSecond.data(), widthSecond);
    require(firstLiveResult == Result::Ok && secondLiveResult == Result::Ok &&
                widthFirst == 1 && widthSecond == 1 &&
                liveFirst[0] == 1 && liveSecond[0] == 1,
            "Live inputs did not update to their immediate parents' time.");

    auto forcedScope = SpawnableScope{};
    forcedScope.kind = SpawnableScopeKind::Instance;
    std::copy(firstParent.begin(), firstParent.end(), forcedScope.containerId);
    forcedScope.instanceId = parents[0];
    require(host->forceTerminate(forcedScope) == Result::Ok &&
                host->activeCount() == 2,
            "Forcing one parent did not clear only its owned subtree.");
    auto forcedParent = false;
    auto forcedChild = false;
    while (host->popEvent(event))
    {
        require(event.kind == SpawnableHostEventKind::ForceTerminated,
                "Forced subtree cleanup emitted a natural lifecycle event.");
        forcedParent = forcedParent ||
                       (event.instanceId == parents[0] &&
                        std::memcmp(event.containerId, firstParent.data(), 16) ==
                            0);
        forcedChild = forcedChild ||
                      (event.instanceId == children[0] &&
                       std::memcmp(event.containerId, firstChild.data(), 16) ==
                           0);
    }
    const auto forcedChildValue =
        host->childValue(firstChild.data(), children[0], liveFirstId.data(),
                         liveFirst.data(), widthFirst);
    const auto siblingChildValue =
        host->childValue(secondChild.data(), children[1], liveSecondId.data(),
                         liveSecond.data(), widthSecond);
    require(forcedParent && forcedChild &&
                forcedChildValue == Result::InvalidHandle &&
                siblingChildValue == Result::Ok,
            "Subtree force leaked retired scopes or affected the sibling parent.");
}

void verifySameParentTemplateCapture(const std::string& path)
{
    auto host = host::PlaybackHost{};
    (void)createHost(path, host);
    const auto parentId = parseId("30000000-0000-4000-8000-000000000004");
    const auto childId = parseId("30000000-0000-4000-8000-000000000007");
    const auto childValueId = parseId("30000000-0000-4000-8000-000000000009");
    require(host->advance(0, 0) == Result::Ok,
            "Could not evaluate repeated same-template spawn fixture.");
    auto parentSpawns = 0u;
    auto childInstances = std::array<GeneratorInstanceId, 2>{};
    auto childCount = 0u;
    auto event = SpawnableHostEvent{};
    while (host->popEvent(event))
    {
        if (childSpawn(event, parentId))
        {
            ++parentSpawns;
        }
        else if (childSpawn(event, childId) && childCount < childInstances.size())
        {
            childInstances[childCount++] = event.instanceId;
        }
    }
    require(parentSpawns == 2 && childCount == 2 &&
                childInstances[0] != childInstances[1],
            "Repeated same-template spawns did not create separate dynamic child scopes.");
    for (auto index = 0u; index < childInstances.size(); ++index)
    {
        auto value = std::array<double, 4>{};
        auto width = std::uint8_t{};
        require(host->childValue(childId.data(), childInstances[index],
                                 childValueId.data(), value.data(), width) ==
                    Result::Ok &&
                    width == 1 && value[0] == static_cast<double>(index + 1),
                "Repeated same-parent spawns did not preserve their individual captures.");
    }
}

void verifyNestedCpuOnlyRetention(const std::string& path)
{
    auto host = host::PlaybackHost{};
    (void)createHost(path, host);
    const auto parentId = parseId("40000000-0000-4000-8000-000000000002");
    const auto childId = parseId("40000000-0000-4000-8000-000000000005");
    const auto systemId = parseId("40000000-0000-4000-8000-000000000008");
    require(host->advance(0, 0) == Result::Ok,
            "Could not evaluate nested CPU-only retention fixture.");
    auto parentInstance = GeneratorInstanceId{};
    auto childInstance = GeneratorInstanceId{};
    auto event = SpawnableHostEvent{};
    while (host->popEvent(event))
    {
        if (childSpawn(event, parentId))
        {
            parentInstance = event.instanceId;
        }
        else if (childSpawn(event, childId))
        {
            childInstance = event.instanceId;
        }
    }
    const auto initialCpuCount =
        childInstance ? countScope(*host, childId, childInstance, systemId) : 0;
    require(parentInstance && childInstance && initialCpuCount == 3,
            "Nested CPU system did not emit its finite burst.");
    auto previous = 0.0;
    for (auto tick = 1u; tick <= 39; ++tick)
    {
        const auto now = tick / 10.0;
        require(host->advance(now, now - previous) == Result::Ok,
                "Could not advance the nested CPU render lifetime.");
        previous = now;
        require(host->activeCount() == 2 &&
                    countScope(*host, childId, childInstance, systemId) == 3,
                "A scope or its particles retired before 4s.");
        while (host->popEvent(event))
        {
            require(event.kind != SpawnableHostEventKind::Destroy &&
                        event.kind != SpawnableHostEventKind::Stop,
                    "A retirement notice invalidated a scope with live CPU particles.");
        }
    }
    require(host->advance(4.1, 4.1 - previous) == Result::Ok &&
                host->activeCount() == 0 && host->rootFinished(),
            "CPU-only subtree did not retire after its last particle expired.");
    auto expected = std::array<SpawnableHostEventKind, 4>{
        SpawnableHostEventKind::Destroy, SpawnableHostEventKind::Stop,
        SpawnableHostEventKind::Destroy, SpawnableHostEventKind::Stop};
    for (auto index = 0u; index < expected.size(); ++index)
    {
        const auto& container = index < 2 ? childId : parentId;
        require(host->popEvent(event) && event.kind == expected[index] &&
                    std::memcmp(event.containerId, container.data(), 16) == 0 &&
                    event.instanceId == (index < 2 ? childInstance : parentInstance) &&
                    event.time >= 4,
                "The child and parent did not retire in order after the CPU drain.");
    }
    require(!host->popEvent(event), "Duplicate CPU subtree retirement notice.");
}

void verifyTerminalCpuEvents(const std::string& path)
{
    auto host = host::PlaybackHost{};
    (void)createHost(path, host);
    const auto child = parseId("40000000-0000-4000-8000-000000000005");
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::copy(child.begin(), child.end(), scope.containerId);
    require(host->advance(0, 0) == Result::Ok, "Could not start CPU event fixture.");
    auto lifecycle = SpawnableHostEvent{};
    while (host->popEvent(lifecycle))
    {
        if (childSpawn(lifecycle, child))
        {
            scope.instanceId = lifecycle.instanceId;
        }
    }
    require(scope.instanceId && host->hasCpuParticleEvents(),
            "Aggregate predicate did not report a live child queue.");
    require(host->advance(1, 1) == Result::Ok &&
                host->advance(2, 1) == Result::Ok &&
                host->advance(3, 1) == Result::Ok &&
                host->advance(4, 1) == Result::Ok && host->rootFinished(),
            "CPU event fixture did not finish naturally.");
    auto event = CpuParticleEvent{};
    require(!host->popCpuParticleEvent(event) && host->hasCpuParticleEvents(),
            "An empty root pop hid a retired child queue.");
    auto events = 0u;
    while (host->popCpuParticleEvent(scope, event))
    {
        ++events;
    }
    require(events == 12 && !host->hasCpuParticleEvents(),
            "Aggregate predicate did not track the terminal drain.");
}
} // namespace liberafx::nested_spawnable_tests

auto main(int argc, char** argv) -> int
{
    using namespace liberafx::nested_spawnable_tests;
    try
    {
        require(argc == 5 || argc == 6,
                "Usage: liberafx_nested_spawnable_tests <retention.lfxp> <capture.lfxp> <same-parent.lfxp> <cpu-retention.lfxp> [cpu-events.lfxp]");
        verifyHostTopologyJournal(argv[1], true);
        verifyHostTopologyJournal(argv[1], false);
        for (auto cycle = 0; cycle < 4; ++cycle)
        {
            std::cout << "Nested fixture cycle " << cycle << std::endl;
            prepared = cycle != 0;
            verifyCpuRetention(argv[1]);
            verifyCaptureIsolation(argv[2]);
            verifySameParentTemplateCapture(argv[3]);
            verifyNestedCpuOnlyRetention(argv[4]);
            if (argc == 6)
            {
                verifyTerminalCpuEvents(argv[5]);
            }
            for (const auto &entry : pools)
            {
                require(entry.second->stats().active == 0 && entry.second->stats().available == 2,
                        "Nested reuse quarantined or leaked a prepared slot.");
            }
        }
        std::cout << "Nested Spawnable ownership and CPU retention fixtures passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
