#include "ProgramFixture.h"
#include "liberafx/LbSpawnableHost.h"
#include "liberafx/LbSpawnableHostPool.h"
#include "liberafx/LbCpuTopologyEvents.h"
#include "liberafx/host/LbPackagePreviewContract.h"
#include "liberafx/LbBuiltinSignals.h"
#include "liberafx/LbEffectLifecycle.h"
#include "liberafx/LbEffectWorld.h"
#include "liberafx/LbPhasePrimitives.h"
#include "../Core/LbCpuRibbonPlaybackInternal.h"
#include "../Core/LbCpuRibbonCpuConsumerInternal.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <utility>
#include <vector>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

namespace {
using liberafx::Result;
using Id = std::array<std::uint8_t, 16>;

auto id(std::uint8_t value) -> Id { auto result = Id{}; result[15] = value; return result; }
void write32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value)
{
    for (auto index = 0u; index < 4; ++index)
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (index * 8));
}
auto binary(std::size_t count) -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(16 + count * 256);
    std::memcpy(bytes.data(), "LFXB", 4);
    bytes[4] = 3; bytes[6] = 1; bytes[13] = 1;
    write32(bytes, 8, static_cast<std::uint32_t>(count));
    return bytes;
}
void constant(std::vector<std::uint8_t>& bytes, std::size_t index, const Id& node, double value)
{
    auto offset = 16 + index * 256;
    std::memcpy(bytes.data() + offset, node.data(), 16);
    bytes[offset + 16] = 1; bytes[offset + 17] = 1;
    write32(bytes, offset + 24, UINT32_MAX);
    write32(bytes, offset + 28, UINT32_MAX);
    std::memcpy(bytes.data() + offset + 32, &value, sizeof(value));
}
void signal(std::vector<std::uint8_t>& bytes, std::size_t index, const Id& node, const Id& type)
{
    auto offset = 16 + index * 256;
    std::memcpy(bytes.data() + offset, node.data(), 16);
    bytes[offset + 16] = 41; bytes[offset + 19] = 1;
    std::memcpy(bytes.data() + offset + 24, type.data(), 16);
    write32(bytes, offset + 40, 1);
    for (auto input = 0u; input < 4; ++input) {
        write32(bytes, offset + 48 + input * 8, UINT32_MAX);
        write32(bytes, offset + 208 + input * 4, UINT32_MAX);
    }
}
auto childBinary() -> std::vector<std::uint8_t>
{
    auto bytes = binary(2);
    constant(bytes, 0, id(1), 2);
    signal(bytes, 1, id(2), liberafx::signalPassthroughTypeId);
    return bytes;
}
auto package(bool delayedRoute = false) -> liberafx::SpawnablePackage
{
    auto result = liberafx::SpawnablePackage{};
    result.packageVersion = 11;
    result.autoDestroyWhenIdle = false;
    result.parentBytecode = binary(delayedRoute ? 2 : 1);
    signal(result.parentBytecode, 0, id(42), id(77));
    if (delayedRoute) constant(result.parentBytecode, 1, id(5), 10);
    result.onStartNodeId = id(42);
    auto child = liberafx::SpawnablePackageTemplate{};
    child.containerId = id(42);
    child.signalTypeId = id(77);
    child.bytecode = childBinary();
    auto lifecycle = liberafx::SpawnablePackageLifecycle{};
    lifecycle.lifeNodeId = id(1);
    child.lifecycle = lifecycle;
    auto output = liberafx::SpawnablePackageSignalPort{};
    output.portId = "request-observed";
    output.templateNodeId = id(2);
    child.signalOutputs = std::vector<liberafx::SpawnablePackageSignalPort>{output};
    child.bytecode = runtime_test_fixture::promoteSimpleProgram(child.bytecode);
    result.templates.push_back(std::move(child));
    if (delayedRoute) {
        auto route = liberafx::SpawnablePackageDestroyRoute{};
        route.sourceContainerId = id(42);
        route.targetContainerId = id(42);
        route.delayNodeId = id(5);
        result.destroyRoutes.push_back(route);
    }
    result.parentBytecode = runtime_test_fixture::promoteSimpleProgram(result.parentBytecode);
    return result;
}

auto cpuParticlePayload() -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>{};
    auto append32 = [&](std::uint32_t value) {
        const auto offset = bytes.size();
        bytes.resize(offset + 4);
        write32(bytes, offset, value);
    };
    auto appendNumber = [&](double value) {
        auto bits = std::uint64_t{};
        std::memcpy(&bits, &value, sizeof(bits));
        for (auto index = 0u; index < 8; ++index)
        {
            bytes.push_back(static_cast<std::uint8_t>(bits >> (index * 8)));
        }
    };
    append32(2);
    append32(1);
    bytes.resize(24, 0);
    bytes[8] = 1;
    append32(4);
    append32(1234);
    append32(32);
    appendNumber(0);
    append32(1);
    appendNumber(0);
    bytes.resize(bytes.size() + 16, 0);
    append32(0);
    append32(0);
    for (auto stage = 0u; stage < 2; ++stage)
    {
        bytes.resize(bytes.size() + 16, 0);
        auto program = runtime_test_fixture::promoteSimpleProgram(binary(0));
        append32(static_cast<std::uint32_t>(program.size()));
        bytes.insert(bytes.end(), program.begin(), program.end());
        append32(0);
    }
    append32(0);
    return bytes;
}

auto topologyChildPackage(bool delayedRoute = false) -> liberafx::SpawnablePackage
{
    // Construct the current package model directly; this is a synthetic
    // fixture and does not exercise the compiler or binary package reader.
    auto result = package(delayedRoute);
    result.packageVersion = 13;
    result.templates[0].cpuPrograms = cpuParticlePayload();
    return result;
}

void privatePlaybackRejectsUnservicedRetirement()
{
    using namespace liberafx;
    auto data = topologyChildPackage();
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(data), options, raw) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    // The short-lived scope is only discovered at the barrier. A zero event
    // capacity must fail before its journal is drained and quarantine events.
    const auto limits = topology::CpuRibbonLimits{0, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 8, playback) == Result::Ok);
    assert(playback->advance(3, 3) == Result::InsufficientWork && playback->diagnostic().terminal);
    auto spawn = SpawnableHostEvent{};
    auto available = true;
    assert(playback->popEvent(spawn, available) == Result::InsufficientWork && !available &&
        !host->popEvent(spawn) && playback->shutdown() == Result::Ok &&
        playback->popEvent(spawn, available) == Result::InsufficientWork && !available &&
        !host->popEvent(spawn));
}

void privatePlaybackMaintainsRootAtFinish()
{
    using namespace liberafx;
    auto data = package();
    data.packageVersion = 13;
    data.autoDestroyWhenIdle = true;
    data.cpuPrograms = cpuParticlePayload();
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(data), options, raw) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 8, playback) == Result::Ok &&
        playback->advance(3, 3) == Result::Ok && !playback->diagnostic().terminal &&
        host->rootFinished());
    assert(playback->shutdown() == Result::Ok);
}

void privatePlaybackRejectsExternalCallbacks()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, raw) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto root = SpawnableDebugTarget{};
    assert(host->debugTarget({}, root) == Result::Ok);
    auto calls = std::size_t{};
    auto hook = [](void* context, const DebugNodeVisit&) noexcept -> Result {
        ++*static_cast<std::size_t*>(context);
        return Result::Ok;
    };
    assert(host->setDebugHooks(root, {&calls, hook}) == Result::Ok);
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 8, playback) == Result::Ok &&
        playback->advance(0, 0) == Result::UnsupportedBinary && calls == 0 &&
        playback->diagnostic().terminal && host->timeSnapshot().effectTime == 0);
    auto event = SpawnableHostEvent{};
    assert(!host->popEvent(event) && playback->shutdown() == Result::Ok && calls == 0);

    auto callbackCalls = std::size_t{};
    auto descriptor = CustomNodeDescriptor{};
    std::memcpy(descriptor.typeId, id(99).data(), 16);
    descriptor.abiVersion = 1;
    descriptor.execution = CustomExecution::Parameter;
    descriptor.outputWidth = 1;
    descriptor.context = &callbackCalls;
    descriptor.function = [](CustomNodeInvocation& invocation) noexcept -> Result {
        ++*static_cast<std::size_t*>(invocation.context);
        return Result::Ok;
    };
    auto customRaw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, &descriptor, 1, customRaw) == Result::Ok);
    auto customHost = std::shared_ptr<SpawnableHost>{std::move(customRaw)};
    auto customPlayback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    assert(topology::CpuRibbonPlayback::createForHost(customHost, 7, limits, 8, customPlayback) == Result::Ok &&
        customPlayback->advance(0, 0) == Result::UnsupportedBinary && callbackCalls == 0 &&
        customPlayback->shutdown() == Result::Ok && callbackCalls == 0);
}

void privatePlaybackRejectsWrongThread()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, raw) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 8, playback) == Result::Ok);
    auto advanceStatus = Result::Ok;
    auto synchronizeStatus = Result::Ok;
    auto shutdownStatus = Result::Ok;
    auto diagnosticStatus = Result::Ok;
    auto worker = std::thread([&] {
        advanceStatus = playback->advance(0, 0);
        synchronizeStatus = playback->synchronize();
        shutdownStatus = playback->shutdown();
        diagnosticStatus = playback->diagnostic().lastFailure;
    });
    worker.join();
    assert(advanceStatus == Result::Busy && synchronizeStatus == Result::Busy &&
        shutdownStatus == Result::Busy && diagnosticStatus == Result::Busy &&
        !playback->diagnostic().terminal && playback->advance(0, 0) == Result::Ok);
    auto event = SpawnableHostEvent{};
    auto available = false;
    assert(playback->popEvent(event, available) == Result::Ok && available &&
        event.kind == SpawnableHostEventKind::Spawn && playback->shutdown() == Result::Ok);
}

void playbackGatesEventsUntilReconciled()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, raw) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 0, playback) == Result::Ok);
    // The operation has already emitted Spawn, but the new child stream
    // cannot be reconciled until stream storage is grown.
    assert(playback->advance(0, 0) == Result::InsufficientWork);
    auto event = SpawnableHostEvent{};
    auto gameEvent = NamedIoEvent{};
    auto available = true;
    auto callbackRan = false;
    auto operation = [](void* context, SpawnableHost&) -> Result {
        *static_cast<bool*>(context) = true;
        return Result::Ok;
    };
    assert(playback->advance(0, 0) == Result::NotReady &&
        playback->transact(operation, &callbackRan) == Result::NotReady && !callbackRan &&
        playback->stop() == Result::NotReady &&
        playback->forceTerminate({}) == Result::NotReady);
    assert(playback->popEvent(event, available) == Result::NotReady && !available);
    available = true;
    assert(playback->popGameIoEvent(gameEvent, available) == Result::NotReady && !available);
    assert(playback->growStreams(2) == Result::Ok &&
        playback->advance(0, 0) == Result::NotReady &&
        playback->synchronize() == Result::Ok);
    auto streams = std::array<SpawnableCpuTopologyStream, 2>{};
    auto written = std::size_t{};
    auto required = std::size_t{};
    auto liveParticles = std::size_t{};
    assert(playback->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 1 && required == 1 &&
        host->cpuParticleCount(streams[0].target.scope, streams[0].systemId, liveParticles) == Result::Ok &&
        liveParticles == 1 && host->timeSnapshot().effectTime == 0);
    assert(playback->popEvent(event, available) == Result::Ok && available &&
        event.kind == SpawnableHostEventKind::Spawn && event.time == 0);
    assert(playback->shutdown() == Result::Ok);
}

void playbackRejectsArbitraryTransaction()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, raw) == Result::Ok &&
        raw->advance(0, 0) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 1, playback) == Result::Ok &&
        playback->synchronize() == Result::Ok);
    auto calls = std::size_t{};
    auto operation = [](void* context, SpawnableHost& value) -> Result {
        ++*static_cast<std::size_t*>(context);
        return value.dispatchSignal(id(42).data());
    };
    assert(playback->transact(operation, &calls) == Result::NotReady &&
        playback->transact(operation, &calls) == Result::NotReady && calls == 0 &&
        !playback->diagnostic().terminal && playback->synchronize() == Result::Ok);
    auto event = SpawnableHostEvent{};
    auto available = false;
    assert(playback->popEvent(event, available) == Result::Ok && available &&
        event.kind == SpawnableHostEventKind::Spawn);
    assert(playback->popEvent(event, available) == Result::Ok && !available &&
        playback->shutdown() == Result::Ok);
}

