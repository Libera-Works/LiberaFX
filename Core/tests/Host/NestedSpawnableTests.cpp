#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "../../Source/Topology/LbCpuTopologyEvents.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbPreparedPlayback.h"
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
                package.packageVersion == formatVersions::kLbSpawnablePackage,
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
    auto parentOwner = ~GeneratorInstanceId{};
    auto childOwner = GeneratorInstanceId{};
    auto childCount = 0u;
    auto event = SpawnableHostEvent{};
    while (host->popEvent(event))
    {
        if (childSpawn(event, parentId))
        {
            parentInstance = event.instanceId;
            parentOwner = event.parentInstanceId;
        }
        if (childSpawn(event, childId))
        {
            ++childCount;
            childOwner = event.parentInstanceId;
        }
    }
    require(parentInstance != 0 && childCount == 1,
            "Parent OnStart did not spawn its dynamically owned child.");
    // Local Field: a spawn names the instance that spawned it (0 = the effect root).
    require(parentOwner == 0 && childOwner == parentInstance,
            "Spawn events must carry the spawning parent instance.");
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
    // The template's system counts its emission on a node of the template graph (Emission lowering), which the
    // root graph lacks: the root copy drops that source and emits the fixture's burst of three directly (first
    // system: version, count, id, capacity, seed, queue, rate, burst, warmup, then the emission source id).
    constexpr auto kLbBurstOffset = std::size_t{8 + 16 + 4 + 4 + 4 + 8};
    constexpr auto kLbEmissionSourceOffset = kLbBurstOffset + 4 + 8;
    require(duplicatePackage.cpuPrograms.size() > kLbEmissionSourceOffset + 16, "Parent CPU system is truncated.");
    const auto burst = std::uint32_t{3};
    std::memcpy(duplicatePackage.cpuPrograms.data() + kLbBurstOffset, &burst, sizeof(burst));
    std::fill_n(duplicatePackage.cpuPrograms.begin() + kLbEmissionSourceOffset, 16, std::uint8_t{});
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
