#include "liberafx/LbSpawnableHost.h"
#include "../Core/LbCpuRibbonPlaybackInternal.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Id = std::array<std::uint8_t, 16>;

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

auto read(const std::string& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    require(file.good(), "Missing compiler-produced Fireworks fixture.");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

auto readIds(const std::string& path) -> std::array<Id, 11>
{
    const auto bytes = read(path);
    require(bytes.size() == 8 + 11 * 16 && std::memcmp(bytes.data(), "LFXF", 4) == 0 &&
        bytes[4] == 1 && bytes[5] == 0 && bytes[6] == 0 && bytes[7] == 0,
        "Invalid Fireworks identity fixture.");
    auto ids = std::array<Id, 11>{};
    for (auto index = std::size_t{}; index < ids.size(); ++index)
        std::memcpy(ids[index].data(), bytes.data() + 8 + index * 16, 16);
    return ids;
}

auto nextEvent(liberafx::SpawnableHost& host) -> liberafx::SpawnableHostEvent
{
    auto event = liberafx::SpawnableHostEvent{};
    require(host.popEvent(event), "Expected SpawnableHost event is missing.");
    return event;
}

void requireValue(liberafx::SpawnableHost& host, const Id& container, std::uint64_t instance,
                  const Id& node, const std::array<double, 3>& expected)
{
    auto actual = std::array<double, 4>{};
    auto width = std::uint8_t{};
    require(host.childValue(container.data(), instance, node.data(), actual.data(), width) ==
            liberafx::Result::Ok && width == expected.size(),
        "Could not read the expected compiler-produced child value.");
    for (auto lane = std::size_t{}; lane < expected.size(); ++lane)
        require(std::abs(actual[lane] - expected[lane]) < 1e-8,
            "Compiler-produced child value does not match expected lifecycle output.");
}

auto createHost(const std::vector<std::uint8_t>& bytes, const liberafx::SpawnableHostOptions& options,
                std::unique_ptr<liberafx::SpawnableHost>& host) -> void
{
    auto package = liberafx::SpawnablePackage{};
    require(liberafx::loadSpawnablePackage(bytes.data(), bytes.size(), package) == liberafx::Result::Ok,
        "Could not decode compiler-produced LFXP.");
    const auto result = liberafx::SpawnableHost::create(std::move(package), options, host);
    if (result != liberafx::Result::Ok)
        throw std::runtime_error("Could not create SpawnableHost from compiler-produced LFXP: " +
            std::to_string(static_cast<unsigned>(result)));
}

auto emissionEnd(const liberafx::SpawnableHost& host, const Id* container, liberafx::GeneratorInstanceId instance,
    double& endTime) -> liberafx::Result
{
    auto scope = liberafx::SpawnableScope{};
    if (container) {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        std::memcpy(scope.containerId, container->data(), 16);
        scope.instanceId = instance;
    }
    return host.scopeEmissionEnd(scope, endTime);
}

void verifyNaturalLifecycle(const std::vector<std::uint8_t>& bytes, const std::array<Id, 11>& ids)
{
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    createHost(bytes, {}, host);
    require(host->advance(0, 0) == liberafx::Result::Ok && host->activeCount() == 1,
        "Root OnStart must spawn one Launch instance.");
    const auto launchSpawn = nextEvent(*host);
    require(launchSpawn.kind == liberafx::SpawnableHostEventKind::Spawn &&
        std::memcmp(launchSpawn.containerId, ids[1].data(), 16) == 0 && launchSpawn.time == 0,
        "Root OnStart did not produce the expected Launch event.");

    require(host->advance(1, 1) == liberafx::Result::Ok,
        "SpawnableHost failed to advance the compiler-produced Launch.");
    requireValue(*host, ids[1], launchSpawn.instanceId, ids[5], {0, 0, 140});
    auto endTime = 0.0;
    require(emissionEnd(*host, nullptr, 0, endTime) == liberafx::Result::Ok && std::isinf(endTime) && endTime > 0,
        "A running root must report an open emission window.");
    require(emissionEnd(*host, &ids[1], launchSpawn.instanceId, endTime) == liberafx::Result::Ok && endTime == 2,
        "A child emission window must close at start + Life Time.");

    require(host->advance(2, 1) == liberafx::Result::Ok && host->activeCount() == 1,
        "Launch expiry must route one sibling Burst at its exact deadline.");
    const auto destroy = nextEvent(*host);
    const auto stopped = nextEvent(*host);
    const auto burstSpawn = nextEvent(*host);
    require(destroy.kind == liberafx::SpawnableHostEventKind::Destroy &&
        std::memcmp(destroy.containerId, ids[1].data(), 16) == 0 && destroy.time == 2 &&
        destroy.instanceId == launchSpawn.instanceId &&
        stopped.kind == liberafx::SpawnableHostEventKind::Stop &&
        std::memcmp(stopped.containerId, ids[1].data(), 16) == 0 && stopped.time == 2 &&
        stopped.instanceId == launchSpawn.instanceId &&
        burstSpawn.kind == liberafx::SpawnableHostEventKind::Spawn &&
        std::memcmp(burstSpawn.containerId, ids[6].data(), 16) == 0 && burstSpawn.time == 2,
        "Launch Destroy, Stop and Burst Spawn events are not ordered or timed correctly.");
    requireValue(*host, ids[6], burstSpawn.instanceId, ids[9], {0, 0, 260});
    requireValue(*host, ids[6], burstSpawn.instanceId, ids[10], {0, 0, 260});
    require(emissionEnd(*host, &ids[1], launchSpawn.instanceId, endTime) == liberafx::Result::InvalidHandle,
        "A released child must not keep a readable emission window.");
    require(emissionEnd(*host, &ids[6], burstSpawn.instanceId, endTime) == liberafx::Result::Ok && endTime == 3.5,
        "A sibling child emission window must use its own spawn time and Life Time.");

    require(host->advance(3.5, 1.5) == liberafx::Result::Ok &&
        host->activeCount() == 0 && host->rootFinished(),
        "SpawnableHost must naturally finish after the final child Destroy.");
    require(emissionEnd(*host, nullptr, 0, endTime) == liberafx::Result::Ok && std::isfinite(endTime) && endTime <= 3.5,
        "A naturally finished root must report a closed emission window.");
    const auto burstDestroy = nextEvent(*host);
    const auto burstStop = nextEvent(*host);
    require(burstDestroy.kind == liberafx::SpawnableHostEventKind::Destroy &&
        std::memcmp(burstDestroy.containerId, ids[6].data(), 16) == 0 &&
        burstDestroy.time == 3.5 && burstDestroy.instanceId == burstSpawn.instanceId,
        "Burst did not emit exactly one Destroy at its life deadline.");
    require(burstStop.kind == liberafx::SpawnableHostEventKind::Stop &&
        std::memcmp(burstStop.containerId, ids[6].data(), 16) == 0 &&
        burstStop.time == 3.5 && burstStop.instanceId == burstSpawn.instanceId,
        "Burst did not emit the matching cleanup event.");
    auto unexpected = liberafx::SpawnableHostEvent{};
    require(!host->popEvent(unexpected), "SpawnableHost emitted an unexpected lifecycle event.");
}

void verifyManualStop(const std::vector<std::uint8_t>& bytes)
{
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    createHost(bytes, {}, host);
    require(host->advance(0, 0) == liberafx::Result::Ok, "Could not start manual-stop fixture.");
    const auto spawn = nextEvent(*host);
    require(spawn.kind == liberafx::SpawnableHostEventKind::Spawn,
        "Manual-stop fixture did not spawn its child.");
    require(host->stop() == liberafx::Result::Ok && host->activeCount() == 0,
        "Manual Stop did not release active child instances.");
    auto endTime = 0.0;
    require(host->scopeEmissionEnd(liberafx::SpawnableScope{}, endTime) == liberafx::Result::Ok &&
        std::isfinite(endTime) && endTime <= 0,
        "Manual Stop must close the root emission window at the stop time.");
    auto event = liberafx::SpawnableHostEvent{};
    auto foundDestroy = false;
    while (host->popEvent(event))
        foundDestroy = foundDestroy || event.kind == liberafx::SpawnableHostEventKind::Destroy;
    require(!foundDestroy, "Manual Stop must not publish natural Destroy events.");
}

void verifyDynamicKeepAlive(const std::vector<std::uint8_t>& bytes, const std::array<Id, 11>& ids)
{
    auto package = liberafx::SpawnablePackage{};
    require(liberafx::loadSpawnablePackage(bytes.data(), bytes.size(), package) == liberafx::Result::Ok,
        "Could not decode keep-alive fixture.");
    package.dynamicEmissionKeepAlive = true;
    auto root = std::unique_ptr<liberafx::SpawnableHost>{};
    require(liberafx::SpawnableHost::create(package, {}, root) == liberafx::Result::Ok,
        "Could not create root keep-alive host.");
    require(root->advance(0, 0) == liberafx::Result::Ok &&
        root->advance(3.5, 3.5) == liberafx::Result::Ok && !root->rootFinished(),
        "Root dynamic emission must remain alive when no particles are currently emitted.");
    auto endTime = 0.0;
    require(root->scopeEmissionEnd(liberafx::SpawnableScope{}, endTime) == liberafx::Result::Ok && std::isinf(endTime),
        "A kept-alive root must keep its emission window open.");
    require(root->requestNaturalEnd() == liberafx::Result::Ok && root->rootFinished(),
        "Explicit natural end must override root dynamic keep-alive.");
    require(root->scopeEmissionEnd(liberafx::SpawnableScope{}, endTime) == liberafx::Result::Ok && endTime == 3.5,
        "Natural end must close root emission at the request time.");

    package.dynamicEmissionKeepAlive = false;
    auto found = false;
    for (auto& entry : package.templates)
        if (entry.containerId == ids[1]) { entry.dynamicEmissionKeepAlive = true; found = true; }
    require(found, "Could not find dynamic child fixture.");
    auto child = std::unique_ptr<liberafx::SpawnableHost>{};
    require(liberafx::SpawnableHost::create(package, {}, child) == liberafx::Result::Ok &&
        child->advance(0, 0) == liberafx::Result::Ok && child->activeCount() == 1,
        "Could not start dynamic child.");
    auto unknown = Id{};
    unknown.fill(0xff);
    require(child->dispatchSignal(unknown.data()) == liberafx::Result::NodeNotFound,
        "A live dynamic child must keep the root running rather than draining.");
}

void verifyCustomNodes(const std::vector<std::uint8_t>& bytes, const Id& container)
{
    using liberafx::Result;
    auto package = liberafx::SpawnablePackage{};
    require(liberafx::loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok,
        "Could not decode the custom-node package.");
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    require(liberafx::SpawnableHost::create(package, {}, host) == Result::UnknownCustomNode && !host,
        "An unregistered custom node must fail to load.");
    {
        auto descriptor = liberafx::CustomNodeDescriptor{};
        constexpr auto typeId = Id{0xc3, 0xde, 0x33, 0x77, 0x59, 0xae, 0x4a, 0x2d,
            0x89, 0x91, 0x7f, 0x38, 0xe5, 0xd8, 0x21, 0x11};
        std::memcpy(descriptor.typeId, typeId.data(), typeId.size());
        descriptor.abiVersion = 1;
        descriptor.execution = liberafx::CustomExecution::Parameter;
        descriptor.inputCount = 2;
        descriptor.inputWidths[0] = 1;
        descriptor.inputWidths[1] = 1;
        descriptor.outputWidth = 1;
        descriptor.function = [](liberafx::CustomNodeInvocation& invocation) noexcept {
            invocation.outputs[0] = invocation.inputs[0] * invocation.inputs[4] + 41;
            return Result::Ok;
        };
        require(liberafx::SpawnableHost::create(std::move(package), {}, &descriptor, 1, host) == Result::Ok,
            "The same custom descriptor must bind in both root and child programs.");
        descriptor.function = nullptr;
    }
    require(host->advance(0, 0) == Result::Ok && host->activeCount() == 1,
        "The custom-node fixture must spawn its child.");
    const auto spawn = nextEvent(*host);
    auto value = std::array<double, 4>{};
    auto width = std::uint8_t{};
    constexpr auto root = Id{0xa1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    constexpr auto child = Id{0xa2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2};
    const auto rootResult = host->rootValue(root.data(), value.data(), width);
    require(rootResult == Result::Ok && width == 1 && std::abs(value[0] - 42) < 1e-5,
        ("Root custom output: status " + std::to_string(static_cast<int>(rootResult)) +
         ", width " + std::to_string(width) + ", value " + std::to_string(value[0])).c_str());
    require(host->childValue(container.data(), spawn.instanceId, child.data(), value.data(), width) ==
        Result::Ok && width == 1 && std::abs(value[0] - 42) < 1e-5,
        "The child did not execute its registered custom node.");
}

void verifyEventBackpressure(const std::vector<std::uint8_t>& bytes, const std::array<Id, 11>& ids)
{
    auto options = liberafx::SpawnableHostOptions{};
    options.eventCapacity = 1;
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    createHost(bytes, options, host);
    require(host->advance(0, 0) == liberafx::Result::Ok,
        "Could not start event backpressure fixture.");
    auto result = host->advance(2, 0);
    require(result == liberafx::Result::QueueRejected,
        "A full host event queue must reject, not silently lose, lifecycle events.");
    auto events = std::vector<liberafx::SpawnableHostEvent>{};
    auto event = liberafx::SpawnableHostEvent{};
    while (host->popEvent(event)) events.push_back(event);
    for (auto attempt = 0u; attempt < 8 && result == liberafx::Result::QueueRejected; ++attempt) {
        result = host->advance(2, 0);
        while (host->popEvent(event)) events.push_back(event);
    }
    require(result == liberafx::Result::Ok && events.size() == 4 &&
        events[0].kind == liberafx::SpawnableHostEventKind::Spawn &&
        events[1].kind == liberafx::SpawnableHostEventKind::Destroy &&
        events[2].kind == liberafx::SpawnableHostEventKind::Stop &&
        events[3].kind == liberafx::SpawnableHostEventKind::Spawn &&
        std::memcmp(events[3].containerId, ids[6].data(), 16) == 0 &&
        host->activeCount() == 1,
        "Draining and retrying a backpressured lifecycle must resume without replay or event loss.");
}

void verifyRibbonPlaybackBackpressure(const std::vector<std::uint8_t>& bytes)
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.eventCapacity = 1;
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 64;
    auto raw = std::unique_ptr<SpawnableHost>{};
    createHost(bytes, options, raw);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{64, 64, 64, 8, 64, 128, 64, 256, 768};
    require(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 128, playback) == Result::Ok &&
                playback->advance(0, 0) == Result::Ok &&
                playback->advance(2, 0) == Result::QueueRejected,
            "Playback did not expose host event backpressure.");
    require(playback->diagnostic().terminal &&
                playback->advance(2, 0) == Result::QueueRejected &&
                playback->synchronize() == Result::QueueRejected,
            "Playback must fail closed when a frame has no resumable checkpoint.");
    const auto teardown = playback->shutdown();
    require(playback->diagnostic().shutdownAttempted &&
                playback->diagnostic().lastShutdownResult == teardown,
            "Playback must retain its teardown result.");
}
}

auto main(int argc, char** argv) -> int
{
    try {
        require(argc == 2, "Usage: liberafx_spawnable_host_tests <isolated compiler-produced fixture folder>");
        const auto folder = std::string(argv[1]) + "/";
        const auto package = read(folder + "Fireworks.lfxp");
        const auto ids = readIds(folder + "Fireworks.native-fixture");
        verifyNaturalLifecycle(package, ids);
        verifyManualStop(package);
        verifyDynamicKeepAlive(package, ids);
        verifyEventBackpressure(package, ids);
        verifyRibbonPlaybackBackpressure(package);
        verifyCustomNodes(read(folder + "CustomSpawnable.lfxp"), ids[1]);
        std::cout << "Compiler-produced LFXP SpawnableHost lifecycle checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