void queueBackpressureIsNotTopologyMaintenance()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.eventCapacity = 1;
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto data = package();
    data.packageVersion = 13;
    data.cpuPrograms = cpuParticlePayload();
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(data), options, raw) == Result::Ok &&
        raw->advance(0, 0) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto streams = std::array<SpawnableCpuTopologyStream, 4>{};
    auto written = std::size_t{};
    auto required = std::size_t{};
    assert(host->cpuTopologyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 1 && required == 1);
    auto coordinator = CpuTopologyCoordinator{};
    assert(host->claimCpuTopologyCoordinator(streams[0].target, streams[0].systemId, coordinator) == Result::Ok);
    // The Spawn stays in the queue. At child expiry the full queue rejects
    // Destroy and leaves the public advance's existing pending-pump state.
    assert(host->advance(2, 2) == Result::QueueRejected);
    const auto clock = host->timeSnapshot();
    auto inspection = CpuTopologyJournalInspection{};
    assert(host->inspectCpuTopologyJournal(streams[0].target, streams[0].systemId,
        coordinator, inspection) == Result::NotReady && !inspection.valid);
    auto events = std::array<CpuParticleLifecycleEvent, 16>{};
    auto nodes = std::array<topology::Node, 16>{};
    auto eventCount = std::size_t{99};
    auto nodeCount = std::size_t{99};
    auto epoch = std::uint64_t{99};
    auto token = std::uint64_t{99};
    assert(host->captureCpuTopologyJournal(streams[0].target, streams[0].systemId, coordinator,
        events.data(), events.size(), eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) ==
            Result::NotReady && eventCount == 0 && nodeCount == 0 && epoch == 0 && token == 0);
    written = required = 99;
    assert(host->cpuTopologyStreams(streams.data(), streams.size(), written, required) == Result::NotReady &&
        written == 0 && required == 0);
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 8, playback) == Result::Ok &&
        playback->advance(5, 5) == Result::QueueRejected && playback->diagnostic().terminal &&
        playback->synchronize() == Result::QueueRejected && playback->advance(5, 5) == Result::QueueRejected);
    const auto after = host->timeSnapshot();
    assert(after.realTime == clock.realTime && after.effectTime == clock.effectTime &&
        after.realDelta == clock.realDelta && after.effectDelta == clock.effectDelta);
    auto event = SpawnableHostEvent{};
    auto available = true;
    assert(playback->popEvent(event, available) == Result::QueueRejected && !available);
    // The failed experimental playback quarantines even direct host aliases.
    // The previously queued Spawn must not escape after the partial operation.
    assert(!host->popEvent(event));
    auto gameEvent = NamedIoEvent{};
    assert(!host->popGameIoEvent(gameEvent));
    // Teardown is explicit even if the bounded event queue cannot drain Stop.
    (void)playback->shutdown();
    assert(playback->diagnostic().shutdownAttempted &&
        playback->popEvent(event, available) == Result::QueueRejected && !available &&
        !host->popEvent(event) && !host->popGameIoEvent(gameEvent));
}

void failedReconciliationShutdownSuppressesEvents()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, raw) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 0, playback) == Result::Ok &&
        playback->advance(0, 0) == Result::InsufficientWork);
    auto event = SpawnableHostEvent{};
    auto particle = CpuParticleEvent{};
    assert(!host->popEvent(event) && !host->popCpuParticleEvent(particle));
    // Explicit shutdown replaces retry. It must not expose the Spawn whose
    // completed operation still lacks its post-operation reconciliation.
    assert(playback->shutdown() == Result::Ok);
    auto gameEvent = NamedIoEvent{};
    auto available = true;
    assert(playback->popEvent(event, available) == Result::InsufficientWork && !available &&
        !host->popEvent(event));
    available = true;
    assert(playback->popGameIoEvent(gameEvent, available) == Result::InsufficientWork && !available &&
        !host->popGameIoEvent(gameEvent));
}

void quarantinedPlaybackPoolReset()
{
    using namespace liberafx;
    auto options = SpawnableHostPoolOptions{};
    options.capacity = 1;
    options.host.cpuTopologyJournal = true;
    options.host.cpuTopologyRequireCoordinator = true;
    options.host.cpuTopologyJournalCapacityPerSystem = 16;
    auto rawPool = std::unique_ptr<SpawnableHostPool>{};
    assert(SpawnableHostPool::create(topologyChildPackage(), options, rawPool) == Result::Ok);
    auto pool = std::shared_ptr<SpawnableHostPool>{std::move(rawPool)};
    auto lease = SpawnableHostLease{};
    auto host = static_cast<SpawnableHost*>(nullptr);
    assert(pool->acquire(lease, host) == Result::Ok && host);
    auto oldTarget = SpawnableDebugTarget{};
    assert(host->debugTarget({}, oldTarget) == Result::Ok);
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForPool(pool, lease, 7, limits, 0, playback) == Result::Ok &&
        playback->advance(0, 0) == Result::InsufficientWork &&
        playback->shutdown() == Result::Ok);
    auto event = SpawnableHostEvent{};
    assert(!host->popEvent(event));
    playback.reset();
    assert(pool->release(lease) == Result::Ok);
    auto stale = static_cast<SpawnableHost*>(nullptr);
    assert(pool->lookup(lease, stale) == Result::InvalidHandle && !stale);
    auto freshLease = SpawnableHostLease{};
    assert(pool->acquire(freshLease, host) == Result::Ok && host &&
        freshLease.generation != lease.generation &&
        host->debugGeneration() != oldTarget.hostGeneration &&
        host->advance(0, 0) == Result::Ok &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn);
    assert(pool->release(freshLease) == Result::Ok);
}

void privateCpuConsumerUsesOwnedHostAndSynchronousCopy()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    auto consumer = std::shared_ptr<topology::CpuRibbonCpuConsumer>{};
    assert(topology::CpuRibbonCpuConsumer::create(topologyChildPackage(), options, 7,
        limits, 1, 1000001, 192, consumer) == Result::InvalidArgument && !consumer);
    assert(topology::CpuRibbonCpuConsumer::create(topologyChildPackage(), options, 7,
        limits, 1, 64, 192, consumer) == Result::Ok);
    auto otherThreadResult = Result::Ok;
    auto worker = std::thread([consumer, &otherThreadResult] {
        otherThreadResult = consumer->advance(0, 0);
    });
    worker.join();
    assert(otherThreadResult == Result::Busy);
    assert(consumer->advance(0, 0) == Result::Ok);
    auto streams = std::array<SpawnableCpuTopologyStream, 1>{};
    auto written = std::size_t{};
    auto required = std::size_t{};
    assert(consumer->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 1 && required == 1);
    const auto stream = streams[0];
    const auto plane = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    assert(consumer->update(stream, 1, plane, topology::RibbonMode::Single) == Result::Ok);
    struct Sink final {
        topology::CpuRibbonCpuConsumer* consumer = nullptr;
        std::size_t calls = 0;
        bool accept = true, reentryBlocked = false;
        std::uint64_t previousSerial = 0, lastSerial = 0, epoch = 0, revision = 0;
        std::array<RenderVertex, 64> vertices{};
        std::array<std::uint32_t, 192> indices{};
        std::size_t vertexCount = 0, indexCount = 0;
    };
    auto sink = Sink{consumer.get()};
    auto copy = [](void* context, const topology::CpuRibbonCpuStamp& stamp,
                   RenderBatch batch) noexcept -> bool {
        auto& current = *static_cast<Sink*>(context);
        ++current.calls;
        current.previousSerial = current.lastSerial;
        current.lastSerial = stamp.copySerial;
        current.epoch = stamp.epoch;
        current.revision = stamp.geometryRevision;
        auto nestedWritten = std::size_t{1};
        auto nestedRequired = std::size_t{1};
        auto nested = [](void*, const topology::CpuRibbonCpuStamp&, RenderBatch) noexcept -> bool {
            return false;
        };
        const auto nestedSubmission = current.consumer->consume(stamp.stream, {}, nested, nullptr);
        current.reentryBlocked = current.consumer->advance(0, 0) == Result::Busy &&
            current.consumer->copyStreams(nullptr, 0, nestedWritten, nestedRequired) == Result::Busy &&
            nestedWritten == 0 && nestedRequired == 0 && nestedSubmission.owner == Result::Busy &&
            current.consumer->stop() == Result::Busy &&
            current.consumer->forceTerminate({}) == Result::Busy &&
            current.consumer->reset({}, {}) == Result::Busy &&
            current.consumer->shutdown() == Result::Busy;
        if (!current.accept)
        {
            return false;
        }
        if (batch.count > 1)
        {
            return false;
        }
        if (batch.count)
        {
            const auto& draw = batch.commands[0];
            if (draw.vertexCount > current.vertices.size() ||
                draw.indexCount > current.indices.size())
            {
                return false;
            }
            current.vertexCount = draw.vertexCount;
            current.indexCount = draw.indexCount;
            std::copy_n(draw.vertices, draw.vertexCount, current.vertices.begin());
            std::copy_n(draw.indices, draw.indexCount, current.indices.begin());
        }
        return true;
    };
    auto draw = DrawCommand{};
    draw.material.value = 1;
    auto submitted = consumer->consume(stream, draw, copy, &sink);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::Ok &&
        sink.calls == 1 && sink.reentryBlocked && sink.lastSerial != 0 &&
        sink.epoch != 0 && sink.revision != 0);
    sink.accept = false;
    submitted = consumer->consume(stream, draw, copy, &sink);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::Rejected &&
        sink.calls == 2 && sink.reentryBlocked && sink.lastSerial > sink.previousSerial);
    sink.accept = true;
    submitted = consumer->consume(stream, draw, copy, &sink);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::Ok &&
        sink.calls == 3 && sink.lastSerial > sink.previousSerial);
    assert(consumer->forceTerminate(stream.target.scope) == Result::Ok);
    submitted = consumer->consume(stream, draw, copy, &sink);
    assert(submitted.owner == Result::InvalidHandle && submitted.queue == RenderResult::NotReady &&
        sink.calls == 3);
    assert(consumer->reset(topologyChildPackage(), options) == Result::Ok &&
        consumer->advance(0, 0) == Result::Ok &&
        consumer->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 1 && streams[0].target.hostGeneration != stream.target.hostGeneration);
    submitted = consumer->consume(stream, draw, copy, &sink);
    assert(submitted.owner == Result::InvalidHandle && sink.calls == 3);
    assert(consumer->update(streams[0], 1, plane, topology::RibbonMode::Single) == Result::Ok);
    submitted = consumer->consume(streams[0], draw, copy, &sink);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::Ok &&
        sink.calls == 4 && sink.lastSerial > sink.previousSerial);
    auto invalidOptions = options;
    invalidOptions.cpuTopologyRequireCoordinator = false;
    assert(consumer->reset(topologyChildPackage(), invalidOptions) == Result::InvalidArgument &&
        consumer->advance(0, 0) == Result::NotReady);
    assert(consumer->stop() == Result::NotReady && consumer->shutdown() == Result::Ok);
    consumer.reset();

    // Dropping the last external owner inside the synchronous callback cannot
    // destroy the current Host or packet before the callback returns.
    assert(topology::CpuRibbonCpuConsumer::create(topologyChildPackage(), options, 7,
        limits, 1, 64, 192, consumer) == Result::Ok &&
        consumer->advance(0, 0) == Result::Ok &&
        consumer->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 1 &&
        consumer->update(streams[0], 1, plane, topology::RibbonMode::Single) == Result::Ok);
    struct ReleaseSink final {
        std::shared_ptr<topology::CpuRibbonCpuConsumer>* owner = nullptr;
        bool called = false;
        std::size_t indices = 0;
    };
    auto release = ReleaseSink{&consumer};
    auto releaseOwner = [](void* context, const topology::CpuRibbonCpuStamp&,
                           RenderBatch batch) noexcept -> bool {
        auto& current = *static_cast<ReleaseSink*>(context);
        if (batch.count)
        {
            current.indices = batch.commands[0].indexCount;
            for (auto index = std::size_t{}; index < current.indices; ++index)
            {
                if (batch.commands[0].indices[index] >= batch.commands[0].vertexCount)
                {
                    return false;
                }
            }
        }
        current.owner->reset();
        current.called = true;
        return true;
    };
    submitted = consumer->consume(streams[0], draw, releaseOwner, &release);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::Ok &&
        release.called && !consumer);
}

void playbackInvalidatesForcedOwnerSlot()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, raw) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 1, playback) == Result::Ok &&
        playback->advance(0, 0) == Result::Ok);
    auto streams = std::array<SpawnableCpuTopologyStream, 1>{};
    auto written = std::size_t{};
    auto required = std::size_t{};
    assert(playback->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 1);
    const auto old = streams[0];
    const auto plane = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto visits = std::size_t{};
    const auto visitor = [](void* context, const topology::CpuRibbonPacket&) noexcept -> Result {
        ++*static_cast<std::size_t*>(context);
        return Result::Ok;
    };
    assert(playback->update(old, 1, plane, topology::RibbonMode::Single) == Result::Ok &&
        playback->visit(old, visitor, &visits) == Result::Ok && visits == 1);
    // Every input wrapper must reject the retained Host alias before reading
    // or mutating host state, including calls made between playback operations.
    assert(host->setHostQuality(HostQualitySnapshot{}) == Result::Busy);
    assert(host->setNodeParameter(id(10).data(), id(42).data(), 0, 0,
        false, 0, 1.0) == Result::Busy);
    assert(host->setNodeParameters(nullptr, 0) == Result::Busy);
    assert(host->setTimeScale(1) == Result::Busy);
    assert(host->dispatchSignal(id(42).data()) == Result::Busy);
    assert(host->fireGameSignal("input") == Result::Busy);
    assert(host->setGameProperty("input", nullptr, 0) == Result::Busy);
    assert(host->setInstanceProperty(old.target, "input", nullptr, 0) == Result::Busy);
    assert(host->fireInstanceSignal(old.target, "input") == Result::Busy);
    assert(host->setOwnerMatrix(nullptr, 0) == Result::Busy);
    assert(host->setCoordinateBasis(CoordinateBasis{}) == Result::Busy);
    assert(host->setGameSpatialProperty("input", SpatialValueKind::Position,
        nullptr, 0) == Result::Busy);
    assert(host->requestNaturalEnd() == Result::Busy);
    assert(host->notifyEndRequest(old.target.scope, id(42).data()) == Result::Busy);
    assert(host->setDebugHooks(old.target, ExecutionDebugHooks{}) == Result::Busy);
    assert(playback->forceTerminate(old.target.scope) == Result::Ok);
    assert(playback->visit(old, visitor, &visits) == Result::InvalidHandle && visits == 1);
    // Raw host input cannot bypass the private playback reservation.
    assert(host->dispatchSignal(id(42).data()) == Result::Busy &&
        playback->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 0 && required == 0);
    auto diagnostic = topology::CpuRibbonCapacityDiagnostic{};
    assert(playback->ownerDiagnostic(old, diagnostic) == Result::InvalidHandle &&
        playback->stop() == Result::Ok &&
        playback->visit(old, visitor, &visits) == Result::InvalidHandle && visits == 1 &&
        playback->shutdown() == Result::Ok);
    // Shutdown releases the reservation; ordinary validation resumes.
    assert(host->setTimeScale(1) != Result::Busy);
}

void playbackPreflightsMultiStreamMaintenance()
{
    using namespace liberafx;
    auto data = topologyChildPackage();
    data.cpuPrograms = cpuParticlePayload();
    // The fixture encodes the burst count after the system header and rate.
    // Root produces one birth; child produces two, exhausting only the child
    // owner's event buffer. All streams are inspected before either capture.
    write32(data.templates[0].cpuPrograms, 44, 2);
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(data), options, raw) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    auto limits = topology::CpuRibbonLimits{1, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 4, playback) == Result::Ok &&
        playback->synchronize() == Result::Ok &&
        playback->advance(0, 0) == Result::InsufficientWork);
    const auto shortage = playback->diagnostic();
    assert(!shortage.terminal && shortage.hasStream &&
        shortage.stream.target.scope.kind == SpawnableScopeKind::Instance &&
        shortage.owner.cause == topology::CpuRibbonCapacityCause::OwnerCapacity &&
        shortage.owner.growRetrySafe && shortage.owner.requiredValid &&
        playback->advance(0, 0) == Result::NotReady);
    auto pendingStreams = std::array<SpawnableCpuTopologyStream, 4>{};
    auto pendingWritten = std::size_t{};
    auto pendingRequired = std::size_t{};
    assert(host->cpuTopologyStreams(pendingStreams.data(), pendingStreams.size(),
        pendingWritten, pendingRequired) == Result::Ok && pendingWritten == 2 &&
        pendingStreams[0].target.scope.kind == SpawnableScopeKind::Effect);
    auto rootPreflight = topology::CpuRibbonCapacityDiagnostic{};
    assert(playback->ownerDiagnostic(pendingStreams[0], rootPreflight) == Result::Ok &&
        rootPreflight.stage == topology::CpuRibbonCapacityStage::Preflight &&
        rootPreflight.countsValid && rootPreflight.pendingEvents == 1);
    limits.events = 4;
    assert(playback->growOwner(shortage.stream, limits) == Result::Ok &&
        playback->advance(0, 0) == Result::NotReady &&
        playback->synchronize() == Result::Ok);
    // Reconciliation retries in the same epoch after the all-stream
    // preflight; the root had not been captured during the failed pass.
    auto streams = std::array<SpawnableCpuTopologyStream, 4>{};
    auto written = std::size_t{};
    auto required = std::size_t{};
    assert(playback->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 2 && required == 2);
    auto event = SpawnableHostEvent{};
    auto available = false;
    assert(playback->popEvent(event, available) == Result::Ok && available &&
        event.kind == SpawnableHostEventKind::Spawn && event.time == 0 &&
        playback->popEvent(event, available) == Result::Ok && !available &&
        playback->shutdown() == Result::Ok);
    // This protects completed-operation reconciliation. It is not a test of
    // a suspended scheduler, which has not been connected.
}

void playbackRejectsInsufficientAggregateStreamCapacity()
{
    using namespace liberafx;
    auto data = topologyChildPackage();
    data.cpuPrograms = cpuParticlePayload();
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    options.cpuTopologyMaxStreamsPerEpoch = 1;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(data), options, raw) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 2, playback) == Result::Ok &&
        playback->advance(0, 0) == Result::InsufficientWork);
    const auto diagnostic = playback->diagnostic();
    assert(diagnostic.terminal && diagnostic.hasStream &&
        diagnostic.owner.cause == topology::CpuRibbonCapacityCause::HostStreamTableFull &&
        diagnostic.owner.streamsUsed == 0 && diagnostic.owner.streamCapacity == 1 &&
        diagnostic.owner.streamsRequired == 2);
    auto event = SpawnableHostEvent{};
    auto available = true;
    assert(playback->popEvent(event, available) == Result::InsufficientWork && !available &&
        !host->popEvent(event) && playback->shutdown() == Result::Ok &&
        playback->popEvent(event, available) == Result::InsufficientWork && !available);
}

void shortLivedChildJournal()
{
    using namespace liberafx;
    auto data = topologyChildPackage();
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(data), options, host) == Result::Ok);
    // Both child and particle are born and finish inside this single call.
    assert(host->advance(3, 3) == Result::Ok);
    auto streams = std::array<SpawnableCpuTopologyStream, 4>{};
    auto written = std::size_t{};
    auto required = std::size_t{};
    assert(host->cpuTopologyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 1 && required == 1);
    const auto stream = streams[0];
    assert(stream.target.scope.kind == SpawnableScopeKind::Instance &&
        std::memcmp(stream.target.scope.containerId, id(42).data(), 16) == 0 &&
        stream.target.scope.instanceId != 0 && stream.systemId[0] == 1);
    auto coordinator = CpuTopologyCoordinator{};
    assert(host->claimCpuTopologyCoordinator(stream.target, stream.systemId, coordinator) == Result::Ok);
    auto inspection = CpuTopologyJournalInspection{};
    assert(host->inspectCpuTopologyJournal(stream.target, stream.systemId, coordinator, inspection) == Result::Ok &&
        inspection.pendingEvents == 2 && inspection.liveNodes == 0);
    auto events = std::array<CpuParticleLifecycleEvent, 4>{};
    auto nodes = std::array<topology::Node, 4>{};
    auto eventCount = std::size_t{};
    auto nodeCount = std::size_t{};
    auto epoch = std::uint64_t{};
    auto token = std::uint64_t{};
    assert(host->captureCpuTopologyJournal(stream.target, stream.systemId, coordinator, events.data(), 1,
        eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::InsufficientWork &&
        eventCount == 0 && nodeCount == 0 && epoch == 0 && token == 0);
    assert(host->inspectCpuTopologyJournal(stream.target, stream.systemId, coordinator, inspection) == Result::Ok &&
        inspection.pendingEvents == 2);
    assert(host->captureCpuTopologyJournal(stream.target, stream.systemId, coordinator, events.data(), events.size(),
        eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
        eventCount == 2 && nodeCount == 0 && epoch != 0 && token != 0);
    assert(events[0].kind == CpuParticleLifecycleKind::Birth &&
        events[1].kind == CpuParticleLifecycleKind::Death &&
        events[0].particleId != 0 && events[0].particleId == events[1].particleId);
    assert(host->advance(4, 1) == Result::Busy &&
        host->validateCpuTopologyJournal(stream.target, stream.systemId, coordinator, epoch) == Result::Busy);

    auto domain = topology::NodeRef{};
    domain.scope = stream.target.hostGeneration;
    domain.generation = 1;
    domain.instance = stream.target.scope.instanceId;
    std::memcpy(domain.owner, stream.target.scope.containerId, 16);
    std::memcpy(domain.system, stream.systemId, 16);
    auto converted = std::array<topology::SequentialEvent, 4>{};
    auto convertedCount = std::size_t{};
    auto previous = topology::SequentialState{};
    auto nextState = topology::SequentialState{};
    auto topologyNodes = std::array<topology::Node, 4>{};
    auto topologyEdges = std::array<topology::Edge, 4>{};
    auto tails = std::array<topology::SequentialTail, 4>{};
    assert(topology::convertCpuTopologyEvents(domain, events.data(), eventCount, converted.data(),
        converted.size(), convertedCount) == Result::Ok && convertedCount == 2);
    assert(topology::resetSequential(domain, 7, previous) == Result::Ok &&
        topology::updateSequential(previous, converted.data(), convertedCount, nodes.data(), nodeCount,
            {topologyNodes.data(), topologyNodes.size(), topologyEdges.data(), topologyEdges.size(),
             tails.data(), tails.size()}, nextState) == Result::Ok &&
        nextState.lastParticle == events[0].particleId &&
        nextState.view.nodeCount == 0 && nextState.view.edgeCount == 0);
    assert(host->commitCpuTopologyJournal(stream.target, stream.systemId, coordinator, token) == Result::Ok &&
        host->commitCpuTopologyJournal(stream.target, stream.systemId, coordinator, token) == Result::InvalidHandle &&
        host->validateCpuTopologyJournal(stream.target, stream.systemId, coordinator, epoch) == Result::Ok);
    assert(host->advance(4, 1) == Result::Ok &&
        host->validateCpuTopologyJournal(stream.target, stream.systemId, coordinator, epoch) == Result::InvalidHandle);
    assert(host->cpuTopologyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 0 && required == 0);
    assert(host->abandonCpuTopologyCoordinator(stream.target, stream.systemId, coordinator) == Result::InvalidHandle);
    assert(host->stop() == Result::Ok);
}

struct LiveChildCapture final {
    liberafx::SpawnableCpuTopologyStream stream{};
    liberafx::CpuTopologyCoordinator coordinator{};
    std::array<liberafx::CpuParticleLifecycleEvent, 4> events{};
    std::array<liberafx::topology::Node, 4> nodes{};
    std::size_t eventCount = 0, nodeCount = 0;
    std::uint64_t epoch = 0, token = 0;
};

auto captureLiveChild(liberafx::SpawnableHost& host) -> LiveChildCapture
{
    using namespace liberafx;
    assert(host.advance(0, 0) == Result::Ok);
    auto streams = std::array<SpawnableCpuTopologyStream, 4>{};
    auto written = std::size_t{};
    auto required = std::size_t{};
    assert(host.cpuTopologyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 1 && required == 1);
    auto result = LiveChildCapture{};
    result.stream = streams[0];
    assert(result.stream.target.scope.kind == SpawnableScopeKind::Instance &&
        result.stream.target.scope.instanceId != 0 && result.stream.systemId[0] == 1);
    assert(host.claimCpuTopologyCoordinator(result.stream.target, result.stream.systemId, result.coordinator) ==
        Result::Ok);
    assert(host.captureCpuTopologyJournal(result.stream.target, result.stream.systemId, result.coordinator,
        result.events.data(), result.events.size(), result.eventCount, result.nodes.data(), result.nodes.size(),
        result.nodeCount, result.epoch, result.token) == Result::Ok &&
        result.eventCount == 1 && result.nodeCount == 1 && result.token != 0 &&
        result.events[0].kind == CpuParticleLifecycleKind::Birth &&
        result.events[0].particleId == result.nodes[0].ref.particle &&
        result.nodes[0].ref.instance == result.stream.target.scope.instanceId);
    return result;
}

void strictCaptureInputExclusionAndEpochs()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, host) == Result::Ok);
    auto first = captureLiveChild(*host);
    const auto clock = host->timeSnapshot();
    assert(host->setTimeScale(2) == Result::Busy &&
        host->timeSnapshot().timeScale == clock.timeScale &&
        host->setHostQuality({}) == Result::Busy &&
        host->setNodeParameters(nullptr, 0) == Result::Busy &&
        host->setGameProperty(nullptr, nullptr, 0) == Result::Busy &&
        host->setInstanceProperty(first.stream.target, nullptr, nullptr, 0) == Result::Busy &&
        host->fireInstanceSignal(first.stream.target, nullptr) == Result::Busy &&
        host->setOwnerMatrix(nullptr, 0) == Result::Busy &&
        host->setGameSpatialProperty(nullptr, SpatialValueKind::Position, nullptr, 0) == Result::Busy &&
        host->setDebugHooks(first.stream.target, {}) == Result::Busy &&
        host->advance(1, 1) == Result::Busy);
    // A wrong token must not unlock inputs or consume the real token.
    assert(host->commitCpuTopologyJournal(first.stream.target, first.stream.systemId,
        first.coordinator, first.token + 1) == Result::InvalidHandle &&
        host->setTimeScale(2) == Result::Busy);
    assert(host->commitCpuTopologyJournal(first.stream.target, first.stream.systemId,
        first.coordinator, first.token) == Result::Ok);
    assert(host->setNodeParameters(nullptr, 0) == Result::Ok);

    auto events = std::array<CpuParticleLifecycleEvent, 4>{};
    auto nodes = std::array<topology::Node, 4>{};
    auto eventCount = std::size_t{};
    auto nodeCount = std::size_t{};
    auto epoch = std::uint64_t{};
    auto token = std::uint64_t{};
    // Same stream and epoch cannot be captured twice, even after commit.
    assert(host->captureCpuTopologyJournal(first.stream.target, first.stream.systemId, first.coordinator,
        events.data(), events.size(), eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) ==
        Result::InvalidArgument && eventCount == 0 && nodeCount == 0 && epoch == 0 && token == 0);
    assert(host->advance(1, 1) == Result::Ok &&
        host->validateCpuTopologyJournal(first.stream.target, first.stream.systemId,
            first.coordinator, first.epoch) == Result::NotReady);
    assert(host->captureCpuTopologyJournal(first.stream.target, first.stream.systemId, first.coordinator,
        events.data(), events.size(), eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) ==
        Result::Ok && epoch != first.epoch && token != 0 && token != first.token);
    assert(host->commitCpuTopologyJournal(first.stream.target, first.stream.systemId,
        first.coordinator, first.token) == Result::InvalidHandle &&
        host->setTimeScale(2) == Result::Busy);
    // Stop explicitly cancels the outstanding capture and its claim.
    assert(host->stop() == Result::Ok &&
        host->commitCpuTopologyJournal(first.stream.target, first.stream.systemId,
            first.coordinator, token) == Result::InvalidHandle);

    host.reset();
    assert(SpawnableHost::create(topologyChildPackage(), options, host) == Result::Ok);
    auto forced = captureLiveChild(*host);
    assert(host->forceTerminate({}) == Result::Ok &&
        host->commitCpuTopologyJournal(forced.stream.target, forced.stream.systemId,
            forced.coordinator, forced.token) == Result::InvalidHandle);
}

void strictWorkerInputExclusion()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, host) == Result::Ok);
    auto root = SpawnableDebugTarget{};
    assert(host->debugTarget({}, root) == Result::Ok);
    struct Probe final {
        SpawnableHost* host = nullptr;
        std::size_t calls = 0;
        bool blocked = true;
    };
    auto probe = Probe{host.get()};
    auto hook = [](void* context, const DebugNodeVisit&) noexcept -> Result {
        auto& value = *static_cast<Probe*>(context);
        ++value.calls;
        auto written = std::size_t{};
        auto required = std::size_t{};
        value.blocked = value.blocked &&
            value.host->setTimeScale(2) == Result::Busy &&
            value.host->setGameProperty(nullptr, nullptr, 0) == Result::Busy &&
            value.host->setOwnerMatrix(nullptr, 0) == Result::Busy &&
            value.host->stop() == Result::Busy &&
            value.host->forceTerminate({}) == Result::Busy &&
            value.host->cpuTopologyStreams(nullptr, 0, written, required) == Result::Busy;
        return Result::Ok;
    };
    assert(host->setDebugHooks(root, {&probe, hook}) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok && probe.calls != 0 && probe.blocked &&
        host->timeSnapshot().timeScale == 1);
    assert(host->setDebugHooks(root, {}) == Result::Ok && host->stop() == Result::Ok);
}

void strictWorkerEventExclusion()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, host) == Result::Ok &&
        host->advance(0, 0) == Result::Ok);
    auto root = SpawnableDebugTarget{};
    assert(host->debugTarget({}, root) == Result::Ok);
    struct Probe final {
        SpawnableHost* host = nullptr;
        std::size_t calls = 0;
        bool blocked = true;
    };
    auto probe = Probe{host.get()};
    auto hook = [](void* context, const DebugNodeVisit&) noexcept -> Result {
        auto& value = *static_cast<Probe*>(context);
        ++value.calls;
        auto event = SpawnableHostEvent{};
        auto gameEvent = NamedIoEvent{};
        value.blocked = value.blocked &&
            !value.host->popEvent(event) && !value.host->popGameIoEvent(gameEvent);
        return Result::Ok;
    };
    assert(host->setDebugHooks(root, {&probe, hook}) == Result::Ok);
    assert(host->advance(1, 1) == Result::Ok && probe.calls != 0 && probe.blocked);
    auto event = SpawnableHostEvent{};
    assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn &&
        event.time == 0);
    assert(host->setDebugHooks(root, {}) == Result::Ok && host->stop() == Result::Ok);
}

void nonStrictWorkerEventBehavior()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, host) == Result::Ok &&
        host->advance(0, 0) == Result::Ok);
    auto root = SpawnableDebugTarget{};
    assert(host->debugTarget({}, root) == Result::Ok);
    struct Probe final {
        SpawnableHost* host = nullptr;
        bool consumedSpawn = false;
    };
    auto probe = Probe{host.get()};
    auto hook = [](void* context, const DebugNodeVisit&) noexcept -> Result {
        auto& value = *static_cast<Probe*>(context);
        auto event = SpawnableHostEvent{};
        if (value.host->popEvent(event))
        {
            value.consumedSpawn = value.consumedSpawn ||
                (event.kind == SpawnableHostEventKind::Spawn && event.time == 0);
        }
        return Result::Ok;
    };
    assert(host->setDebugHooks(root, {&probe, hook}) == Result::Ok);
    assert(host->advance(1, 1) == Result::Ok && probe.consumedSpawn);
    assert(host->setDebugHooks(root, {}) == Result::Ok && host->stop() == Result::Ok);
}

void nonStrictCaptureKeepsInputBehavior()
{
    using namespace liberafx;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), options, host) == Result::Ok &&
        host->advance(0, 0) == Result::Ok);
    auto spawn = SpawnableHostEvent{};
    assert(host->popEvent(spawn) && spawn.kind == SpawnableHostEventKind::Spawn);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id(42).data(), 16);
    scope.instanceId = spawn.instanceId;
    auto target = SpawnableDebugTarget{};
    assert(host->debugTarget(scope, target) == Result::Ok);
    auto system = std::array<std::uint8_t, 16>{};
    system[0] = 1;
    auto events = std::array<CpuParticleLifecycleEvent, 4>{};
    auto nodes = std::array<topology::Node, 4>{};
    auto eventCount = std::size_t{};
    auto nodeCount = std::size_t{};
    auto epoch = std::uint64_t{};
    auto token = std::uint64_t{};
    assert(host->captureCpuTopologyJournal(target, system.data(), events.data(), events.size(),
        eventCount, nodes.data(), nodes.size(), nodeCount, epoch, token) == Result::Ok &&
        host->setTimeScale(2) == Result::Ok && host->timeSnapshot().timeScale == 2 &&
        host->commitCpuTopologyJournal(target, system.data(), token) == Result::Ok &&
        host->stop() == Result::Ok);
}

void childForceAndPoolResetJournal()
{
    using namespace liberafx;
    auto data = topologyChildPackage();
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(data, options, host) == Result::Ok);
    auto interrupted = captureLiveChild(*host);
    assert(host->forceTerminate(interrupted.stream.target.scope) == Result::Ok &&
        host->commitCpuTopologyJournal(interrupted.stream.target, interrupted.stream.systemId,
            interrupted.coordinator, interrupted.token) == Result::NotReady &&
        host->validateCpuTopologyJournal(interrupted.stream.target, interrupted.stream.systemId,
            interrupted.coordinator, interrupted.epoch) == Result::NotReady &&
        host->advance(1, 1) == Result::NotReady);
    assert(host->stop() == Result::Ok);

    host.reset();
    assert(SpawnableHost::create(data, options, host) == Result::Ok);
    auto committed = captureLiveChild(*host);
    assert(host->commitCpuTopologyJournal(committed.stream.target, committed.stream.systemId,
        committed.coordinator, committed.token) == Result::Ok);
    assert(host->forceTerminate(committed.stream.target.scope) == Result::Ok &&
        host->validateCpuTopologyJournal(committed.stream.target, committed.stream.systemId,
            committed.coordinator, committed.epoch) == Result::InvalidHandle);
    auto notice = SpawnableHostEvent{};
    assert(host->popEvent(notice) && notice.kind == SpawnableHostEventKind::ForceTerminated &&
        notice.instanceId == committed.stream.target.scope.instanceId);
    assert(host->stop() == Result::Ok);

    auto poolOptions = SpawnableHostPoolOptions{};
    poolOptions.capacity = 1;
    poolOptions.host = options;
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    assert(SpawnableHostPool::create(data, poolOptions, pool) == Result::Ok);
    auto lease = SpawnableHostLease{};
    auto pooled = static_cast<SpawnableHost*>(nullptr);
    assert(pool->acquire(lease, pooled) == Result::Ok);
    auto stale = captureLiveChild(*pooled);
    // Reset cancels even an outstanding token and invalidates the old lease.
    assert(pool->release(lease) == Result::Ok &&
        pool->lookup(lease, pooled) == Result::InvalidHandle && pooled == nullptr);
    auto replacement = SpawnableHostLease{};
    assert(pool->acquire(replacement, pooled) == Result::Ok &&
        replacement.generation != lease.generation &&
        pooled->validateCpuTopologyJournal(stale.stream.target, stale.stream.systemId,
            stale.coordinator, stale.epoch) == Result::InvalidHandle &&
        pooled->commitCpuTopologyJournal(stale.stream.target, stale.stream.systemId,
            stale.coordinator, stale.token) == Result::InvalidHandle);
    auto fresh = captureLiveChild(*pooled);
    assert(fresh.stream.target.hostGeneration != stale.stream.target.hostGeneration &&
        fresh.events[0].particleId == stale.events[0].particleId &&
        pooled->commitCpuTopologyJournal(fresh.stream.target, fresh.stream.systemId,
            fresh.coordinator, fresh.token) == Result::Ok &&
        pool->release(replacement) == Result::Ok);
}

void ordinaryBoundaryKeepsEventOrder()
{
    using namespace liberafx;
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(true), {}, host) == Result::Ok &&
        host->advance(0, 0) == Result::Ok);
    auto event = SpawnableHostEvent{};
    assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn && event.time == 0);
    const auto child = event.instanceId;
    assert(host->advance(2, 2) == Result::Ok &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy &&
        event.instanceId == child && event.time == 2 &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Stop &&
        event.instanceId == child && event.time == 2);
    assert(host->advance(2, 0) == Result::Ok && !host->popEvent(event));
    assert(host->advance(12, 10) == Result::Ok &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn &&
        event.instanceId != child && event.time == 12);
    assert(host->stop() == Result::Ok);
}

void schedulerCursorClockAndOrderWithoutJournals()
{
    using namespace liberafx;
    // Both paths use the same authored route, but only strict mode uses the
    // host-owned cursor storage. This does not exercise a topology barrier.
    for (const auto strict : {false, true})
    {
        auto options = SpawnableHostOptions{};
        options.cpuTopologyJournal = strict;
        options.cpuTopologyRequireCoordinator = strict;
        options.cpuTopologyJournalCapacityPerSystem = 16;
        auto host = std::unique_ptr<SpawnableHost>{};
        assert(SpawnableHost::create(package(true), options, host) == Result::Ok &&
            host->setTimeScale(2) == Result::Ok && host->advance(0, 0) == Result::Ok);
        auto event = SpawnableHostEvent{};
        assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn &&
            event.time == 0);
        const auto first = event.instanceId;
        assert(host->advance(1, 1) == Result::Ok &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy &&
            event.instanceId == first && event.time == 2 &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Stop &&
            event.instanceId == first && event.time == 2);
        auto clock = host->timeSnapshot();
        assert(clock.realTime == 1 && clock.effectTime == 2 &&
            clock.realDelta == 1 && clock.effectDelta == 2 && clock.timeScale == 2);
        assert(host->advance(1, 0) == Result::Ok && !host->popEvent(event));
        clock = host->timeSnapshot();
        assert(clock.realTime == 1 && clock.effectTime == 2 &&
            clock.realDelta == 0 && clock.effectDelta == 0);
        assert(host->advance(6, 5) == Result::Ok &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn &&
            event.instanceId != first && event.time == 12 && !host->popEvent(event));
        clock = host->timeSnapshot();
        assert(clock.realTime == 6 && clock.effectTime == 12 &&
            clock.realDelta == 5 && clock.effectDelta == 10 && host->stop() == Result::Ok);
    }
}

void strictPendingPumpMatchesOrdinary()
{
    using namespace liberafx;
    struct Sample final {
        Result result = Result::Ok;
        bool available = false;
        SpawnableHostEventKind kind{};
        double time = 0;
        std::size_t active = 0;
    };
    auto run = [](bool strict) {
        auto options = SpawnableHostOptions{};
        options.eventCapacity = 1;
        options.cpuTopologyJournal = strict;
        options.cpuTopologyRequireCoordinator = strict;
        options.cpuTopologyJournalCapacityPerSystem = 16;
        auto host = std::unique_ptr<SpawnableHost>{};
        assert(SpawnableHost::create(package(true), options, host) == Result::Ok &&
            host->advance(0, 0) == Result::Ok);
        auto samples = std::array<Sample, 8>{};
        for (auto index = std::size_t{}; index < samples.size(); ++index)
        {
            auto &sample = samples[index];
            sample.result = host->advance(2, index == 0 ? 2 : 0);
            auto event = SpawnableHostEvent{};
            sample.available = host->popEvent(event);
            sample.kind = event.kind;
            sample.time = event.time;
            sample.active = host->activeCount();
        }
        assert(samples[0].result == Result::QueueRejected);
        return samples;
    };
    const auto ordinary = run(false);
    const auto strict = run(true);
    for (auto index = std::size_t{}; index < ordinary.size(); ++index)
    {
        assert(ordinary[index].result == strict[index].result &&
            ordinary[index].available == strict[index].available &&
            ordinary[index].kind == strict[index].kind &&
            ordinary[index].time == strict[index].time &&
            ordinary[index].active == strict[index].active);
    }
}

void ordinarySiblingRetirementOrder()
{
    using namespace liberafx;
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(topologyChildPackage(), {}, host) == Result::Ok &&
        host->advance(0, 0) == Result::Ok);
    auto event = SpawnableHostEvent{};
    assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn);
    const auto first = event.instanceId;
    assert(host->dispatchSignal(id(42).data()) == Result::Ok &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn);
    const auto second = event.instanceId;
    assert(first != second && host->advance(2, 2) == Result::Ok);
    assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy &&
        event.instanceId == first && event.time == 2);
    assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy &&
        event.instanceId == second && event.time == 2);
    assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Stop &&
        event.instanceId == first && event.time == 2);
    assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Stop &&
        event.instanceId == second && event.time == 2);
    assert(host->advance(2, 0) == Result::Ok && !host->popEvent(event) &&
        host->stop() == Result::Ok);
}

void immediateDestroyRouteKeepsRetirementOrder()
{
    using namespace liberafx;
    auto data = topologyChildPackage(true);
    data.destroyRoutes[0].delayNodeId.reset();
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(data), {}, host) == Result::Ok &&
        host->advance(0, 0) == Result::Ok);
    auto event = SpawnableHostEvent{};
    assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn);
    const auto first = event.instanceId;
    assert(host->advance(2, 2) == Result::Ok &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy &&
        event.instanceId == first && event.time == 2 &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn &&
        event.instanceId != first && event.time == 2);
    const auto second = event.instanceId;
    assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Stop &&
        event.instanceId == first && event.time == 2 &&
        host->advance(2, 0) == Result::Ok && !host->popEvent(event));
    assert(host->advance(4, 2) == Result::Ok &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy &&
        event.instanceId == second && event.time == 4 &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn &&
        event.instanceId != second && event.time == 4 &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Stop &&
        event.instanceId == second && event.time == 4 &&
        host->stop() == Result::Ok);
}

void zeroDelayDestroyRouteUsesSameBoundary()
{
    using namespace liberafx;
    auto data = topologyChildPackage(true);
    // The second synthetic parent instruction is the delay constant.
    const auto zero = 0.0;
    std::memcpy(data.parentBytecode.data() + 16 + 256 + 32, &zero, sizeof(zero));
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(data), {}, host) == Result::Ok &&
        host->advance(0, 0) == Result::Ok);
    auto event = SpawnableHostEvent{};
    assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn);
    const auto first = event.instanceId;
    assert(host->advance(2, 2) == Result::Ok &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy &&
        event.instanceId == first && event.time == 2 &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Stop &&
        event.instanceId == first && event.time == 2 &&
        host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn &&
        event.instanceId != first && event.time == 2 &&
        host->advance(2, 0) == Result::Ok && !host->popEvent(event) &&
        host->stop() == Result::Ok);
}

void rootDestroySpawnsOnceBeforeFinish()
{
    using namespace liberafx;
    for (const auto automatic : {false, true})
    {
        auto data = topologyChildPackage();
        data.autoDestroyWhenIdle = automatic;
        // The parent signal spawns another child when natural root Destroy runs.
        data.onDestroyNodeId = id(42);
        auto host = std::unique_ptr<SpawnableHost>{};
        assert(SpawnableHost::create(std::move(data), {}, host) == Result::Ok &&
            host->advance(0, 0) == Result::Ok);
        auto event = SpawnableHostEvent{};
        assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn);
        const auto first = event.instanceId;
        if (!automatic)
        {
            assert(host->requestNaturalEnd() == Result::Ok);
        }
        assert(!host->rootFinished() && host->advance(2, 2) == Result::Ok &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy &&
            event.instanceId == first && event.time == 2 &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Stop &&
            event.instanceId == first && event.time == 2 &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn &&
            event.instanceId != first && event.time == 2 && !host->rootFinished());
        const auto second = event.instanceId;
        assert(host->advance(2, 0) == Result::Ok && !host->popEvent(event) &&
            host->advance(4, 2) == Result::Ok &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy &&
            event.instanceId == second && event.time == 4 &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Stop &&
            event.instanceId == second && event.time == 4 &&
            !host->popEvent(event) && host->rootFinished() && host->stop() == Result::Ok);
    }
}

void strictAutoEndMatchesOrdinaryWithoutJournals()
{
    using namespace liberafx;
    for (const auto strict : {false, true})
    {
        auto data = package();
        data.autoDestroyWhenIdle = true;
        data.onDestroyNodeId = id(42);
        auto options = SpawnableHostOptions{};
        options.cpuTopologyJournal = strict;
        options.cpuTopologyRequireCoordinator = strict;
        options.cpuTopologyJournalCapacityPerSystem = 16;
        auto host = std::unique_ptr<SpawnableHost>{};
        assert(SpawnableHost::create(std::move(data), options, host) == Result::Ok &&
            host->advance(0, 0) == Result::Ok);
        auto event = SpawnableHostEvent{};
        assert(host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn);
        const auto first = event.instanceId;
        assert(host->advance(2, 2) == Result::Ok &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy &&
            event.instanceId == first && event.time == 2 &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Stop &&
            event.instanceId == first && event.time == 2 &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn &&
            event.instanceId != first && event.time == 2);
        const auto second = event.instanceId;
        assert(host->advance(2, 0) == Result::Ok && !host->popEvent(event) &&
            host->advance(4, 2) == Result::Ok &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy &&
            event.instanceId == second && event.time == 4 &&
            host->popEvent(event) && event.kind == SpawnableHostEventKind::Stop &&
            event.instanceId == second && event.time == 4 &&
            !host->popEvent(event) && host->rootFinished() && host->stop() == Result::Ok);
    }
}

void privatePlaybackDoesNotPublishDelayedDestroy()
{
    using namespace liberafx;
    auto baselinePackage = topologyChildPackage(true);
    auto baseline = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(baselinePackage), {}, baseline) == Result::Ok);
    assert(baseline->advance(3, 3) == Result::Ok);
    auto event = SpawnableHostEvent{};
    assert(baseline->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn);
    assert(baseline->popEvent(event) && event.kind == SpawnableHostEventKind::Destroy);
    const auto normalDestroyTime = event.time;
    assert(normalDestroyTime == 2);
    assert(baseline->popEvent(event) && event.kind == SpawnableHostEventKind::Stop);
    assert(baseline->advance(12, 9) == Result::Ok &&
        baseline->popEvent(event) && event.kind == SpawnableHostEventKind::Spawn && event.time == 12);

    auto strictPackage = topologyChildPackage(true);
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(strictPackage), options, raw) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 8, playback) == Result::Ok &&
        playback->advance(3, 3) == Result::Ok && !playback->diagnostic().terminal);
    auto available = false;
    assert(playback->popEvent(event, available) == Result::Ok && available &&
        event.kind == SpawnableHostEventKind::Spawn && event.time == 0);
    const auto first = event.instanceId;
    assert(playback->popEvent(event, available) == Result::Ok && available &&
        event.kind == SpawnableHostEventKind::Destroy && event.instanceId == first &&
        event.time == normalDestroyTime);
    assert(playback->popEvent(event, available) == Result::Ok && available &&
        event.kind == SpawnableHostEventKind::Stop && event.instanceId == first && event.time == 2);
    assert(playback->popEvent(event, available) == Result::Ok && !available);
    assert(playback->advance(3, 0) == Result::Ok &&
        playback->popEvent(event, available) == Result::Ok && !available &&
        host->timeSnapshot().effectTime == 3 && host->timeSnapshot().effectDelta == 0);
    assert(playback->advance(12, 9) == Result::Ok &&
        playback->popEvent(event, available) == Result::Ok && available &&
        event.kind == SpawnableHostEventKind::Spawn && event.instanceId != first && event.time == 12);
    assert(playback->shutdown() == Result::Ok);
}

void privatePlaybackMultipleBarriersMatchImmediateRoute()
{
    using namespace liberafx;
    struct Sample final {
        SpawnableHostEventKind kind{};
        GeneratorInstanceId instance{};
        double time = 0;
    };
    auto run = [](bool strict) {
        auto data = topologyChildPackage(true);
        data.destroyRoutes[0].delayNodeId.reset();
        auto options = SpawnableHostOptions{};
        options.cpuTopologyJournal = strict;
        options.cpuTopologyRequireCoordinator = strict;
        options.cpuTopologyJournalCapacityPerSystem = 16;
        auto raw = std::unique_ptr<SpawnableHost>{};
        assert(SpawnableHost::create(std::move(data), options, raw) == Result::Ok);
        auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
        auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
        const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
        if (strict)
        {
            assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 1, playback) == Result::Ok);
            assert(playback->advance(5, 5) == Result::Ok);
        }
        else
        {
            assert(host->advance(5, 5) == Result::Ok);
        }
        auto samples = std::vector<Sample>{};
        auto event = SpawnableHostEvent{};
        auto available = false;
        for (;;)
        {
            if (strict)
            {
                assert(playback->popEvent(event, available) == Result::Ok);
            }
            else
            {
                available = host->popEvent(event);
            }
            if (!available)
            {
                break;
            }
            samples.push_back({event.kind, event.instanceId, event.time});
        }
        assert(samples.size() == 7);
        assert(strict ? playback->shutdown() == Result::Ok : host->stop() == Result::Ok);
        return samples;
    };
    const auto ordinary = run(false);
    const auto strict = run(true);
    assert(ordinary.size() == strict.size());
    for (auto index = std::size_t{}; index < ordinary.size(); ++index)
    {
        assert(ordinary[index].kind == strict[index].kind &&
            ordinary[index].instance == strict[index].instance &&
            ordinary[index].time == strict[index].time);
    }
}

void privatePlaybackPreflightsEveryRetiringSystem()
        {
            using namespace liberafx;
            for (const auto streamLimit : {std::size_t{1}, std::size_t{2}})
            {
                auto data = topologyChildPackage();
                auto& payload = data.templates[0].cpuPrograms;
                auto second = std::vector<std::uint8_t>(payload.begin() + 8, payload.end());
                second[0] = 2;
                payload.insert(payload.end(), second.begin(), second.end());
                write32(payload, 4, 2);
                auto options = SpawnableHostOptions{};
                options.cpuTopologyJournal = true;
                options.cpuTopologyRequireCoordinator = true;
                options.cpuTopologyJournalCapacityPerSystem = 16;
                options.cpuTopologyMaxStreamsPerEpoch = streamLimit;
                auto raw = std::unique_ptr<SpawnableHost>{};
                assert(SpawnableHost::create(std::move(data), options, raw) == Result::Ok);
                auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
                auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
                const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
                assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 2, playback) == Result::Ok);
                const auto result = playback->advance(3, 3);
                auto event = SpawnableHostEvent{};
                auto available = false;
                if (streamLimit == 1)
                {
                    assert(result == Result::InsufficientWork && playback->diagnostic().terminal &&
                        playback->popEvent(event, available) == result && !available && !host->popEvent(event));
                }
                else
                {
                    assert(result == Result::Ok && !playback->diagnostic().terminal &&
                        playback->popEvent(event, available) == Result::Ok && available &&
                        event.kind == SpawnableHostEventKind::Spawn &&
                        playback->popEvent(event, available) == Result::Ok && available &&
                        event.kind == SpawnableHostEventKind::Destroy && event.time == 2);
                }
                assert(playback->shutdown() == Result::Ok);
            }
        }

void privatePlaybackQuarantinesAfterPartialBarrierCommit()
                {
                    using namespace liberafx;
                    auto data = topologyChildPackage();
                    auto& payload = data.templates[0].cpuPrograms;
                    auto second = std::vector<std::uint8_t>(payload.begin() + 8, payload.end());
                    second[0] = 2;
                    payload.insert(payload.end(), second.begin(), second.end());
                    write32(payload, 4, 2);
                    auto options = SpawnableHostOptions{};
                    options.cpuTopologyJournal = true;
                    options.cpuTopologyRequireCoordinator = true;
                    options.cpuTopologyJournalCapacityPerSystem = 16;
                    auto raw = std::unique_ptr<SpawnableHost>{};
                    assert(SpawnableHost::create(std::move(data), options, raw) == Result::Ok);
                    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
                    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
                    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
                    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 2, playback) == Result::Ok &&
                        playback->advance(0, 0) == Result::Ok);
                    auto streams = std::array<SpawnableCpuTopologyStream, 2>{};
                    auto written = std::size_t{};
                    auto required = std::size_t{};
                    assert(playback->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
                        written == 2);
                    const auto plane = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
                    assert(playback->update(streams[0], 1, plane, topology::RibbonMode::Single) == Result::Ok);
                    auto calls = std::size_t{};
                    const auto visitor = [](void* context, const topology::CpuRibbonPacket&) noexcept -> Result {
                        ++*static_cast<std::size_t*>(context);
                        return Result::Ok;
                    };
                    assert(playback->visit(streams[0], visitor, &calls) == Result::Ok && calls == 1);
                    const auto reentrant = [](void* context, const topology::CpuRibbonPacket&) noexcept -> Result {
                        auto* current = static_cast<topology::CpuRibbonPlayback*>(context);
                        const auto scope = SpawnableScope{};
                        return current->advance(0, 0) == Result::Busy && current->stop() == Result::Busy &&
                            current->forceTerminate(scope) == Result::Busy && current->shutdown() == Result::Busy
                            ? Result::Ok : Result::InvalidBinary;
                    };
                    assert(playback->visit(streams[0], reentrant, playback.get()) == Result::Ok);
                    // Both systems pass preflight; fail after the first actual owner commit.
                    assert(playback->failBarrierAfterCommitsForTesting(1, Result::InvalidBinary) == Result::Ok &&
                        playback->advance(2, 2) == Result::InvalidBinary && playback->diagnostic().terminal);
                    auto event = SpawnableHostEvent{};
                    auto io = NamedIoEvent{};
                    auto particle = CpuParticleEvent{};
                    auto available = true;
                    auto value = std::array<double, 4>{};
                    auto width = std::uint8_t{};
                    assert(playback->visit(streams[0], visitor, &calls) == Result::InvalidBinary && calls == 1 &&
                        playback->update(streams[0], 1, plane, topology::RibbonMode::Single) == Result::InvalidBinary &&
                        playback->popEvent(event, available) == Result::InvalidBinary && !available &&
                        !host->popEvent(event) && !host->popGameIoEvent(io) && !host->popCpuParticleEvent(particle) &&
                        host->rootValue(id(42).data(), value.data(), width) == Result::InvalidBinary &&
                        playback->advance(2, 0) == Result::InvalidBinary);
                    assert(playback->shutdown() == Result::Ok &&
                        playback->visit(streams[0], visitor, &calls) == Result::InvalidBinary && calls == 1 &&
                        !host->popEvent(event));
                }

void privatePlaybackExcludesEffectWorldAndPoolReset()
                {
                    using namespace liberafx;
                    auto options = SpawnableHostPoolOptions{};
                    options.capacity = 1;
                    options.host.cpuTopologyJournal = true;
                    options.host.cpuTopologyRequireCoordinator = true;
                    options.host.cpuTopologyJournalCapacityPerSystem = 16;
                    auto rawPool = std::unique_ptr<SpawnableHostPool>{};
                    assert(SpawnableHostPool::create(topologyChildPackage(), options, rawPool) == Result::Ok);
                    auto pool = std::shared_ptr<SpawnableHostPool>{std::move(rawPool)};
                    auto lease = SpawnableHostLease{};
                    auto* host = static_cast<SpawnableHost*>(nullptr);
                    assert(pool->acquire(lease, host) == Result::Ok);
                    auto world = std::unique_ptr<EffectWorld>{};
                    auto worldOptions = EffectWorldOptions{};
                    worldOptions.maximumEffects = 1;
                    worldOptions.workers = 1;
                    assert(EffectWorld::create(worldOptions, world) == Result::Ok);
                    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
                    auto duplicate = std::unique_ptr<topology::CpuRibbonPlayback>{};
                    const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
                    assert(topology::CpuRibbonPlayback::createForPool(pool, lease, 7, limits, 2, playback) == Result::Ok &&
                        topology::CpuRibbonPlayback::createForPool(pool, lease, 7, limits, 2, duplicate) == Result::Busy &&
                        !duplicate);
                    auto frame = EffectFrame{host, 0, 0};
                    assert(world->advance(&frame, 1) == Result::Busy && host->advance(0, 0) == Result::Busy &&
                        host->stop() == Result::Busy && host->forceTerminate({}) == Result::Busy &&
                        pool->release(lease) == Result::Busy &&
                        playback->advance(0, 0) == Result::Ok &&
                        playback->shutdown() == Result::Ok && playback->shutdown() == Result::Ok);
                    assert(pool->release(lease) == Result::Ok);
                    auto replacement = SpawnableHostLease{};
                    assert(pool->acquire(replacement, host) == Result::Ok && replacement.generation != lease.generation);
                    frame = {host, 0, 0};
                    assert(world->advance(&frame, 1) == Result::Ok && frame.result == Result::Ok &&
                        pool->release(replacement) == Result::Ok);
                }

void effectWorldReservationRejectsPlaybackDuringScheduling()
                {
                    using namespace liberafx;
                    auto options = SpawnableHostOptions{};
                    options.cpuTopologyJournal = true;
                    options.cpuTopologyRequireCoordinator = true;
                    options.cpuTopologyJournalCapacityPerSystem = 16;
                    auto rawFirst = std::unique_ptr<SpawnableHost>{};
                    auto rawSecond = std::unique_ptr<SpawnableHost>{};
                    assert(SpawnableHost::create(topologyChildPackage(), options, rawFirst) == Result::Ok &&
                        SpawnableHost::create(topologyChildPackage(), options, rawSecond) == Result::Ok);
                    auto first = std::shared_ptr<SpawnableHost>{std::move(rawFirst)};
                    auto second = std::shared_ptr<SpawnableHost>{std::move(rawSecond)};
                    struct Probe final {
                        std::shared_ptr<SpawnableHost> host;
                        std::size_t calls = 0;
                        Result result = Result::Ok;
                        Result inputResult = Result::Ok;
                    };
                    auto probe = Probe{first};
                    auto worldOptions = EffectWorldOptions{};
                    worldOptions.maximumEffects = 2;
                    worldOptions.workers = 2;
                    worldOptions.minimumParallelWork = 0;
                    worldOptions.scheduler.context = &probe;
                    worldOptions.scheduler.enqueue = [](void* context, Job, void*) noexcept {
                        auto& current = *static_cast<Probe*>(context);
                        ++current.calls;
                        auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
                        const auto limits = topology::CpuRibbonLimits{16, 16, 16, 4, 16, 32, 16, 64, 192};
                        current.result = topology::CpuRibbonPlayback::createForHost(current.host, 7, limits, 2, playback);
                        current.inputResult = current.host->setTimeScale(2);
                        return false;
                    };
                    auto world = std::unique_ptr<EffectWorld>{};
                    assert(EffectWorld::create(worldOptions, world) == Result::Ok);
                    auto frames = std::array<EffectFrame, 2>{{{first.get(), 0, 0}, {second.get(), 0, 0}}};
                    assert(world->advance(frames.data(), frames.size()) == Result::Ok &&
                        frames[0].result == Result::Ok && frames[1].result == Result::Ok);
                    // On single-core systems no scheduler callback is issued.
                    assert(!probe.calls || (probe.result == Result::Busy && probe.inputResult == Result::Busy));
                    assert(first->stop() == Result::Ok && second->stop() == Result::Ok);
                }
auto target(liberafx::GeneratorInstanceId instance) -> liberafx::SpawnableScope
{
    auto scope = liberafx::SpawnableScope{};
    scope.kind = liberafx::SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id(42).data(), 16);
    scope.instanceId = instance;
    return scope;
}
auto next(liberafx::SpawnableHost& host) -> liberafx::SpawnableHostEvent
{
    auto event = liberafx::SpawnableHostEvent{};
    assert(host.popEvent(event));
    return event;
}
void atomicChildParameterUpdates()
{
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    assert(liberafx::SpawnableHost::create(package(), {}, host) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok);
    auto first = next(*host).instanceId;
    assert(host->dispatchSignal(id(42).data()) == Result::Ok);
    auto second = next(*host).instanceId;
    auto updates = std::array<liberafx::host::ParameterDeltaUpdate, 2>{};
    updates[0].containerId = id(42);
    updates[0].nodeId = id(1);
    updates[0].floatValue = 7;
    updates[1] = updates[0];
    updates[1].nodeId = id(99);
    assert(host->setNodeParameters(updates.data(), updates.size()) == Result::NodeNotFound);
    assert(host->advance(.25, .25) == Result::Ok);
    auto value = std::array<double, 4>{};
    auto width = std::uint8_t{};
    for (auto instance : {first, second})
    {
        assert(host->childValue(id(42).data(), instance, id(1).data(), value.data(), width) == Result::Ok);
        assert(value[0] == 2);
    }
    assert(host->dispatchSignal(id(42).data()) == Result::Ok);
    auto third = next(*host).instanceId;
    assert(host->advance(.5, .25) == Result::Ok);
    assert(host->childValue(id(42).data(), third, id(1).data(), value.data(), width) == Result::Ok && value[0] == 2);
    assert(host->setNodeParameters(updates.data(), 1) == Result::Ok);
    assert(host->advance(.75, .25) == Result::Ok);
    for (auto instance : {first, second, third})
    {
        assert(host->childValue(id(42).data(), instance, id(1).data(), value.data(), width) == Result::Ok && value[0] == 7);
    }
    assert(host->dispatchSignal(id(42).data()) == Result::Ok);
    auto fourth = next(*host).instanceId;
    assert(host->advance(1, .25) == Result::Ok);
    assert(host->childValue(id(42).data(), fourth, id(1).data(), value.data(), width) == Result::Ok && value[0] == 7);
    updates[0].reset = true;
    assert(host->setNodeParameters(updates.data(), 1) == Result::Ok);
    assert(host->advance(1.25, .25) == Result::Ok);
    for (auto instance : {first, second, third, fourth})
    {
        assert(host->childValue(id(42).data(), instance, id(1).data(), value.data(), width) == Result::Ok && value[0] == 2);
    }
    assert(host->dispatchSignal(id(42).data()) == Result::Ok);
    auto fifth = next(*host).instanceId;
    assert(host->advance(1.5, .25) == Result::Ok);
    assert(host->childValue(id(42).data(), fifth, id(1).data(), value.data(), width) == Result::Ok && value[0] == 2);
}

void atomicChildCurveUpdates()
{
    auto input = package();
    auto bytes = binary(3);
    constant(bytes, 0, id(1), 2);
    signal(bytes, 1, id(2), liberafx::signalPassthroughTypeId);
    bytes.resize(bytes.size() + 80);
    bytes[4] = 4;
    auto offset = std::size_t{16 + 2 * 256};
    std::memcpy(bytes.data() + offset, id(3).data(), 16);
    bytes[offset + 16] = 42;
    bytes[offset + 17] = 1;
    write32(bytes, offset + 24, UINT32_MAX);
    write32(bytes, offset + 28, UINT32_MAX);
    write32(bytes, offset + 228, 2);
    auto firstKey = std::size_t{16 + 3 * 256};
    bytes[firstKey + 32] = 1;
    auto one = 1.0;
    std::memcpy(bytes.data() + firstKey + 40, &one, sizeof(one));
    std::memcpy(bytes.data() + firstKey + 48, &one, sizeof(one));
    input.templates[0].bytecode = runtime_test_fixture::promoteSimpleProgram(bytes);
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    assert(liberafx::SpawnableHost::create(std::move(input), {}, host) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok);
    auto first = next(*host).instanceId;
    assert(host->dispatchSignal(id(42).data()) == Result::Ok);
    auto second = next(*host).instanceId;
    auto updates = std::array<liberafx::host::ParameterDeltaUpdate, 2>{};
    updates[0].containerId = id(42);
    updates[0].nodeId = id(3);
    updates[0].isCurve = true;
    updates[0].curveKeys = {{0, 5, 0, 0, 1}, {1, 5, 0, 0, 1}};
    updates[1].containerId = id(42);
    updates[1].nodeId = id(99);
    assert(host->setNodeParameters(updates.data(), updates.size()) == Result::NodeNotFound);
    assert(host->advance(.25, .25) == Result::Ok);
    auto value = std::array<double, 4>{};
    auto width = std::uint8_t{};
    for (auto instance : {first, second})
    {
        assert(host->childValue(id(42).data(), instance, id(3).data(), value.data(), width) == Result::Ok && value[0] == .25);
    }
    assert(host->setNodeParameters(updates.data(), 1) == Result::Ok);
    assert(host->advance(.5, .25) == Result::Ok);
    for (auto instance : {first, second})
    {
        assert(host->childValue(id(42).data(), instance, id(3).data(), value.data(), width) == Result::Ok && value[0] == 5);
    }
    assert(host->dispatchSignal(id(42).data()) == Result::Ok);
    auto third = next(*host).instanceId;
    assert(host->advance(.75, .25) == Result::Ok);
    assert(host->childValue(id(42).data(), third, id(3).data(), value.data(), width) == Result::Ok && value[0] == 5);
    updates[0].reset = true;
    updates[0].curveKeys.clear();
    assert(host->setNodeParameters(updates.data(), 1) == Result::Ok);
    assert(host->advance(1, .25) == Result::Ok);
    assert(host->childValue(id(42).data(), third, id(3).data(), value.data(), width) == Result::Ok && value[0] == .5);
}

void scopedHost()
{
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    assert(liberafx::SpawnableHost::create(package(), {}, host) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok);
    auto first = next(*host).instanceId;
    auto effect = liberafx::SpawnableScope{};
    // EndRequest is actual user signal dispatch, not natural end: here the user
    // wires it to spawn another instance. Repeated arrivals must remain distinct.
    assert(host->notifyEndRequest(effect, id(42).data()) == Result::Ok);
    auto second = next(*host).instanceId;
    assert(host->notifyEndRequest(effect, id(42).data()) == Result::Ok);
    auto third = next(*host).instanceId;
    assert(host->activeCount() == 3 && !host->rootFinished());
    assert(host->notifyEndRequest(target(first), id(2).data()) == Result::Ok);
    assert(host->notifyEndRequest(target(first), id(2).data()) == Result::Ok);
    assert(host->activeCount() == 3); // no hidden Lifetime/Destroy policy
    assert(host->forceTerminate(target(first)) == Result::Ok);
    auto forced = next(*host); // prior queued Signal arrivals were purged
    assert(forced.kind == liberafx::SpawnableHostEventKind::ForceTerminated &&
        forced.instanceId == first);
    assert(host->forceTerminate(target(first)) == Result::Ok && host->activeCount() == 2);
    auto unexpected = liberafx::SpawnableHostEvent{};
    assert(!host->popEvent(unexpected));
    assert(host->notifyEndRequest(target(first), id(2).data()) == Result::InvalidHandle);
    assert(host->advance(2, 2) == Result::Ok && host->activeCount() == 0);
    auto destroyed = 0u;
    while (host->popEvent(unexpected)) {
        assert(unexpected.instanceId == second || unexpected.instanceId == third);
        if (unexpected.kind == liberafx::SpawnableHostEventKind::Destroy) ++destroyed;
    }
    assert(destroyed == 2); // siblings retain natural lifetime
    assert(host->forceTerminate(effect) == Result::Ok);
    assert(next(*host).kind == liberafx::SpawnableHostEventKind::ForceTerminated);
    assert(host->forceTerminate(effect) == Result::Ok && !host->popEvent(unexpected));
    assert(host->advance(3, 1) == Result::NotReady);
}

void pendingContinuationAndSameTick()
{
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    assert(liberafx::SpawnableHost::create(package(true), {}, host) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok);
    auto first = next(*host).instanceId;
    assert(host->advance(2, 2) == Result::Ok && host->activeCount() == 0);
    // A natural Destroy was captured but not delivered to the adapter; cancel
    // both queued notice and its future Spawn without touching other siblings.
    assert(host->forceTerminate(target(first)) == Result::Ok);
    assert(next(*host).kind == liberafx::SpawnableHostEventKind::ForceTerminated);
    assert(host->advance(20, 18) == Result::Ok && host->activeCount() == 0);
    auto event = liberafx::SpawnableHostEvent{};
    assert(!host->popEvent(event));

    assert(liberafx::SpawnableHost::create(package(true), {}, host) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok);
    first = next(*host).instanceId;
    // Same-tick precedence is owner operation order: force before advancing to
    // the expiry means no natural Destroy or Destroy-route spawn ever executes.
    assert(host->forceTerminate(target(first)) == Result::Ok);
    assert(host->advance(2, 2) == Result::Ok && host->activeCount() == 0);
    assert(next(*host).kind == liberafx::SpawnableHostEventKind::ForceTerminated);
    assert(!host->popEvent(event));

    // Cancel one retired source's future route, not its same-template sibling.
    assert(liberafx::SpawnableHost::create(package(true), {}, host) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok);
    first = next(*host).instanceId;
    assert(host->dispatchSignal(id(42).data()) == Result::Ok);
    auto sibling = next(*host).instanceId;
    assert(host->advance(2, 2) == Result::Ok);
    assert(host->forceTerminate(target(first)) == Result::Ok);
    auto siblingDestroys = 0u;
    while (host->popEvent(event)) {
        if (event.kind == liberafx::SpawnableHostEventKind::Destroy) {
            assert(event.instanceId == sibling);
            ++siblingDestroys;
        }
    }
    assert(siblingDestroys == 1);
    assert(host->advance(12, 10) == Result::Ok && host->activeCount() == 1);
    assert(next(*host).kind == liberafx::SpawnableHostEventKind::Spawn);
    assert(!host->popEvent(event));
    assert(host->forceTerminate({}) == Result::Ok);

    // A natural-end request already in progress is still overridden by force.
    auto naturalEndPackage = package();
    naturalEndPackage.onDestroyNodeId = id(42); // would spawn on natural Destroy
    assert(liberafx::SpawnableHost::create(std::move(naturalEndPackage), {}, host) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok);
    (void)next(*host);
    assert(host->requestNaturalEnd() == Result::Ok && !host->rootFinished());
    assert(host->forceTerminate({}) == Result::Ok && host->activeCount() == 0);
    assert(next(*host).kind == liberafx::SpawnableHostEventKind::ForceTerminated);
    assert(!host->popEvent(event)); // no root Destroy spawn/End processing
}

void backpressureAndEffect()
{
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    auto options = liberafx::SpawnableHostOptions{};
    options.eventCapacity = 1;
    assert(liberafx::SpawnableHost::create(package(), options, host) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok);
    auto first = next(*host).instanceId;
    assert(host->dispatchSignal(id(42).data()) == Result::Ok); // fills queue with sibling Spawn
    assert(host->forceTerminate(target(first)) == Result::Ok && host->activeCount() == 1);
    auto sibling = next(*host).instanceId;
    assert(sibling != first);
    auto scopedForce = next(*host);
    assert(scopedForce.kind == liberafx::SpawnableHostEventKind::ForceTerminated &&
        scopedForce.instanceId == first);
    assert(host->forceTerminate(target(first)) == Result::Ok && host->activeCount() == 1);
    // Effect force replaces pending notices with one whole-scope invalidation.
    assert(host->forceTerminate({}) == Result::Ok && host->activeCount() == 0);
    auto forced = next(*host);
    assert(forced.kind == liberafx::SpawnableHostEventKind::ForceTerminated && forced.instanceId == 0);
    auto event = liberafx::SpawnableHostEvent{};
    assert(!host->popEvent(event));
}

struct JobProbe final {
    liberafx::GeneratorPool* pool = nullptr;
    liberafx::GeneratorInstanceId instance = 0;
    Result attemptedForce = Result::Ok;
    Result attemptedAll = Result::Ok;
    unsigned cleanups = 0;
};
auto probe(liberafx::CustomNodeInvocation& call) noexcept -> Result
{
    auto& context = *static_cast<JobProbe*>(call.context);
    context.attemptedForce = context.pool->forceTerminate(context.instance);
    context.attemptedAll = context.pool->forceTerminateAll();
    assert(!context.cleanups); // job work must remain alive
    call.outputs[0] = 1;
    return Result::Ok;
}
void cleanup(void*, std::size_t, void* data) noexcept
{
    ++static_cast<JobProbe*>(data)->cleanups;
}
void poolBoundaryAndExpiry()
{
    auto bytes = runtime_test_fixture::promoteSimpleProgram(childBinary());
    auto bindings = std::array<liberafx::CustomNodeBinding, 2>{};
    auto program = liberafx::Program{};
    assert(liberafx::Program::load(bytes.data(), bytes.size(), nullptr, 0,
        bindings.data(), bindings.size(), program) == Result::Ok);
    auto pool = std::unique_ptr<liberafx::GeneratorPool>{};
    assert(liberafx::GeneratorPool::create(program, id(42).data(), 4, 1024 * 1024, 8, pool) == Result::Ok);
    auto config = liberafx::GeneratorLifecycle{};
    config.hasLife = true;
    std::memcpy(config.lifeNodeId, id(1).data(), 16);
    assert(pool->configureLifecycle(config) == Result::Ok);
    auto first = liberafx::GeneratorInstanceId{};
    assert(pool->spawn(0, nullptr, 0, first) == Result::Ok);
    assert(pool->start(first) == Result::Ok);
    assert(pool->evaluate(first, 2) == Result::Ok); // expiring, Destroy still queued
    assert(pool->forceTerminate(first) == Result::Ok && pool->activeCount() == 0);
    auto event = liberafx::GeneratorEvent{};
    assert(!pool->popEvent(event)); // purge even Spawn + unpublished Destroy
    assert(pool->forceTerminate(first) == Result::Ok);
    assert(pool->forceTerminate(first + 1) == Result::InvalidHandle);
    assert(pool->enqueueSpawn(10, nullptr, 0) == Result::Ok);
    assert(pool->forceTerminateAll() == Result::Ok);
    auto processed = std::size_t{99};
    assert(pool->processSpawns(8, processed) == Result::Ok && processed == 0);

    // Reentrant force during a parameter job is Busy, never premature cleanup.
    auto context = JobProbe{};
    bytes = binary(1);
    signal(bytes, 0, id(9), id(99));
    bytes[16 + 16] = 40; // custom parameter
    bytes[16 + 17] = 1;
    bytes[16 + 19] = 0;
    auto descriptor = liberafx::CustomNodeDescriptor{};
    std::memcpy(descriptor.typeId, id(99).data(), 16);
    descriptor.abiVersion = 1;
    descriptor.outputWidth = 1;
    descriptor.function = probe;
    descriptor.cleanup = cleanup;
    descriptor.context = &context;
    bytes = runtime_test_fixture::promoteSimpleProgram(bytes, &descriptor, 1);
    assert(liberafx::Program::load(bytes.data(), bytes.size(), &descriptor, 1,
        bindings.data(), bindings.size(), program) == Result::Ok);
    assert(liberafx::GeneratorPool::create(program, id(42).data(), 2, 1024 * 1024, 8, pool) == Result::Ok);
    context.pool = pool.get();
    assert(pool->spawn(0, nullptr, 0, context.instance) == Result::Ok);
    assert(pool->evaluate(context.instance, 0) == Result::Ok);
    assert(context.attemptedForce == Result::Busy && context.attemptedAll == Result::Busy);
    assert(pool->forceTerminate(context.instance) == Result::Ok && context.cleanups == 1);
}

void poolDeferredAndSiblingSignals()
{
    auto bytes = binary(4);
    constant(bytes, 0, id(1), 2);
    constant(bytes, 1, id(3), 10);
    const auto delayType = Id{
        0xc9, 0x82, 0xe1, 0xbe, 0x8f, 0x78, 0x4d, 0x28,
        0x9a, 0x65, 0x4f, 0x4a, 0xa4, 0x52, 0x49, 0xe4};
    signal(bytes, 2, id(4), delayType);
    auto offset = std::size_t{16 + 2 * 256};
    bytes[offset + 18] = 1;
    write32(bytes, offset + 48, 1); // delay input from constant #1
    bytes[offset + 52] = 1;
    write32(bytes, offset + 208, 3); // future continuation -> output
    signal(bytes, 3, id(2), liberafx::signalPassthroughTypeId);
    bytes = runtime_test_fixture::promoteSimpleProgram(bytes);
    auto bindings = std::array<liberafx::CustomNodeBinding, 4>{};
    auto program = liberafx::Program{};
    assert(liberafx::Program::load(bytes.data(), bytes.size(), nullptr, 0,
        bindings.data(), bindings.size(), program) == Result::Ok);
    auto pool = std::unique_ptr<liberafx::GeneratorPool>{};
    assert(liberafx::GeneratorPool::create(program, id(42).data(), 4, 1024 * 1024, 8, pool) == Result::Ok);
    assert(pool->setSignalOutputs(id(2).data(), 1) == Result::Ok);
    auto config = liberafx::GeneratorLifecycle{};
    config.hasLife = config.hasOnStart = config.enableDeferredSignals = true;
    config.instructionBudget = 100;
    std::memcpy(config.lifeNodeId, id(1).data(), 16);
    std::memcpy(config.onStartNodeId, id(4).data(), 16);
    assert(pool->configureLifecycle(config) == Result::Ok);
    auto first = liberafx::GeneratorInstanceId{};
    auto second = liberafx::GeneratorInstanceId{};
    assert(pool->spawn(0, nullptr, 0, first) == Result::Ok && pool->start(first) == Result::Ok);
    assert(pool->spawn(0, nullptr, 0, second) == Result::Ok && pool->start(second) == Result::Ok);
    // Queue output arrivals for both instances, preserving multiplicity.
    assert(pool->dispatchSignal(first, id(2).data(), 0, 100) == Result::Ok);
    assert(pool->dispatchSignal(second, id(2).data(), 0, 100) == Result::Ok);
    assert(pool->dispatchSignal(second, id(2).data(), 0, 100) == Result::Ok);
    assert(pool->forceTerminate(first) == Result::Ok);
    auto output = liberafx::GeneratorSignalEvent{};
    assert(pool->popSignalEvent(output) && output.instanceId == second);
    assert(pool->popSignalEvent(output) && output.instanceId == second);
    assert(!pool->popSignalEvent(output));
    auto due = double{};
    auto pending = false;
    assert(pool->nextDeferredSignal(first, due, pending) == Result::InvalidHandle);
    assert(pool->nextDeferredSignal(second, due, pending) == Result::Ok && pending && due == 10);
    assert(pool->forceTerminateAll() == Result::Ok && pool->activeCount() == 0);
    auto event = liberafx::GeneratorEvent{};
    assert(!pool->popEvent(event));
}

void singleInstancePhaseDispatch()
{
    // Actual native signal graph entries, not three Spawnable instances.
    // The host/caller selects entries; this is not authored phase-node support.
    auto bytes = binary(4);
    constant(bytes, 0, id(1), 2); // a curve/phase length is not a Lifetime
    signal(bytes, 1, id(10), liberafx::signalPassthroughTypeId);
    signal(bytes, 2, id(20), liberafx::signalPassthroughTypeId);
    signal(bytes, 3, id(30), liberafx::signalPassthroughTypeId);
    bytes = runtime_test_fixture::promoteSimpleProgram(bytes);
    auto bindings = std::array<liberafx::CustomNodeBinding, 4>{};
    auto program = liberafx::Program{};
    assert(liberafx::Program::load(bytes.data(), bytes.size(), nullptr, 0,
        bindings.data(), bindings.size(), program) == Result::Ok);
    auto pool = std::unique_ptr<liberafx::GeneratorPool>{};
    assert(liberafx::GeneratorPool::create(program, id(42).data(), 1, 1024 * 1024, 16, pool) == Result::Ok);
    auto outputs = std::array<Id, 3>{id(10), id(20), id(30)};
    assert(pool->setSignalOutputs(reinterpret_cast<const std::uint8_t*>(outputs.data()), 3) == Result::Ok);
    assert(pool->configureLifecycle({}) == Result::Ok); // explicitly no lifetime
    auto instance = liberafx::GeneratorInstanceId{};
    assert(pool->spawn(0, nullptr, 0, instance) == Result::Ok && pool->start(instance) == Result::Ok);
    auto spawn = liberafx::GeneratorEvent{};
    assert(pool->popEvent(spawn) && spawn.kind == liberafx::GeneratorEventKind::Spawn);
    auto phase = liberafx::PhaseClock{};
    auto loop = liberafx::LoopClock{};
    auto arm = liberafx::FutureBoundaryArm{};
    auto sample = liberafx::LoopSample{};
    assert(phase.reset(0, 10) == Result::Ok);
    assert(pool->dispatchSignal(instance, id(10).data(), 0, 100) == Result::Ok);
    assert(pool->evaluate(instance, 1) == Result::Ok);
    assert(phase.enter(1, 20) == Result::Ok && loop.reset(1, 2, true, 3) == Result::Ok);
    assert(pool->dispatchSignal(instance, id(20).data(), 1, 100) == Result::Ok);
    assert(pool->evaluate(instance, 5) == Result::Ok && loop.advance(5, sample) == Result::Ok);
    assert(sample.boundariesCrossed == 2);
    for (auto index = std::uint64_t{}; index < sample.boundariesCrossed; ++index)
        assert(pool->dispatchSignal(instance, id(20).data(), 5, 100) == Result::Ok);
    arm.arm(sample); // request after the current boundary, not a stored AND
    assert(!arm.consume(sample) && phase.sample().phase == 20);
    assert(pool->evaluate(instance, 7) == Result::Ok && loop.advance(7, sample) == Result::Ok);
    assert(arm.consume(sample) && phase.enter(7, 30) == Result::Ok);
    assert(pool->dispatchSignal(instance, id(30).data(), 7, 100) == Result::Ok);
    auto output = liberafx::GeneratorSignalEvent{};
    for (auto expected : {10, 20, 20, 20, 30}) {
        assert(pool->popSignalEvent(output) && output.instanceId == instance &&
            output.nodeId[15] == expected);
    }
    assert(!pool->popSignalEvent(output)); // no inactive phase signal executed
    assert(pool->evaluate(instance, 100) == Result::Ok && pool->activeCount() == 1);
    assert(!pool->popEvent(spawn)); // End phase/length did not cause Destroy
    assert(pool->forceTerminate(instance) == Result::Ok && pool->activeCount() == 0);
    assert(!pool->popEvent(spawn)); // explicit force still is not Destroy
}

void authoredPhases()
{
    auto directory = std::getenv("LIBERAFX_LIFECYCLE_FIXTURE_DIR");
    if (!directory) return;
    auto file = std::ifstream(std::filesystem::path(directory) / "AuthoredPhases.lfxp", std::ios::binary);
    assert(file.good());
    auto packageBytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    auto package = liberafx::SpawnablePackage{};
    assert(liberafx::loadSpawnablePackage(packageBytes.data(), packageBytes.size(), package) == Result::Ok);
    const auto& bytes = package.parentBytecode;
    auto identities = std::ifstream(std::filesystem::path(directory) / "AuthoredPhases.ids", std::ios::binary);
    auto ids = std::array<Id, 10>{};
    for (auto& value : ids) identities.read(reinterpret_cast<char*>(value.data()), value.size());
    assert(identities.good());
    auto bindings = std::array<liberafx::CustomNodeBinding, 128>{};
    auto program = liberafx::Program{};
    assert(liberafx::Program::load(bytes.data(), bytes.size(), nullptr, 0,
        bindings.data(), bindings.size(), program) == Result::Ok);
    alignas(64) double work[32768]{}, defaults[32768]{};
    auto instance = liberafx::Instance{};
    assert(instance.initialize(program, work, 32768, defaults, 32768) == Result::Ok);
    struct Observed final {
        Id end{};
        unsigned arrivals = 0;
    } observed{ids[5]};
    assert(instance.setSignalObserver([](void* context, const std::uint8_t node[16]) noexcept {
        auto state = static_cast<Observed*>(context);
        if (std::memcmp(state->end.data(), node, 16) == 0) ++state->arrivals;
        return Result::Ok;
    }, &observed) == Result::Ok);
    auto evaluate = [&](double time) {
        assert(instance.updateAsync(time, [](void*, liberafx::Job job, void* context) noexcept {
            job(context); return true;
        }, nullptr) == Result::Ok);
        assert(instance.result() == Result::Ok);
        assert(instance.dispatchGeneratedSignals(10000) == Result::Ok);
    };
    auto value = [&](std::size_t node) {
        auto result = std::array<double, 4>{};
        auto width = std::uint8_t{};
        assert(instance.valueComponents(ids[node].data(), result.data(), width) == Result::Ok);
        return result;
    };
    auto dispatch = [&](std::size_t node, double time) {
        assert(instance.dispatchSignal(ids[node].data(), time, 10000) == Result::Ok);
    };
    evaluate(0);
    evaluate(.5);
    assert(value(0)[0] == 0 && value(1)[0] == .5 && observed.arrivals == 0);
    dispatch(4, .5);
    assert(value(0)[0] == 0); // immutable phase selection during the current evaluation
    evaluate(.5);
    assert(value(0)[0] == 1 && value(1)[0] == 0);
    evaluate(2.75);
    assert(value(2)[0] == .25 && value(2)[1] == 2 && value(2)[2] == 2);
    dispatch(7, 2.75); // the two earlier boundaries do not satisfy this request
    evaluate(2.75);
    assert(observed.arrivals == 0);
    evaluate(3.5);
    assert(observed.arrivals == 1 && value(0)[0] == 1 && value(1)[0] == 3);
    evaluate(3.5);
    assert(value(0)[0] == 2 && value(1)[0] == 0);
    evaluate(100);
    assert(value(0)[0] == 2 && value(1)[0] == 96.5 && observed.arrivals == 1);
    assert(value(3)[2] == 3); // inactive Loop clock did not execute again
    dispatch(9, 100);
    evaluate(100);
    assert(value(0)[0] == 2 && value(1)[0] == 0); // same-phase reentry restarts only its clock
    dispatch(6, 100);
    evaluate(100);
    assert(value(0)[0] == 0 && value(1)[0] == 0);
    dispatch(4, 100);
    evaluate(100);
    assert(value(0)[0] == 1 && value(2)[2] == 0); // phase-local rewind disarms and resets Loop
    dispatch(7, 100);
    dispatch(8, 100);
    evaluate(101);
    assert(observed.arrivals == 1); // explicit reset also invalidates the previously armed request
    dispatch(7, 101);
    evaluate(102);
    assert(observed.arrivals == 2);
}

void authoredPreset()
{
    auto directory = std::getenv("LIBERAFX_LIFECYCLE_FIXTURE_DIR");
    if (!directory) return;
    auto file = std::ifstream(std::filesystem::path(directory) / "PhasePreset.lfxp", std::ios::binary);
    assert(file.good());
    auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    auto package = liberafx::SpawnablePackage{};
    assert(liberafx::loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    assert(package.templates.empty());
    auto phase = Id{}, time = Id{};
    auto found = 0u;
    auto count = package.parentBytecode.size() >= 16
        ? std::uint32_t{package.parentBytecode[8]} | (std::uint32_t{package.parentBytecode[9]} << 8) : 0;
    for (auto index = 0u; index < count; ++index)
    {
        auto current = package.parentBytecode.data() + 16 + index * 256;
        if (current[16] == 55) { std::memcpy(phase.data(), current, 16); ++found; }
        if (current[16] == 56) { std::memcpy(time.data(), current, 16); ++found; }
    }
    assert(found == 2);
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    assert(liberafx::SpawnableHost::create(std::move(package), {}, host) == Result::Ok);
    auto currentPhase = [&] {
        auto value = std::array<double, 4>{};
        auto width = std::uint8_t{};
        assert(host->rootValue(phase.data(), value.data(), width) == Result::Ok && width == 1);
        return value[0];
    };
    assert(host->advance(0, 0) == Result::Ok && currentPhase() == 0);
    assert(host->advance(1, 1) == Result::Ok);
    assert(host->advance(1.5, .5) == Result::Ok && currentPhase() == 1);
    assert(host->advance(4, 3) == Result::Ok);
    assert(host->advance(4.5, .5) == Result::Ok && currentPhase() == 2);
    assert(host->advance(5, .5) == Result::Ok);
    assert(host->advance(100, 95) == Result::Ok && currentPhase() == 2 && !host->rootFinished());
    auto value = std::array<double, 4>{};
    auto width = std::uint8_t{};
    assert(host->rootValue(time.data(), value.data(), width) == Result::Ok && value[0] == 96);
}

void authoredForce()
{
    auto directory = std::getenv("LIBERAFX_LIFECYCLE_FIXTURE_DIR");
    if (!directory) return;
    for (auto name : {"ForceCurrent", "ForceEffect"})
    {
        auto base = std::filesystem::path(directory) / name;
        auto packageFile = std::ifstream(base.string() + ".lfxp", std::ios::binary);
        assert(packageFile.good());
        auto bytes = std::vector<std::uint8_t>(
            std::istreambuf_iterator<char>(packageFile), std::istreambuf_iterator<char>());
        auto identities = std::ifstream(base.string() + ".ids", std::ios::binary);
        auto spawn = Id{}, childForce = Id{}, rootForce = Id{};
        identities.read(reinterpret_cast<char*>(spawn.data()), 16);
        identities.read(reinterpret_cast<char*>(childForce.data()), 16);
        identities.read(reinterpret_cast<char*>(rootForce.data()), 16);
        assert(identities.good());
        auto data = liberafx::SpawnablePackage{};
        assert(liberafx::loadSpawnablePackage(bytes.data(), bytes.size(), data) == Result::Ok);
        auto host = std::unique_ptr<liberafx::SpawnableHost>{};
        assert(liberafx::SpawnableHost::create(std::move(data), {}, host) == Result::Ok);
        assert(host->advance(0, 0) == Result::Ok);
        auto first = next(*host).instanceId;
        assert(host->dispatchSignal(spawn.data()) == Result::Ok);
        auto sibling = next(*host).instanceId;
        auto scope = liberafx::SpawnableScope{};
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        std::memcpy(scope.containerId, spawn.data(), 16);
        scope.instanceId = first;
        assert(host->notifyEndRequest(scope, childForce.data()) == Result::Ok);
        auto event = next(*host);
        assert(event.kind == liberafx::SpawnableHostEventKind::ForceTerminated);
        if (std::strcmp(name, "ForceCurrent") == 0)
        {
            assert(event.instanceId == first && host->activeCount() == 1 && !host->rootFinished());
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            assert(host->childValue(spawn.data(), first, childForce.data(), values.data(), width) == Result::InvalidHandle);
            assert(host->dispatchSignal(rootForce.data()) == Result::Ok && host->rootFinished());
            assert(next(*host).instanceId == 0);
        }
        else assert(event.instanceId == 0 && host->rootFinished());
        assert(first != sibling && host->activeCount() == 0);
        assert(!host->popEvent(event));
        assert(host->advance(100, 100) == Result::NotReady);
    }
}
}

int main()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    privatePlaybackRejectsUnservicedRetirement();
    privatePlaybackMaintainsRootAtFinish();
    privatePlaybackRejectsExternalCallbacks();
    privatePlaybackRejectsWrongThread();
    playbackGatesEventsUntilReconciled();
    playbackRejectsArbitraryTransaction();
    queueBackpressureIsNotTopologyMaintenance();
    failedReconciliationShutdownSuppressesEvents();
    quarantinedPlaybackPoolReset();
    privateCpuConsumerUsesOwnedHostAndSynchronousCopy();
    playbackInvalidatesForcedOwnerSlot();
    playbackPreflightsMultiStreamMaintenance();
    playbackRejectsInsufficientAggregateStreamCapacity();
    shortLivedChildJournal();
    strictCaptureInputExclusionAndEpochs();
    strictWorkerInputExclusion();
    strictWorkerEventExclusion();
    nonStrictWorkerEventBehavior();
    nonStrictCaptureKeepsInputBehavior();
    childForceAndPoolResetJournal();
    ordinaryBoundaryKeepsEventOrder();
    schedulerCursorClockAndOrderWithoutJournals();
    strictPendingPumpMatchesOrdinary();
    ordinarySiblingRetirementOrder();
    immediateDestroyRouteKeepsRetirementOrder();
    zeroDelayDestroyRouteUsesSameBoundary();
    rootDestroySpawnsOnceBeforeFinish();
    strictAutoEndMatchesOrdinaryWithoutJournals();
    privatePlaybackDoesNotPublishDelayedDestroy();
    privatePlaybackMultipleBarriersMatchImmediateRoute();
    privatePlaybackPreflightsEveryRetiringSystem();
    privatePlaybackQuarantinesAfterPartialBarrierCommit();
    privatePlaybackExcludesEffectWorldAndPoolReset();
    effectWorldReservationRejectsPlaybackDuringScheduling();
    atomicChildParameterUpdates();
    atomicChildCurveUpdates();
    scopedHost();
    pendingContinuationAndSameTick();
    backpressureAndEffect();
    poolBoundaryAndExpiry();
    poolDeferredAndSiblingSignals();
    singleInstancePhaseDispatch();
    authoredPhases();
    authoredPreset();
    authoredForce();
}
