#include "ProgramFixture.h"
#include "liberafx/LbCpuParticles.h"
#include "liberafx/LbSpawnableHost.h"
#include "liberafx/LbSpawnableHostPool.h"
#include "liberafx/LbCpuTopologyEvents.h"
#include "liberafx/internal/LbCpuRibbonParticleProfileInternal.h"
#include "liberafx/LbTopologySequential.h"
#include "../Core/LbCpuRibbonPlaybackInternal.h"
#include "../Core/LbCpuTopologyContinuationInternal.h"
#include "../Core/CpuParticles/LbCpuParticlesInternal.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <fstream>
#include <iterator>
#include <iostream>
#include <limits>

namespace liberafx::cpu_particle_tests {
using Bytes = std::vector<std::uint8_t>;

void topologyContinuationStorageTests()
{
    using Continuation = topology::detail::CpuTopologyContinuation;
    auto continuation = Continuation{};
    const auto clock = Continuation::Clock{3, 3, 1.5, 1.5, 0.5};
    assert(continuation.begin(1, 7, clock) == Result::Ok);
    auto advance = Continuation::Frame{};
    advance.phase = Continuation::Phase::Advance;
    advance.stage = 4;
    auto finish = Continuation::Frame{};
    finish.phase = Continuation::Phase::FinishChildren;
    finish.round = 2;
    finish.templateIndex = 3;
    finish.instanceIndex = 4;
    finish.instanceId = 99;
    finish.finalizedEarlier = true;
    assert(continuation.push(advance) == Result::Ok &&
        continuation.push(finish) == Result::Ok);
    auto ticket = std::uint64_t{};
    assert(continuation.suspend(ticket) == Result::Ok && ticket != 0 &&
        continuation.state() == Continuation::State::Paused);
    auto frame = Continuation::Frame{};
    assert(continuation.pop(frame) == Result::NotReady &&
        continuation.resume(2, 7, ticket, true, true) == Result::InvalidHandle &&
        continuation.resume(1, 8, ticket, true, true) == Result::InvalidHandle &&
        continuation.resume(1, 7, ticket, false, true) == Result::Busy &&
        continuation.resume(1, 7, ticket, true, false) == Result::NotReady &&
        continuation.frameCount() == 2);
    assert(continuation.resume(1, 7, ticket, true, true) == Result::Ok &&
        continuation.resume(1, 7, ticket, true, true) == Result::NotReady);
    assert(continuation.clock().requestedRealTime == 3 &&
        continuation.clock().requestedRealDelta == 3 &&
        continuation.clock().targetEffectTime == 1.5 &&
        continuation.clock().effectDelta == 1.5 &&
        continuation.clock().timeScale == 0.5);
    assert(continuation.pop(frame) == Result::Ok &&
        frame.phase == Continuation::Phase::FinishChildren &&
        frame.round == 2 && frame.templateIndex == 3 && frame.instanceIndex == 4 &&
        frame.instanceId == 99 && frame.finalizedEarlier);
    assert(continuation.complete() == Result::NotReady &&
        continuation.pop(frame) == Result::Ok && frame.phase == Continuation::Phase::Advance &&
        frame.stage == 4 && continuation.complete() == Result::Ok);

    assert(continuation.begin(1, 7, clock) == Result::Ok &&
        continuation.push(finish) == Result::Ok);
    auto nextTicket = std::uint64_t{};
    assert(continuation.suspend(nextTicket) == Result::Ok && nextTicket != ticket);
    continuation.cancel();
    assert(continuation.begin(1, 7, clock) == Result::Ok &&
        continuation.push(finish) == Result::Ok);
    auto replacementTicket = std::uint64_t{};
    assert(continuation.suspend(replacementTicket) == Result::Ok && replacementTicket != nextTicket &&
        continuation.resume(1, 7, nextTicket, true, true) == Result::InvalidHandle);
    continuation.cancel();

    assert(continuation.begin(1, 7, clock) == Result::Ok);
    for (auto index = std::size_t{}; index < Continuation::maxFrames; ++index)
    {
        assert(continuation.push(finish) == Result::Ok);
    }
    assert(continuation.push(finish) == Result::InsufficientWork &&
        continuation.frameCount() == Continuation::maxFrames &&
        continuation.state() == Continuation::State::Failed &&
        continuation.failure() == Result::InsufficientWork &&
        continuation.fail(Result::QueueRejected) == Result::InsufficientWork &&
        continuation.suspend(ticket) == Result::NotReady && ticket == 0);
    continuation.cancel();
    assert(continuation.begin(1, 7, clock) == Result::Ok &&
        continuation.fail(Result::QueueRejected) == Result::QueueRejected &&
        continuation.state() == Continuation::State::Failed &&
        continuation.resume(1, 7, replacementTicket, true, true) == Result::NotReady);
    continuation.cancel();
    auto invalidClock = clock;
    invalidClock.requestedRealTime = (std::numeric_limits<double>::quiet_NaN)();
    assert(continuation.begin(1, 7, invalidClock) == Result::InvalidArgument &&
        continuation.state() == Continuation::State::Idle);
}

auto emptyProgram() -> Bytes
{
    return runtime_test_fixture::promoteSimpleProgram(
        {'L', 'F', 'X', 'B', 2, 0, 1, 0, 0, 0, 0, 0, 96, 0, 0, 0});
}
void u32(Bytes& bytes, std::uint32_t value)
{
    for (auto index = 0u; index < 4; ++index)
    {
        bytes.push_back(static_cast<std::uint8_t>(value >> (index * 8)));
    }
}
void number(Bytes& bytes, double value)
{
    auto bits = std::uint64_t{};
    std::memcpy(&bits, &value, sizeof(bits));
    for (auto index = 0u; index < 8; ++index)
    {
        bytes.push_back(static_cast<std::uint8_t>(bits >> (index * 8)));
    }
}
auto payload(std::uint32_t capacity, std::uint32_t burst, double rate) -> Bytes
{
    auto bytes = Bytes{};
    u32(bytes, 2);
    u32(bytes, 1);
    bytes.resize(24, 0);
    bytes[8] = 1;
    u32(bytes, capacity);
    u32(bytes, 1234);
    u32(bytes, 32);
    number(bytes, rate);
    u32(bytes, burst);
    number(bytes, 0.0);
    bytes.resize(bytes.size() + 16, 0);
    u32(bytes, 0);
    u32(bytes, 0);
    for (auto stage = 0u; stage < 2; ++stage)
    {
        bytes.resize(bytes.size() + 16, 0);
        auto program = emptyProgram();
        u32(bytes, static_cast<std::uint32_t>(program.size()));
        bytes.insert(bytes.end(), program.begin(), program.end());
        u32(bytes, 0);
    }
    u32(bytes, 0);
    return bytes;
}
auto inlineJob(void*, Job job, void* context) noexcept -> bool
{
    job(context);
    return true;
}
void privateRibbonProfileTests()
{
    auto bytes = payload(8, 3, 0);
    auto world = std::unique_ptr<CpuParticleWorld>{};
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::Ok);
    assert(topology::internal::validateCpuRibbonParticleProfile(*world) == Result::Ok);

    // The effect-level emission source must not enter this restricted profile.
    bytes[56] = 9;
    auto linked = std::unique_ptr<CpuParticleWorld>{};
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, linked) == Result::Ok);
    assert(topology::internal::validateCpuRibbonParticleProfile(*linked) == Result::UnsupportedBinary);

    auto withRate = payload(8, 3, 0);
    withRate[0] = 3;
    withRate.insert(withRate.begin() + 80, 20, 0);
    withRate[80] = 1;
    auto rateWorld = std::unique_ptr<CpuParticleWorld>{};
    assert(CpuParticleWorld::create(withRate.data(), withRate.size(), nullptr, 0, rateWorld) == Result::Ok);
    assert(topology::internal::validateCpuRibbonParticleProfile(*rateWorld) == Result::UnsupportedBinary);

    auto withIo = payload(8, 3, 0);
    const auto ioOffset = std::size_t{100} + emptyProgram().size();
    withIo[ioOffset] = 1;
    auto io = Bytes{3};
    u32(io, 0);
    io.resize(io.size() + 16, 0);
    io[5] = 1;
    io.resize(io.size() + 16, 0);
    u32(io, 0);
    withIo.insert(withIo.begin() + ioOffset + 4, io.begin(), io.end());
    auto ioWorld = std::unique_ptr<CpuParticleWorld>{};
    assert(CpuParticleWorld::create(withIo.data(), withIo.size(), nullptr, 0, ioWorld) == Result::Ok);
    assert(topology::internal::validateCpuRibbonParticleProfile(*ioWorld) == Result::UnsupportedBinary);

    auto system = cpu_particle_detail::System{};
    system.emitterDefinitionBytes.push_back(1);
    assert(cpu_particle_detail::validatePrivateRibbonSystem(system) == Result::UnsupportedBinary);

    auto multiple = payload(4, 1, 0);
    auto second = payload(4, 1, 0);
    second[8] = 2;
    multiple[4] = 2;
    multiple.insert(multiple.end(), second.begin() + 8, second.end());
    auto multiWorld = std::unique_ptr<CpuParticleWorld>{};
    assert(CpuParticleWorld::create(multiple.data(), multiple.size(), nullptr, 0, multiWorld) == Result::Ok);
    assert(topology::internal::validateCpuRibbonParticleProfile(*multiWorld) == Result::UnsupportedBinary);
}
void poolTests()
{
    auto bytes = payload(8, 3, 0);
    auto world = std::unique_ptr<CpuParticleWorld>{};
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::Ok);
    auto programBytes = emptyProgram();
    auto program = Program{};
    assert(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    assert(root.initialize(program, work.data(), work.size()) == Result::Ok);
    assert(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    auto id = std::array<std::uint8_t, 16>{1};
    auto count = std::size_t{};
    assert(world->count(id.data(), count) == Result::Ok && count == 3);
    auto snapshot = CpuParticleSnapshot{};
    auto timing = CpuParticleTiming{};
    for (auto index = 0u; index < 3; ++index)
    {
        assert(world->at(id.data(), index, snapshot) == Result::Ok && snapshot.id == index + 1);
        assert(snapshot.color[3] == 1 && snapshot.size[0] == 1 && snapshot.position[0] == 0);
    }
    assert(world->advance(root, 0, true, {}) == Result::Ok && world->activeCount() == 3);
    assert(world->advance(root, 1, false, {}) == Result::Ok && world->activeCount() == 3);
    assert(world->timing(id.data(), 0, timing) == Result::Ok && timing.age == 1 && timing.life == 2);
    auto materialValues = std::array<LibraParticleMaterialValues, 3>{};
    auto materialWritten = std::size_t{};
    assert(world->readMaterial(id.data(), 0, materialValues.data(), materialValues.size(), materialWritten) == Result::Ok);
    assert(materialWritten == 3 && materialValues[0].standard[0] == .5f && materialValues[0].standard[1] == 1 && materialValues[0].standard[2] == 2);
    assert(materialValues[0].standard[3] != materialValues[1].standard[3] && materialValues[0].standard[3] >= 0 && materialValues[0].standard[3] <= 1);
    assert(materialValues[0].color[3] == 1 && materialValues[0].custom[15] == 0);
    auto repeatedMaterial = LibraParticleMaterialValues{};
    assert(world->readMaterial(id.data(), 0, &repeatedMaterial, 1, materialWritten) == Result::Ok && materialWritten == 1);
    assert(std::memcmp(&repeatedMaterial, &materialValues[0], sizeof(repeatedMaterial)) == 0);
    assert(world->readMaterial(id.data(), 4, &repeatedMaterial, 1, materialWritten) == Result::InvalidArgument && materialWritten == 0);
    assert(world->timing(id.data(), 3, timing) != Result::Ok);
    assert(world->advance(root, 2, false, {}) == Result::Ok && world->activeCount() == 0);
    assert(world->advance(root, 1, true, {}) == Result::InvalidArgument);
    bytes = payload(2, 0, 3);
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    assert(world->advance(root, 1, true, {}) == Result::InsufficientWork);
    assert(world->activeCount() == 0); // Emission is rejected, not silently truncated.
    bytes[0] = 1;
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::InvalidBinary);
    bytes[0] = 3;
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::InvalidBinary);
    bytes = payload(2, 0, 3);
    bytes.pop_back();
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::InvalidBinary);
}

void lifecycleJournalTests()
{
    const auto id = std::array<std::uint8_t, 16>{1};
    auto programBytes = emptyProgram();
    auto program = Program{};
    assert(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    assert(root.initialize(program, work.data(), work.size()) == Result::Ok);
    assert(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);
    auto bytes = payload(8, 3, 0);
    auto world = std::unique_ptr<CpuParticleWorld>{};
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world, false) == Result::Ok);
    auto control = std::unique_ptr<CpuParticleWorld>{};
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, control, false) == Result::Ok);
    auto events = std::array<CpuParticleLifecycleEvent, 16>{};
    auto written = std::size_t{99};
    auto anyPending = true;
    assert(world->lifecycleJournalsPending(anyPending) == Result::NotReady && !anyPending);
    assert(world->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::NotReady && written == 0);
    assert(world->enableLifecycleJournal(id.data(), 16) == Result::Ok);
    assert(world->enableLifecycleJournal(id.data(), 16) == Result::InvalidArgument);
    assert(world->drainLifecycleJournal(id.data(), nullptr, 0, written) == Result::Ok && written == 0);
    assert(world->lifecycleJournalsPending(anyPending) == Result::Ok && !anyPending);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    assert(world->lifecycleJournalsPending(anyPending) == Result::Ok && anyPending);
    assert(control->advance(root, 0, true, {}) == Result::Ok);
    assert(world->activeCount() == control->activeCount());
    for (auto index = std::size_t{}; index < world->activeCount(); ++index)
    {
        auto actual = CpuParticleSnapshot{};
        auto expected = CpuParticleSnapshot{};
        assert(world->at(id.data(), index, actual) == Result::Ok);
        assert(control->at(id.data(), index, expected) == Result::Ok);
        assert(std::memcmp(&actual, &expected, sizeof(actual)) == 0);
    }
    auto actualEvent = CpuParticleEvent{};
    auto expectedEvent = CpuParticleEvent{};
    assert(world->popEvent(actualEvent) == control->popEvent(expectedEvent));
    events[0].particleId = 999;
    assert(world->drainLifecycleJournal(id.data(), events.data(), 2, written) == Result::InsufficientWork &&
        written == 0 && events[0].particleId == 999);
    auto pending = std::size_t{};
    assert(world->lifecycleJournalStatus(id.data(), pending) == Result::Ok && pending == 3);
    assert(world->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::Ok && written == 3);
    assert(world->lifecycleJournalsPending(anyPending) == Result::Ok && !anyPending);
    for (auto index = 0u; index < 3; ++index)
    {
        assert(events[index].kind == CpuParticleLifecycleKind::Birth && events[index].particleId == index + 1);
        assert(events[index].position[0] == 0 && events[index].position[1] == 0 && events[index].position[2] == 0);
    }
    assert(world->drainLifecycleJournal(id.data(), nullptr, 0, written) == Result::Ok && written == 0);
    assert(world->advance(root, 2, false, {}) == Result::Ok);
    assert(world->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::Ok && written == 3);
    for (auto index = 0u; index < 3; ++index)
    {
        assert(events[index].kind == CpuParticleLifecycleKind::Death && events[index].particleId == index + 1);
    }
    assert(world->enableLifecycleJournal(id.data(), 4) == Result::NotReady);
    world->clear();
    assert(world->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::NotReady && written == 0);
    assert(world->advance(root, 3, true, {}) == Result::NotReady && world->activeCount() == 0);
    assert(world->resetForPoolReuse() == Result::Ok);
    assert(world->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::NotReady);
    assert(world->enableLifecycleJournal(id.data(), 2) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::InsufficientWork);
    assert(world->activeCount() == 3); // Simulation is not rolled back.
    assert(world->lifecycleJournalStatus(id.data(), pending) == Result::InsufficientWork && pending == 0);
    assert(world->lifecycleJournalsPending(anyPending) == Result::InsufficientWork && !anyPending);
    events[0].particleId = 999;
    assert(world->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::InsufficientWork &&
        written == 0 && events[0].particleId == 999);
    assert(world->advance(root, 1, false, {}) == Result::InsufficientWork && world->activeCount() == 3);
    assert(world->resetForPoolReuse() == Result::Ok);
    assert(world->enableLifecycleJournal(id.data(), 16) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    assert(world->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::Ok &&
        written == 3 && events[0].particleId == 1);

    // A later failure after an earlier death invalidates even the previously
    // committed but undrained history rather than presenting a partial step.
    bytes = payload(2, 1, 2);
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world, false) == Result::Ok);
    assert(world->enableLifecycleJournal(id.data(), 16) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    assert(world->advance(root, 2, true, {}) == Result::InsufficientWork);
    events[0].particleId = 999;
    assert(world->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::InsufficientWork &&
        written == 0 && events[0].particleId == 999);

    // A failure in a different system invalidates all enabled journals,
    // including events staged by an earlier system in the same world call.
    auto first = payload(2, 1, 0);
    auto second = payload(2, 1, 2);
    second[8] = 2;
    first[4] = 2;
    first.insert(first.end(), second.begin() + 8, second.end());
    const auto secondId = std::array<std::uint8_t, 16>{2};
    assert(CpuParticleWorld::create(first.data(), first.size(), nullptr, 0, world, false) == Result::Ok);
    assert(world->enableLifecycleJournal(id.data(), 16) == Result::Ok);
    assert(world->enableLifecycleJournal(secondId.data(), 16) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    assert(world->advance(root, 2, true, {}) == Result::InsufficientWork);
    assert(world->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::InsufficientWork && written == 0);
    assert(world->drainLifecycleJournal(secondId.data(), events.data(), events.size(), written) == Result::InsufficientWork && written == 0);

    bytes = payload(2, 1, 0);
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world, false) == Result::Ok);
    assert(world->enableLifecycleJournal(id.data(), 0) == Result::Ok);
    assert(world->drainLifecycleJournal(id.data(), nullptr, 0, written) == Result::Ok && written == 0);
    assert(world->advance(root, 0, true, {}) == Result::InsufficientWork);
    assert(world->drainLifecycleJournal(id.data(), nullptr, 0, written) == Result::InsufficientWork && written == 0);

    // Warmup contains multiple substeps, including births that die before
    // the first externally visible snapshot.
    bytes = payload(8, 1, 2);
    auto encodedWarmup = Bytes{};
    number(encodedWarmup, 4.0);
    std::copy(encodedWarmup.begin(), encodedWarmup.end(), bytes.begin() + 48);
    auto overflowWorld = std::unique_ptr<CpuParticleWorld>{};
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, overflowWorld, false) == Result::Ok);
    assert(overflowWorld->enableLifecycleJournal(id.data(), 1) == Result::Ok);
    assert(overflowWorld->advance(root, 0, true, {}) == Result::InsufficientWork);
    assert(overflowWorld->lifecycleJournalStatus(id.data(), pending) == Result::InsufficientWork && pending == 0);
    events[0].particleId = 999;
    assert(overflowWorld->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::InsufficientWork &&
        written == 0 && events[0].particleId == 999);
    const auto overflowLive = overflowWorld->activeCount();
    assert(overflowLive > 0);
    assert(overflowWorld->advance(root, 1, true, {}) == Result::InsufficientWork &&
        overflowWorld->activeCount() == overflowLive);
    overflowWorld->clear();
    assert(overflowWorld->lifecycleJournalStatus(id.data(), pending) == Result::NotReady && pending == 0);
    assert(overflowWorld->advance(root, 1, true, {}) == Result::NotReady);
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world, false) == Result::Ok);
    assert(world->enableLifecycleJournal(id.data(), 64) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    auto warmEvents = std::array<CpuParticleLifecycleEvent, 64>{};
    assert(world->drainLifecycleJournal(id.data(), warmEvents.data(), warmEvents.size(), written) == Result::Ok);
    auto live = std::array<bool, 64>{};
    auto birthPredecessor = std::array<std::uint64_t, 64>{};
    auto lastBirth = std::uint64_t{};
    auto deaths = std::size_t{};
    for (auto index = std::size_t{}; index < written; ++index)
    {
        const auto& event = warmEvents[index];
        assert(event.particleId > 0 && event.particleId < live.size());
        if (event.kind == CpuParticleLifecycleKind::Birth)
        {
            assert(event.particleId > lastBirth && !live[event.particleId]);
            // A dead tail starts a new segment, never an older live tail.
            birthPredecessor[event.particleId] = live[lastBirth] ? lastBirth : 0;
            lastBirth = event.particleId;
            live[event.particleId] = true;
        }
        else
        {
            assert(live[event.particleId]);
            live[event.particleId] = false;
            ++deaths;
        }
    }
    assert(deaths > 0 && std::count(live.begin(), live.end(), true) == world->activeCount());
    auto domain = topology::NodeRef{};
    domain.scope = 1;
    domain.generation = 1;
    std::copy(id.begin(), id.end(), domain.system);
    auto sequentialEvents = std::array<topology::SequentialEvent, 64>{};
    auto convertedCount = std::size_t{};
    assert(topology::convertCpuTopologyEvents(domain, warmEvents.data(), written,
        sequentialEvents.data(), sequentialEvents.size(), convertedCount) == Result::Ok);
    assert(convertedCount == written);
    auto finalNodes = std::array<topology::Node, 8>{};
    auto finalCount = std::size_t{};
    assert(world->topologySnapshot(id.data(), domain, finalNodes.data(), finalNodes.size(), finalCount) == Result::Ok);
    auto prior = topology::SequentialState{};
    assert(topology::resetSequential(domain, 1, prior) == Result::Ok);
    auto nextNodes = std::array<topology::Node, 8>{};
    auto nextEdges = std::array<topology::Edge, 8>{};
    auto tails = std::array<topology::SequentialTail, 1>{};
    auto next = topology::SequentialState{};
    const auto storage = topology::SequentialStorage{nextNodes.data(), nextNodes.size(), nextEdges.data(),
        nextEdges.size(), tails.data(), tails.size()};
    assert(topology::updateSequential(prior, sequentialEvents.data(), convertedCount, finalNodes.data(), finalCount,
        storage, next) == Result::Ok);
    assert(next.view.nodeCount == finalCount && next.view.nodeCount == world->activeCount());
    auto expectedEdges = std::size_t{};
    for (auto index = std::size_t{}; index < next.view.nodeCount; ++index)
    {
        const auto particle = next.view.nodes[index].ref.particle;
        assert(particle < live.size() && live[particle]);
        assert(topology::compare(next.view.nodes[index].ref, finalNodes[index].ref) == 0);
        const auto predecessor = birthPredecessor[particle];
        if (predecessor && live[predecessor])
        {
            ++expectedEdges;
            auto matches = std::size_t{};
            for (auto edgeIndex = std::size_t{}; edgeIndex < next.view.edgeCount; ++edgeIndex)
            {
                const auto& edge = next.view.edges[edgeIndex];
                if (edge.sourceRef.particle == predecessor && edge.targetRef.particle == particle)
                {
                    ++matches;
                }
            }
            assert(matches == 1);
        }
    }
    assert(next.view.edgeCount == expectedEdges);
    for (auto index = std::size_t{}; index < next.view.edgeCount; ++index)
    {
        const auto& edge = next.view.edges[index];
        assert(edge.source < next.view.nodeCount && edge.target < next.view.nodeCount);
        const auto& source = next.view.nodes[edge.source].ref;
        const auto& target = next.view.nodes[edge.target].ref;
        assert(topology::compare(source, edge.sourceRef) == 0 && topology::compare(target, edge.targetRef) == 0);
        assert(live[source.particle] && live[target.particle]);
        assert(birthPredecessor[target.particle] == source.particle);
    }

    // Test-only malformed batch command injects a non-finite spawn position
    // after a previous committed event. Normal compiled plans validate inputs.
    bytes = payload(4, 1, 1);
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world, false) == Result::Ok);
    assert(world->enableLifecycleJournal(id.data(), 8) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    auto descriptorCount = std::size_t{};
    const auto descriptors = world->signalDescriptors(descriptorCount);
    assert(descriptorCount == 1 && descriptors && descriptors[0].context);
    auto callback = static_cast<cpu_particle_detail::Callback*>(descriptors[0].context);
    auto system = callback->system;
    assert(system && system->id == id);
    auto setPosition = cpu_particle_detail::BatchInstruction{};
    setPosition.op = cpu_particle_detail::BatchOp::SetPosition;
    setPosition.inputs[0] = 0x8000;
    system->spawnBatch.constants = {std::numeric_limits<double>::infinity(), 0, 0, 0};
    system->spawnBatch.commands.push_back(setPosition);
    system->spawnBatch.enabled = true;
    system->updateBatch.enabled = true;
    assert(world->advance(root, 1, true, {}) == Result::NonFinite);
    assert(world->lifecycleJournalStatus(id.data(), pending) == Result::NonFinite && pending == 0);
    events[0].particleId = 999;
    assert(world->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::NonFinite &&
        written == 0 && events[0].particleId == 999);
    const auto nonFiniteLive = world->activeCount();
    assert(nonFiniteLive == 2);
    assert(world->advance(root, 2, true, {}) == Result::NonFinite && world->activeCount() == nonFiniteLive);
    world->clear();
    assert(world->lifecycleJournalStatus(id.data(), pending) == Result::NotReady);
    assert(world->advance(root, 2, true, {}) == Result::NotReady);
    assert(world->resetForPoolReuse() == Result::Ok);
    assert(world->enableLifecycleJournal(id.data(), 8) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    assert(world->drainLifecycleJournal(id.data(), events.data(), events.size(), written) == Result::Ok &&
        written == 1 && events[0].particleId == 1);
}

void lifecycleJournalBatchTests()
{
    using namespace cpu_particle_detail;
    auto programBytes = emptyProgram();
    auto program = Program{};
    assert(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    assert(root.initialize(program, work.data(), work.size()) == Result::Ok);
    assert(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);
    const auto makeSystem = [] {
        auto bytes = payload(4, 3, 0);
        auto systems = std::vector<std::unique_ptr<System>>{};
        assert(parse(bytes.data(), bytes.size(), systems) == Result::Ok);
        auto system = std::move(systems[0]);
        assert(system->initialize(nullptr, 0, false) == Result::Ok);
        system->lifecycleJournal.events.resize(16);
        system->lifecycleJournal.enabled = true;
        // Empty VMs let the deliberately malformed test-only batch plan
        // replay successfully via the same scalar fallback as a real plan.
        system->sharedSpawn = std::make_unique<Instance>();
        system->sharedUpdate = std::make_unique<Instance>();
        system->sharedSpawnWork.allocate(system->stages[0].workStride, system->stages[0].program.workAlignment());
        system->sharedUpdateWork.allocate(system->stages[1].workStride, system->stages[1].program.workAlignment());
        assert(system->sharedSpawn->initialize(system->stages[0].program,
            static_cast<double*>(system->sharedSpawnWork.data), system->stages[0].workStride / sizeof(double)) == Result::Ok);
        assert(system->sharedUpdate->initialize(system->stages[1].program,
            static_cast<double*>(system->sharedUpdateWork.data), system->stages[1].workStride / sizeof(double)) == Result::Ok);
        system->spawnBatch.enabled = true;
        system->updateBatch.enabled = true;
        return system;
    };
    auto system = makeSystem();
    auto invalidValue = BatchInstruction{};
    invalidValue.op = BatchOp::SetLife; // Only valid as a command, not a value.
    invalidValue.width = 1;
    system->spawnBatch.values.push_back(invalidValue);
    assert(system->tick(root, 0, true, {}) == Result::Ok);
    assert(!system->spawnBatch.enabled && system->lifecycleJournal.used == 3);
    for (auto index = 0u; index < 3; ++index)
    {
        const auto& event = system->lifecycleJournal.events[index];
        assert(event.kind == CpuParticleLifecycleKind::Birth && event.particleId == index + 1);
    }

    system = makeSystem();
    auto setLife = BatchInstruction{};
    setLife.op = BatchOp::SetLife;
    setLife.inputs[0] = 0x8000;
    system->spawnBatch.constants = {0, 0, 0, 0};
    system->spawnBatch.commands.push_back(setLife);
    assert(system->tick(root, 0, true, {}) == Result::Ok && system->live == 0);
    assert(system->lifecycleJournal.used == 6);
    for (auto index = 0u; index < 3; ++index)
    {
        const auto& birth = system->lifecycleJournal.events[index * 2];
        const auto& death = system->lifecycleJournal.events[index * 2 + 1];
        assert(birth.kind == CpuParticleLifecycleKind::Birth && birth.particleId == index + 1);
        assert(death.kind == CpuParticleLifecycleKind::Death && death.particleId == birth.particleId);
    }

    system = makeSystem();
    system->updateBatch.constants = {0, 0, 0, 0};
    system->updateBatch.commands.push_back(setLife);
    assert(system->tick(root, 0, true, {}) == Result::Ok && system->live == 0);
    assert(system->lifecycleJournal.used == 6);
    for (auto index = 0u; index < 3; ++index)
    {
        assert(system->lifecycleJournal.events[index * 2].kind == CpuParticleLifecycleKind::Birth);
        assert(system->lifecycleJournal.events[index * 2 + 1].kind == CpuParticleLifecycleKind::Death);
        assert(system->lifecycleJournal.events[index * 2].particleId ==
            system->lifecycleJournal.events[index * 2 + 1].particleId);
    }

    system = makeSystem();
    system->spawnBatch.enabled = false;
    assert(system->tick(root, 0, true, {}) == Result::Ok && system->live == 3);
    auto setAge = BatchInstruction{};
    setAge.op = BatchOp::SetAge;
    setAge.inputs[0] = 0x8000;
    system->updateBatch.constants = {2, 0, 0, 0};
    system->updateBatch.commands.push_back(setAge);
    assert(system->tick(root, 1, false, {}) == Result::Ok && system->live == 0);
    assert(system->lifecycleJournal.used == 6);
    for (auto index = 0u; index < 3; ++index)
    {
        const auto& death = system->lifecycleJournal.events[index + 3];
        assert(death.kind == CpuParticleLifecycleKind::Death && death.particleId == index + 1);
    }

    system = makeSystem();
    assert(system->tick(root, 0, true, {}) == Result::Ok);
    system->particleData.life[0] = 0.5;
    system->updateBatch.values.push_back(invalidValue);
    assert(system->tick(root, 1, false, {}) == Result::Ok && !system->updateBatch.enabled);
    assert(system->lifecycleJournal.used == 4 &&
        system->lifecycleJournal.events[3].kind == CpuParticleLifecycleKind::Death &&
        system->lifecycleJournal.events[3].particleId == 1);
    assert(system->tick(root, 2, false, {}) == Result::Ok && system->live == 0);
    assert(system->lifecycleJournal.used == 6 &&
        system->lifecycleJournal.events[4].particleId == 2 &&
        system->lifecycleJournal.events[5].particleId == 3);
}

void lifecycleJournalMixedDeathTests()
{
    using namespace cpu_particle_detail;
    // One real Update entry -> SetLife(0.5). The same valid program is used
    // by the scalar VM and the compiled batch plan.
    auto legacy = Bytes(16 + 3 * 256, 0);
    std::memcpy(legacy.data(), "LFXB", 4);
    legacy[4] = 3;
    legacy[6] = 1;
    legacy[8] = 3;
    legacy[13] = 1;
    auto constant = std::size_t{16};
    legacy[constant] = 1;
    legacy[constant + 16] = 1;
    legacy[constant + 17] = 1;
    runtime_test_fixture::put32(legacy, constant + 24, UINT32_MAX);
    runtime_test_fixture::put32(legacy, constant + 28, UINT32_MAX);
    const auto value = 0.5;
    std::memcpy(legacy.data() + constant + 32, &value, sizeof(value));
    auto descriptors = std::array<CustomNodeDescriptor, 2>{};
    for (auto index = 0u; index < 2; ++index)
    {
        const auto offset = std::size_t{16 + (index + 1) * 256};
        const auto type = typeId(index == 0 ? 5 : 0x24);
        legacy[offset] = static_cast<std::uint8_t>(index + 2);
        legacy[offset + 16] = 41;
        legacy[offset + 18] = index == 0 ? 0 : 1;
        legacy[offset + 19] = 1;
        std::copy(type.begin(), type.end(), legacy.begin() + offset + 24);
        runtime_test_fixture::put32(legacy, offset + 40, 1);
        for (auto input = 0u; input < 4; ++input)
        {
            runtime_test_fixture::put32(legacy, offset + 48 + input * 8, UINT32_MAX);
            runtime_test_fixture::put32(legacy, offset + 208 + input * 4, UINT32_MAX);
        }
        std::copy(type.begin(), type.end(), descriptors[index].typeId);
        descriptors[index].abiVersion = 1;
        descriptors[index].execution = CustomExecution::Signal;
        descriptors[index].branchCount = 1;
    }
    descriptors[1].inputCount = 1;
    descriptors[1].inputWidths[0] = 1;
    const auto entry = std::size_t{16 + 256};
    const auto command = std::size_t{16 + 2 * 256};
    runtime_test_fixture::put32(legacy, entry + 208, 2);
    runtime_test_fixture::put32(legacy, command + 48, 0);
    legacy[command + 52] = 1;
    const auto updateBytes = runtime_test_fixture::promoteSimpleProgram(
        legacy, descriptors.data(), descriptors.size());
    const auto makeSystem = [&](bool batching) {
        const auto bytes = payload(4, 3, 1);
        auto systems = std::vector<std::unique_ptr<System>>{};
        assert(parse(bytes.data(), bytes.size(), systems) == Result::Ok);
        auto system = std::move(systems[0]);
        system->stages[1].bytes = updateBytes;
        system->stages[1].entry[0] = 2;
        assert(system->initialize(nullptr, 0, batching) == Result::Ok);
        assert(system->updateBatch.enabled == batching);
        system->lifecycleJournal.events.resize(16);
        system->lifecycleJournal.enabled = true;
        return system;
    };
    auto programBytes = emptyProgram();
    auto program = Program{};
    assert(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    assert(root.initialize(program, work.data(), work.size()) == Result::Ok);
    assert(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);
    auto scalar = makeSystem(false);
    auto batch = makeSystem(true);
    const auto advance = [&](System& system) {
        assert(system.tick(root, 0, true, {}) == Result::Ok && system.live == 3);
        system.particleData.life[0] = 3;   // Dies in the Update command.
        system.particleData.life[1] = 0.5; // Dies during the age gather.
        system.particleData.life[2] = 3;   // Dies in the Update command.
        assert(system.tick(root, 1, true, {}) == Result::Ok && system.live == 1);
        assert(system.lifecycleJournal.used == 7);
        auto deathSet = std::array<bool, 4>{};
        for (auto index = 0u; index < 3; ++index)
        {
            const auto& birth = system.lifecycleJournal.events[index];
            assert(birth.kind == CpuParticleLifecycleKind::Birth && birth.particleId == index + 1);
            const auto& death = system.lifecycleJournal.events[index + 3];
            assert(death.kind == CpuParticleLifecycleKind::Death && death.particleId >= 1 && death.particleId <= 3);
            assert(!deathSet[death.particleId]);
            deathSet[death.particleId] = true;
        }
        const auto& nextBirth = system.lifecycleJournal.events[6];
        assert(nextBirth.kind == CpuParticleLifecycleKind::Birth && nextBirth.particleId == 4);
        return deathSet;
    };
    const auto scalarDeaths = advance(*scalar);
    const auto batchDeaths = advance(*batch);
    assert(batch->updateBatch.enabled); // Do not pass by scalar fallback alone.
    assert(scalarDeaths == batchDeaths && scalarDeaths[1] && scalarDeaths[2] && scalarDeaths[3]);
}

void lifecycleJournalEnableAllTests()
{
    const auto id = std::array<std::uint8_t, 16>{1};
    const auto secondId = std::array<std::uint8_t, 16>{2};
    auto bytes = payload(4, 1, 0);
    auto second = payload(4, 1, 0);
    second[8] = 2;
    bytes[4] = 2;
    bytes.insert(bytes.end(), second.begin() + 8, second.end());
    auto world = std::unique_ptr<CpuParticleWorld>{};
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world, false) == Result::Ok);
    assert(world->lifecycleJournalsStatus() == Result::NotReady);
    assert(world->enableAllLifecycleJournals((std::numeric_limits<std::size_t>::max)()) == Result::InsufficientWork);
    auto pending = std::size_t{99};
    assert(world->lifecycleJournalStatus(id.data(), pending) == Result::NotReady && pending == 0);
    assert(world->lifecycleJournalStatus(secondId.data(), pending) == Result::NotReady);
    assert(world->enableAllLifecycleJournals(8) == Result::Ok);
    assert(world->lifecycleJournalsStatus() == Result::Ok);
    assert(world->enableAllLifecycleJournals(8) == Result::InvalidArgument);
    auto count = std::size_t{};
    const auto descriptors = world->signalDescriptors(count);
    assert(count == 2);
    auto firstSystem = static_cast<cpu_particle_detail::Callback*>(descriptors[0].context)->system;
    auto secondSystem = static_cast<cpu_particle_detail::Callback*>(descriptors[1].context)->system;
    const auto firstStorage = firstSystem->lifecycleJournal.events.data();
    const auto secondStorage = secondSystem->lifecycleJournal.events.data();
    auto programBytes = emptyProgram();
    auto program = Program{};
    assert(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    assert(root.initialize(program, work.data(), work.size()) == Result::Ok);
    assert(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    assert(world->enableAllLifecycleJournals(8) == Result::NotReady);
    assert(world->resetForPoolReuse() == Result::Ok);
    assert(world->lifecycleJournalsStatus() == Result::NotReady);
    assert(firstSystem->lifecycleJournal.events.capacity() >= 8 && secondSystem->lifecycleJournal.events.capacity() >= 8);
    const auto firstCapacity = firstSystem->lifecycleJournal.events.capacity();
    const auto secondCapacity = secondSystem->lifecycleJournal.events.capacity();
    assert(world->enableAllLifecycleJournals((std::numeric_limits<std::size_t>::max)()) == Result::InsufficientWork);
    assert(firstSystem->lifecycleJournal.events.data() == firstStorage &&
        secondSystem->lifecycleJournal.events.data() == secondStorage);
    assert(firstSystem->lifecycleJournal.events.capacity() == firstCapacity &&
        secondSystem->lifecycleJournal.events.capacity() == secondCapacity);
    assert(firstSystem->lifecycleJournal.events.empty() && secondSystem->lifecycleJournal.events.empty());
    assert(world->lifecycleJournalsStatus() == Result::NotReady);
    assert(world->lifecycleJournalStatus(id.data(), pending) == Result::NotReady && pending == 0);
    assert(world->lifecycleJournalStatus(secondId.data(), pending) == Result::NotReady && pending == 0);
    assert(world->enableAllLifecycleJournals(8) == Result::Ok);
    assert(firstSystem->lifecycleJournal.events.data() == firstStorage &&
        secondSystem->lifecycleJournal.events.data() == secondStorage);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    assert(world->lifecycleJournalStatus(id.data(), pending) == Result::Ok && pending == 1);
    world->clear();
    assert(world->lifecycleJournalsStatus() == Result::NotReady);
    assert(world->enableAllLifecycleJournals(8) == Result::NotReady);
    assert(world->enableLifecycleJournal(id.data(), 8) == Result::NotReady);
    assert(world->advance(root, 1, true, {}) == Result::NotReady);
    assert(world->resetForPoolReuse() == Result::Ok);
    assert(world->enableLifecycleJournal(id.data(), 8) == Result::Ok);
    assert(world->lifecycleJournalsStatus() == Result::NotReady);
    assert(world->lifecycleJournalStatus(id.data(), pending) == Result::Ok && pending == 0);
    assert(firstSystem->lifecycleJournal.events.data() == firstStorage);
    assert(world->enableAllLifecycleJournals(4) == Result::InvalidArgument);
    assert(world->lifecycleJournalStatus(secondId.data(), pending) == Result::NotReady);
    assert(world->enableLifecycleJournal(secondId.data(), 0) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::InsufficientWork);
    assert(world->lifecycleJournalsStatus() == Result::InsufficientWork);
    assert(world->enableAllLifecycleJournals(8) == Result::NotReady);
    assert(world->resetForPoolReuse() == Result::Ok);
    assert(world->lifecycleJournalsStatus() == Result::NotReady);
    assert(world->enableAllLifecycleJournals(8) == Result::Ok);
    assert(world->lifecycleJournalsStatus() == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    auto events = std::array<CpuParticleLifecycleEvent, 8>{};
    auto written = std::size_t{};
    for (const auto& systemId : {id, secondId})
    {
        assert(world->drainLifecycleJournal(systemId.data(), events.data(), events.size(), written) == Result::Ok &&
            written == 1 && events[0].kind == CpuParticleLifecycleKind::Birth && events[0].particleId == 1);
    }

    // Both systems commit their complete warmup histories in one world call,
    // not only the last system's records. Different bursts distinguish them.
    auto warmup = Bytes{};
    number(warmup, 4.0);
    bytes = payload(8, 1, 2);
    second = payload(8, 2, 2);
    second[8] = 2;
    std::copy(warmup.begin(), warmup.end(), bytes.begin() + 48);
    std::copy(warmup.begin(), warmup.end(), second.begin() + 48);
    bytes[4] = 2;
    bytes.insert(bytes.end(), second.begin() + 8, second.end());
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world, false) == Result::Ok);
    assert(world->enableAllLifecycleJournals(64) == Result::Ok);
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    assert(world->lifecycleJournalsStatus() == Result::Ok);
    auto warmEvents = std::array<CpuParticleLifecycleEvent, 64>{};
    auto firstEventCount = std::size_t{};
    auto totalLive = std::size_t{};
    for (const auto& systemId : {id, secondId})
    {
        assert(world->lifecycleJournalStatus(systemId.data(), pending) == Result::Ok && pending > 0);
        assert(world->drainLifecycleJournal(systemId.data(), warmEvents.data(), warmEvents.size(), written) == Result::Ok &&
            written == pending);
        auto alive = std::array<bool, 64>{};
        auto births = std::uint64_t{};
        auto deaths = std::size_t{};
        for (auto index = std::size_t{}; index < written; ++index)
        {
            const auto& event = warmEvents[index];
            assert(event.particleId > 0 && event.particleId < alive.size());
            if (event.kind == CpuParticleLifecycleKind::Birth)
            {
                assert(event.particleId == births + 1 && !alive[event.particleId]);
                ++births;
                alive[event.particleId] = true;
            }
            else
            {
                assert(event.kind == CpuParticleLifecycleKind::Death && alive[event.particleId]);
                alive[event.particleId] = false;
                ++deaths;
            }
        }
        auto liveCount = std::size_t{};
        assert(world->count(systemId.data(), liveCount) == Result::Ok);
        assert(deaths > 0 && std::count(alive.begin(), alive.end(), true) == liveCount);
        totalLive += liveCount;
        if (systemId == id)
        {
            firstEventCount = written;
            assert(world->lifecycleJournalStatus(secondId.data(), pending) == Result::Ok && pending > 0);
        }
        else
        {
            assert(written == firstEventCount + 2); // One extra birth and death.
        }
        assert(world->lifecycleJournalStatus(systemId.data(), pending) == Result::Ok && pending == 0);
    }
    assert(totalLive == world->activeCount());

    assert(CpuParticleWorld::create(nullptr, 0, nullptr, 0, world) == Result::Ok);
    assert(world->lifecycleJournalsStatus() == Result::Ok);
    assert(world->enableAllLifecycleJournals(8) == Result::Ok);
}

void topologyWorldAndHostTests()
{
    auto systemId = std::array<std::uint8_t, 16>{1};
    auto identity = topology::NodeRef{};
    identity.scope = 31;
    identity.generation = 1;
    std::copy(systemId.begin(), systemId.end(), identity.system);
    auto bytes = payload(3, 1, 1);
    auto world = std::unique_ptr<CpuParticleWorld>{};
    assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::Ok);
    auto programBytes = emptyProgram();
    auto program = Program{};
    assert(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    assert(root.initialize(program, work.data(), work.size()) == Result::Ok);
    assert(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);
    auto nodes = std::array<topology::Node, 3>{};
    auto oldNodes = std::array<topology::Node, 3>{};
    auto edges = std::array<topology::Edge, 2>{};
    auto scratch = std::array<std::size_t, 3>{};
    auto written = std::size_t{};
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    assert(world->topologySnapshot(systemId.data(), identity, nodes.data(), 0, written) == Result::InsufficientWork && written == 0);
    assert(world->advance(root, 1, true, {}) == Result::Ok);
    assert(world->topologySnapshot(systemId.data(), identity, oldNodes.data(), oldNodes.size(), written) == Result::Ok && written == 2);
    for (auto index = std::size_t{}; index < written; ++index)
    {
        auto particle = CpuParticleSnapshot{};
        assert(world->at(systemId.data(), index, particle) == Result::Ok &&
            oldNodes[index].ref.particle == particle.id);
        for (auto axis = 0u; axis < 3; ++axis)
        {
            assert(oldNodes[index].position[axis] == particle.position[axis]);
        }
    }
    auto edgeCount = std::size_t{};
    assert(topology::buildSequential(oldNodes.data(), written, scratch.data(), scratch.size(),
        edges.data(), edges.size(), edgeCount, 1, true) == Result::Ok && edgeCount == 1);
    assert(world->advance(root, 2, true, {}) == Result::Ok);
    auto slotFirst = CpuParticleSnapshot{};
    assert(world->at(systemId.data(), 0, slotFirst) == Result::Ok && slotFirst.id == 3);
    assert(world->topologySnapshot(systemId.data(), identity, nodes.data(), nodes.size(), written) == Result::Ok && written == 2);
    assert(nodes[0].ref.particle == 2 && nodes[1].ref.particle == 3);
    assert(nodes[1].ref.particle == slotFirst.id);
    for (auto axis = 0u; axis < 3; ++axis)
    {
        assert(nodes[1].position[axis] == slotFirst.position[axis]);
    }
    assert(topology::validate({nodes.data(), written, edges.data(), edgeCount}) == Result::InvalidHandle);
    assert(world->resetForPoolReuse() == Result::Ok);
    ++identity.generation;
    assert(world->advance(root, 0, true, {}) == Result::Ok);
    assert(world->topologySnapshot(systemId.data(), identity, nodes.data(), nodes.size(), written) == Result::Ok && written == 1);
    assert(nodes[0].ref.particle == 1 && topology::compare(nodes[0].ref, oldNodes[0].ref) != 0);
    auto invalidIdentity = identity;
    invalidIdentity.particle = 1;
    assert(world->topologySnapshot(systemId.data(), invalidIdentity, nodes.data(), nodes.size(), written) == Result::InvalidArgument && written == 0);

    auto package = SpawnablePackage{};
    package.parentBytecode = emptyProgram();
    package.cpuPrograms = payload(3, 1, 1);
    package.autoDestroyWhenIdle = false;
    auto options = SpawnableHostPoolOptions{};
    options.capacity = 1;
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    assert(SpawnableHostPool::create(package, options, pool) == Result::Ok);
    auto lease = SpawnableHostLease{};
    auto host = static_cast<SpawnableHost*>(nullptr);
    assert(pool->acquire(lease, host) == Result::Ok);
    auto target = SpawnableDebugTarget{};
    assert(host->debugTarget({}, target) == Result::Ok);
    assert(host->cpuTopologySnapshot(target, systemId.data(), nodes.data(), nodes.size(), written) == Result::Ok && written == 0);
    assert(host->advance(0, 0) == Result::Ok);
    assert(host->cpuTopologySnapshot(target, systemId.data(), nodes.data(), nodes.size(), written) == Result::Ok && written == 1);
    auto beforeReuse = nodes[0].ref;
    assert(beforeReuse.scope == target.hostGeneration && beforeReuse.generation == 1 &&
        beforeReuse.instance == 0 && beforeReuse.particle == 1);
    auto missingId = std::array<std::uint8_t, 16>{2};
    assert(host->cpuTopologySnapshot(target, missingId.data(), nodes.data(), nodes.size(), written) == Result::InvalidHandle && written == 0);
    assert(pool->release(lease) == Result::Ok);
    assert(pool->acquire(lease, host) == Result::Ok);
    assert(host->cpuTopologySnapshot(target, systemId.data(), nodes.data(), nodes.size(), written) == Result::InvalidHandle);
    assert(host->debugTarget({}, target) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok);
    assert(host->cpuTopologySnapshot(target, systemId.data(), nodes.data(), nodes.size(), written) == Result::Ok && written == 1);
    assert(nodes[0].ref.particle == beforeReuse.particle && topology::compare(nodes[0].ref, beforeReuse) != 0);
    assert(host->stop() == Result::Ok);
    assert(host->cpuTopologySnapshot(target, systemId.data(), nodes.data(), nodes.size(), written) == Result::Ok && written == 0);
    assert(pool->release(lease) == Result::Ok);

    package.cpuPrograms = payload(2, 1, 0);
    package.autoDestroyWhenIdle = true;
    auto finished = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(package, {}, finished) == Result::Ok);
    assert(finished->advance(0, 0) == Result::Ok);
    assert(finished->advance(2, 2) == Result::Ok && finished->rootFinished());
    auto finishedTarget = SpawnableDebugTarget{finished->debugGeneration(), {}};
    auto count = std::size_t{};
    assert(finished->cpuParticleCount({}, systemId.data(), count) == Result::Ok && count == 0);
    assert(finished->cpuTopologySnapshot(finishedTarget, systemId.data(), nullptr, 0, written) == Result::Ok && written == 0);
}
void scopedNodeTests()
{
    using namespace cpu_particle_detail;
    auto system = System{};
    system.particleData.initialize(1);
    system.particleData.reset(0,23,0);
    system.current = 0;
    system.seed = 7;
    system.stepDelta = 0.5;
    auto context = Callback{&system, {}, 0x21, 0};
    auto inputs = std::array<double, 16>{4, 2, 0};
    auto invocation = CustomNodeInvocation{};
    invocation.inputs = inputs.data();
    invocation.context = &context;
    assert(System::invoke(invocation) == Result::Ok);
    context.operation = 0x25;
    inputs = {};
    assert(System::invoke(invocation) == Result::Ok);
    assert(system.particleData.position[0][0] == 2 && system.particleData.position[1][0] == 1);
    auto output = std::array<double, 4>{};
    invocation.outputs = output.data();
    context.operation = 0x16;
    assert(System::invoke(invocation) == Result::Ok && output[0] == 23);
    context.operation = 0x43;
    inputs[4] = 3;
    assert(System::invoke(invocation) == Result::Ok);
    auto first = output;
    assert(System::invoke(invocation) == Result::Ok && output == first);
    system.particleData.id[0] = 24;
    assert(System::invoke(invocation) == Result::Ok && output != first);
    system.pending.resize(2);
    system.events.resize(2);
    auto io = Io{};
    io.kind = 1;
    io.width = 1;
    io.node[0] = 5;
    assert(system.publish(io, output.data(), 1) == Result::Ok);
    assert(system.events[0].particleId == 24 && system.events[0].nodeId[0] == 5);
    assert(system.publish(io, output.data(), 1) == Result::Ok);
    assert(system.publish(io, output.data(), 1) == Result::QueueRejected);
    system.incoming.resize(1);
    context.operation = 0x36;
    assert(System::invoke(invocation) == Result::Ok);
    assert(System::invoke(invocation) == Result::QueueRejected);
}
void syntheticRibbonPlaybackTests()
{
    auto package = SpawnablePackage{};
    package.parentBytecode = emptyProgram();
    package.cpuPrograms = payload(4, 1, 0);
    auto second = payload(4, 1, 0);
    second[8] = 2;
    package.cpuPrograms[4] = 2;
    package.cpuPrograms.insert(package.cpuPrograms.end(), second.begin() + 8, second.end());
    package.autoDestroyWhenIdle = true;
    auto options = SpawnableHostOptions{};
    options.cpuTopologyJournal = true;
    options.cpuTopologyRequireCoordinator = true;
    options.cpuTopologyJournalCapacityPerSystem = 16;
    auto raw = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(package, options, raw) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    auto playback = std::unique_ptr<topology::CpuRibbonPlayback>{};
    auto limits = topology::CpuRibbonLimits{0, 8, 8, 2, 8, 16, 8, 32, 96};
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 2, playback) == Result::Ok &&
        playback->synchronize() == Result::Ok);
    auto streams = std::array<SpawnableCpuTopologyStream, 2>{};
    auto written = std::size_t{};
    auto required = std::size_t{};
    assert(playback->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok &&
        written == 2 && required == 2 && streams[0].systemId[0] != streams[1].systemId[0]);
    assert(playback->advance(0, 0) == Result::InsufficientWork);
    auto first = playback->diagnostic();
    assert(first.hasStream && !first.terminal && first.owner.growRetrySafe &&
        (first.owner.shortages & topology::CpuRibbonShortageEvents));
    limits.events = 16;
    assert(playback->growOwner(first.stream, limits) == Result::Ok &&
        playback->synchronize() == Result::InsufficientWork);
    const auto secondShortage = playback->diagnostic();
    assert(secondShortage.hasStream && !secondShortage.terminal && secondShortage.owner.growRetrySafe &&
        secondShortage.stream.systemId[0] != first.stream.systemId[0]);
    assert(playback->growOwner(secondShortage.stream, limits) == Result::Ok &&
        playback->synchronize() == Result::Ok &&
        playback->copyStreams(streams.data(), streams.size(), written, required) == Result::Ok);
    // The same-time root barrier is not connected yet. Do not report the
    // journal-held finish as a successful advance with delayed termination.
    assert(playback->advance(2, 2) == Result::NotReady && !host->rootFinished() &&
        playback->diagnostic().terminal);
    auto hiddenEvent = SpawnableHostEvent{};
    auto available = true;
    assert(playback->popEvent(hiddenEvent, available) == Result::NotReady && !available &&
        !host->popEvent(hiddenEvent));
    assert(playback->shutdown() == Result::Ok);

    auto overflowPackage = package;
    overflowPackage.cpuPrograms = payload(4, 2, 0);
    auto overflowOptions = options;
    overflowOptions.cpuTopologyJournalCapacityPerSystem = 1;
    raw.reset();
    assert(SpawnableHost::create(overflowPackage, overflowOptions, raw) == Result::Ok);
    host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    playback.reset();
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 2, playback) == Result::Ok &&
        playback->advance(0, 0) == Result::InsufficientWork && playback->diagnostic().terminal);
    assert(playback->shutdown() == Result::Ok);
    auto overflowDiagnostic = playback->diagnostic();
    assert(overflowDiagnostic.lastFailure == Result::InsufficientWork &&
        overflowDiagnostic.shutdownAttempted && overflowDiagnostic.firstShutdownFailure == Result::Ok &&
        overflowDiagnostic.lastShutdownResult == Result::Ok &&
        playback->synchronize() == Result::InsufficientWork &&
        playback->diagnostic().firstShutdownFailure == Result::Ok);
    assert(playback->shutdown() == Result::Ok &&
        playback->diagnostic().firstShutdownFailure == Result::Ok &&
        playback->diagnostic().lastShutdownResult == Result::Ok);

    raw.reset();
    assert(SpawnableHost::create(package, options, raw) == Result::Ok);
    host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    playback.reset();
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 2, playback) == Result::Ok &&
        playback->advance(0, 0) == Result::Ok &&
        playback->stop() == Result::Ok &&
        playback->shutdown() == Result::Ok);
    const auto stoppedDiagnostic = playback->diagnostic();
    assert(stoppedDiagnostic.terminal && stoppedDiagnostic.shutdownAttempted &&
        stoppedDiagnostic.firstShutdownFailure == Result::Ok &&
        stoppedDiagnostic.lastShutdownResult == Result::Ok &&
        playback->synchronize() == Result::NotReady &&
        playback->shutdown() == Result::Ok);

    raw.reset();
    assert(SpawnableHost::create(package, options, raw) == Result::Ok);
    host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    playback.reset();
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 2, playback) == Result::Ok &&
        playback->advance(0, 0) == Result::Ok &&
        playback->forceTerminate({}) == Result::Ok &&
        playback->shutdown() == Result::Ok && playback->shutdown() == Result::Ok);

    // A rejected arbitrary operation is not evidence that the host stopped.
    // It must not be invoked, mutate diagnostics, or prevent teardown.
    raw.reset();
    assert(SpawnableHost::create(package, options, raw) == Result::Ok);
    host = std::shared_ptr<SpawnableHost>{std::move(raw)};
    playback.reset();
    auto callbackRan = false;
    assert(topology::CpuRibbonPlayback::createForHost(host, 7, limits, 2, playback) == Result::Ok &&
        playback->advance(0, 0) == Result::Ok &&
        playback->transact([](void* context, SpawnableHost&) -> Result {
            *static_cast<bool*>(context) = true;
            return Result::NotReady;
        }, &callbackRan) ==
            Result::NotReady &&
        !callbackRan && !playback->diagnostic().terminal &&
        playback->shutdown() == Result::Ok && host->advance(0, 0) == Result::NotReady &&
        playback->diagnostic().firstFailure == Result::Ok);

    auto poolOptions = SpawnableHostPoolOptions{};
    poolOptions.capacity = 1;
    poolOptions.host = options;
    auto rawPool = std::unique_ptr<SpawnableHostPool>{};
    assert(SpawnableHostPool::create(package, poolOptions, rawPool) == Result::Ok);
    auto pool = std::shared_ptr<SpawnableHostPool>{std::move(rawPool)};
    auto lease = SpawnableHostLease{};
    auto pooled = static_cast<SpawnableHost*>(nullptr);
    playback.reset();
    assert(pool->acquire(lease, pooled) == Result::Ok &&
        topology::CpuRibbonPlayback::createForPool(pool, lease, 7, limits, 2, playback) == Result::Ok &&
        playback->advance(0, 0) == Result::Ok);
    // Deliberate external release tests stale lease handling; production
    // ownership requires serialized shutdown before releasing a lease.
    assert(pool->release(lease) == Result::Ok && playback->synchronize() == Result::InvalidHandle);
    assert(playback->diagnostic().terminal && playback->diagnostic().lastFailure == Result::InvalidHandle &&
        playback->shutdown() == Result::InvalidHandle);
    const auto shutdown = playback->diagnostic();
    assert(shutdown.terminal && shutdown.shutdownAttempted &&
        shutdown.lastFailure == Result::InvalidHandle &&
        shutdown.firstShutdownFailure == Result::InvalidHandle &&
        shutdown.lastShutdownResult == Result::InvalidHandle &&
        playback->synchronize() == Result::InvalidHandle &&
        playback->diagnostic().firstShutdownFailure == Result::InvalidHandle);
    playback.reset();
    auto replacement = SpawnableHostLease{};
    assert(pool->acquire(replacement, pooled) == Result::Ok &&
        topology::CpuRibbonPlayback::createForPool(pool, replacement, 7, limits, 2, playback) == Result::Ok &&
        playback->advance(0, 0) == Result::Ok &&
        playback->forceTerminate({}) == Result::Ok &&
        playback->shutdown() == Result::Ok && pool->release(replacement) == Result::Ok);
    playback.reset();
    auto afterForce = SpawnableHostLease{};
    assert(pool->acquire(afterForce, pooled) == Result::Ok && afterForce.generation != replacement.generation &&
        pooled->advance(0, 0) == Result::Ok && pool->release(afterForce) == Result::Ok);
}
void materialFixture(const char* path, unsigned slot = 0, bool high = false, bool dynamic = false)
{
    auto stream = std::ifstream(path, std::ios::binary);
    auto bytes = Bytes(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>{});
    auto package = SpawnablePackage{};
    assert(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    auto id = std::array<std::uint8_t, 16>{}; std::copy_n(package.cpuPrograms.data() + 8, 16, id.data());
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(package), {}, host) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok);
    auto values = std::array<LibraParticleMaterialValues, 2>{}; auto written = std::size_t{};
    auto slots = std::array<std::uint32_t, 16>{};
    for (auto c = 0u; c < slots.size(); ++c) slots[c] = c;
    if (high) slots[0] = 63;
    assert(host->cpuParticleReadMaterial({}, id.data(), 0, values.data(), values.size(), written, high ? slots.data() : nullptr) == Result::Ok && written == 2);
    for (auto i = 0u; i < 2; ++i)
    {
        auto particle = CpuParticleSnapshot{}; assert(host->cpuParticleAt(id.data(), i, particle) == Result::Ok);
        std::cout << "material particle " << i << " x=" << particle.position[0] << " size=" << particle.size[0]
            << " custom=" << values[i].custom[0] << "," << values[i].custom[1] << "," << values[i].custom[2] << "," << values[i].custom[3] << std::endl;
        assert(std::abs(particle.position[0] - (i == 0 ? -.6 : .6)) < 1e-6);
        if (!dynamic) assert(values[i].custom[slot] == (i == 0 ? .25f : .75f));
    }
    if (high)
    {
        slots[0] = 62;
        assert(host->cpuParticleReadMaterial({}, id.data(), 0, values.data(), values.size(), written, slots.data()) == Result::Ok && values[0].custom[0] == 0);
        slots[0] = 63;
        assert(host->cpuParticleReadMaterial({}, id.data(), 0, values.data(), values.size(), written, slots.data()) == Result::Ok && values[0].custom[0] == .25f);
    }
    if (dynamic)
    {
        const auto extraSlots = std::array<std::uint32_t, 4>{16, 17, 18, 63};
        auto extra = std::array<float, 8>{};
        assert(host->cpuParticleReadMaterialCustom({}, id.data(), 0, extraSlots.data(), extraSlots.size(), extra.data(), 2, written) == Result::Ok && written == 2);
        assert(extra[3] == .25f && extra[7] == .75f);
        assert(host->cpuParticleReadMaterialCustom({}, id.data(), 1, extraSlots.data(), extraSlots.size(), extra.data(), 2, written) == Result::Ok && written == 1 && extra[3] == .75f);
        assert(host->cpuParticleReadMaterialCustom({}, id.data(), 2, extraSlots.data(), extraSlots.size(), extra.data(), 2, written) == Result::Ok && written == 0);
    }
}
void compiledFixture(const char* path)
{
    auto stream = std::ifstream(path, std::ios::binary);
    assert(stream.good());
    auto bytes = Bytes(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>{});
    auto package = SpawnablePackage{};
    assert(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    assert(package.packageVersion == 13 && package.cpuPrograms.size() > 24);
    auto id = std::array<std::uint8_t, 16>{};
    std::copy_n(package.cpuPrograms.data() + 8, 16, id.data());
    auto systemMetadata = std::vector<std::unique_ptr<cpu_particle_detail::System>>{};
    assert(cpu_particle_detail::parse(package.cpuPrograms.data(), package.cpuPrograms.size(), systemMetadata) == Result::Ok);
    auto inputSignal = std::array<std::uint8_t, 16>{};
    for (const auto& io : systemMetadata[0]->stages[1].io)
    {
        if (io.kind == 2)
        {
            inputSignal = io.node;
        }
    }
    auto host = std::unique_ptr<SpawnableHost>{};
    assert(SpawnableHost::create(std::move(package), {}, host) == Result::Ok);
    assert(host->advance(0, 0) == Result::Ok);
    auto count = std::size_t{};
    assert(host->cpuParticleCount(id.data(), count) == Result::Ok && count == 3);
    auto event = CpuParticleEvent{};
    auto outputs = std::size_t{};
    while (host->popCpuParticleEvent(event))
    {
        assert(event.kind == 1 && event.width == 1 && event.values[0] == event.particleId);
        assert(std::memcmp(event.systemId, id.data(), 16) == 0);
        ++outputs;
    }
    assert(outputs == 3);
    assert(host->dispatchSignal(inputSignal.data()) == Result::Ok);
    assert(host->advance(1, 1) == Result::Ok);
    auto snapshot = CpuParticleSnapshot{};
    assert(host->cpuParticleAt(id.data(), 0, snapshot) == Result::Ok);
    assert(snapshot.position[0] == 10); // Root Property -> per-particle Update VM -> Move -> native snapshot.
    auto signals = std::size_t{};
    while (host->popCpuParticleEvent(event))
    {
        if (event.kind == 2)
        {
            assert(event.particleId >= 1 && event.particleId <= 3 && event.width == 0);
            ++signals;
        }
    }
    assert(signals == 3); // Ordinary root Signal -> queued broadcast -> per-particle output Signal events.
    assert(host->stop() == Result::Ok && host->activeCount() == 0);
}
// Nearby Particles: grid query versus brute force over the same snapshot.
// Read Particle By ID runtime ops. Custom-node inputs are 4-lane records, so
// id = inputs[0], attr = inputs[4], slot = inputs[8]. Garbage in the unused
// lanes inputs[1]/inputs[2] must not select the attribute.
void pathPositionTests()
{
    using namespace cpu_particle_detail;
    constexpr auto capacity = std::size_t{6};
    constexpr auto eventCapacity = std::size_t{32};
    // A path that was never reserved ignores births and reports no particle.
    auto unused = PathIndex{};
    unused.noteBirth(0, 1);
    assert(unused.lastBorn == 0 && !unused.query(0, 1).found && unused.query(0, 1).count == 0.0);

    auto storage = ParticleStorage{};
    storage.initialize(capacity);
    auto journal = LifecycleJournal{};
    journal.events.resize(eventCapacity);
    journal.enabled = true;
    auto path = PathIndex{};
    path.reserve(capacity);
    auto nextId = std::uint64_t{1};
    // Same hook order as the runtime Birth/Death sites (tick spawn loop and
    // spawnBatches): record Birth, note the path birth, then Death if needed.
    const auto birth = [&](std::uint32_t slot, double x)
    {
        assert(!storage.active[slot]);
        const auto id = nextId++;
        storage.reset(slot, id, 0);
        storage.position[0][slot] = x;
        journal.record(CpuParticleLifecycleKind::Birth, storage, slot);
        path.noteBirth(slot, id);
        storage.active[slot] = 1;
        return id;
    };
    const auto death = [&](std::uint32_t slot)
    {
        assert(storage.active[slot]);
        journal.record(CpuParticleLifecycleKind::Death, storage, slot);
        storage.active[slot] = 0;
    };
    const auto slotOf = [&](std::uint64_t id)
    {
        auto found = capacity;
        for (auto slot = std::size_t{}; slot < capacity; ++slot)
        {
            if (storage.active[slot] && storage.id[slot] == id)
            {
                found = slot;
            }
        }
        return found;
    };
    const auto queryId = [&](std::uint64_t id)
    {
        return path.query(slotOf(id), id);
    };

    // The real Sequential owner, fed with the journal through the CPU event
    // conversion at every snapshot boundary (double-buffered storage).
    auto domain = topology::NodeRef{};
    domain.scope = 1;
    domain.generation = 1;
    domain.system[0] = 0x6B;
    auto owner = topology::SequentialState{};
    assert(topology::resetSequential(domain, 1, owner) == Result::Ok);
    auto nodeBuffers = std::array<std::array<topology::Node, capacity>, 2>{};
    auto edgeBuffers = std::array<std::array<topology::Edge, capacity>, 2>{};
    auto tailBuffers = std::array<std::array<topology::SequentialTail, 1>, 2>{};
    auto buffer = std::size_t{};
    auto converted = std::array<topology::SequentialEvent, eventCapacity>{};
    auto finalNodes = std::array<topology::Node, capacity>{};
    auto finalCount = std::size_t{};
    const auto applyOwner = [&](const topology::NodeRef& eventDomain, bool reverseFinal)
    {
        assert(journal.failure == Result::Ok);
        auto convertedCount = std::size_t{};
        assert(topology::convertCpuTopologyEvents(eventDomain, journal.events.data() + journal.committed,
            journal.used - journal.committed, converted.data(), converted.size(), convertedCount) == Result::Ok);
        finalCount = 0;
        for (auto slot = std::size_t{}; slot < capacity; ++slot)
        {
            if (storage.active[slot])
            {
                auto& node = finalNodes[finalCount++];
                node = {};
                node.ref = domain;
                node.ref.particle = storage.id[slot];
                node.order = static_cast<std::int64_t>(storage.id[slot]);
                node.position[0] = storage.position[0][slot];
            }
        }
        std::sort(finalNodes.begin(), finalNodes.begin() + static_cast<std::ptrdiff_t>(finalCount),
            [](const topology::Node& left, const topology::Node& right)
            {
                return topology::compare(left.ref, right.ref) < 0;
            });
        if (reverseFinal)
        {
            std::reverse(finalNodes.begin(), finalNodes.begin() + static_cast<std::ptrdiff_t>(finalCount));
        }
        const auto output = buffer ^ 1;
        const auto storageOut = topology::SequentialStorage{nodeBuffers[output].data(), capacity,
            edgeBuffers[output].data(), capacity, tailBuffers[output].data(), 1};
        auto next = topology::SequentialState{};
        const auto result = topology::updateSequential(owner, converted.data(), convertedCount,
            finalNodes.data(), finalCount, storageOut, next);
        if (result != Result::Ok)
        {
            assert(next.view.nodeCount == 0 && next.view.edgeCount == 0);
            return result;
        }
        owner = next;
        buffer = output;
        journal.committed = journal.used = 0;
        return result;
    };
    // Every live particle's path query must equal the owner's edges, and the
    // segment-local index, count, distance and identity must follow them.
    const auto synchronize = [&]()
    {
        assert(applyOwner(domain, false) == Result::Ok);
        assert(path.capture(storage, capacity) == Result::Ok);
        assert(owner.view.nodeCount == finalCount);
        auto incomingEdges = std::size_t{};
        for (auto index = std::size_t{}; index < finalCount; ++index)
        {
            const auto particle = finalNodes[index].ref.particle;
            const auto result = queryId(particle);
            assert(result.found);
            auto incoming = std::uint64_t{};
            auto outgoing = std::uint64_t{};
            for (auto edgeIndex = std::size_t{}; edgeIndex < owner.view.edgeCount; ++edgeIndex)
            {
                const auto& edge = owner.view.edges[edgeIndex];
                if (edge.targetRef.particle == particle)
                {
                    assert(incoming == 0);
                    incoming = edge.sourceRef.particle;
                }
                if (edge.sourceRef.particle == particle)
                {
                    assert(outgoing == 0);
                    outgoing = edge.targetRef.particle;
                }
            }
            assert(result.previousId == static_cast<double>(incoming));
            assert(result.nextId == static_cast<double>(outgoing));
            if (incoming == 0)
            {
                assert(result.index == 0.0 && result.distance == 0.0);
                assert(result.segmentId == static_cast<double>(particle));
            }
            else
            {
                ++incomingEdges;
                const auto previous = queryId(incoming);
                const auto step = std::abs(storage.position[0][slotOf(particle)] -
                    storage.position[0][slotOf(incoming)]);
                assert(result.index == previous.index + 1.0 && result.count == previous.count);
                assert(result.segmentId == previous.segmentId && result.length == previous.length);
                assert(result.distance == previous.distance + step);
            }
            if (outgoing == 0)
            {
                assert(result.index == result.count - 1.0 && result.distance == result.length);
            }
            const auto normalized = result.count > 1.0 ? result.index / (result.count - 1.0) : 0.0;
            assert(result.normalized == normalized);
        }
        assert(incomingEdges == owner.view.edgeCount);
    };

    // One segment 1 -> 5; slot order differs from birth order.
    birth(3, 0);
    birth(0, 1);
    birth(4, 3);
    birth(1, 6);
    birth(2, 10);
    synchronize();
    auto result = queryId(5);
    assert(result.index == 4.0 && result.count == 5.0 && result.length == 10.0 && result.segmentId == 1.0);

    // Middle death breaks the path; 2 and 4 are never reconnected.
    death(4);
    synchronize();
    result = queryId(2);
    assert(result.nextId == 0.0 && result.count == 2.0 && result.length == 1.0);
    result = queryId(4);
    assert(result.previousId == 0.0 && result.index == 0.0 && result.segmentId == 4.0);
    result = queryId(5);
    assert(result.distance == 4.0 && result.length == 4.0 && result.normalized == 1.0);

    // Tail tombstone: the tail 5 dies, so 6 (reusing its slot) starts a new
    // segment instead of linking to the older survivor 4; 7 then links to 6.
    death(2);
    birth(2, 20);
    birth(4, 21);
    synchronize();
    result = queryId(6);
    assert(result.previousId == 0.0 && result.nextId == 7.0 && result.segmentId == 6.0);
    result = queryId(4);
    assert(result.count == 1.0 && result.nextId == 0.0 && result.normalized == 0.0 && result.length == 0.0);

    // Same-step transient 8 is born and dies before 9 reuses its slot; the
    // dead tail 8 makes 9 a segment head.
    birth(5, 30);
    death(5);
    birth(5, 31);
    synchronize();
    result = queryId(9);
    assert(result.previousId == 0.0 && result.segmentId == 9.0 && result.count == 1.0);
    assert(queryId(7).nextId == 0.0);

    // Two consecutive deaths in one step, then 10 links to the living tail 9.
    death(0);
    death(3);
    birth(0, 40);
    synchronize();
    result = queryId(10);
    assert(result.previousId == 9.0 && result.index == 1.0 && result.distance == 9.0 && result.segmentId == 9.0);

    // A particle born after the capture (e.g. evaluated in its birth step) is
    // absent until the next capture, as is the reused slot's previous ID.
    const auto late = birth(3, 50);
    result = path.query(3, late);
    assert(!result.found && result.index == -1.0 && result.normalized == -1.0 && result.distance == -1.0);
    assert(result.count == 0.0 && result.length == 0.0 && result.previousId == 0.0 && result.nextId == 0.0);
    assert(result.segmentId == 0.0);
    assert(!path.query(3, 1).found && !path.query(capacity, late).found);

    // Owner input validation: invalid scope/generation, a foreign domain,
    // non-ascending snapshot arrays and non-ascending spawn IDs are rejected
    // and leave the previous owner state usable.
    auto invalid = topology::SequentialState{};
    auto badDomain = domain;
    badDomain.scope = 0;
    assert(topology::resetSequential(badDomain, 1, invalid) == Result::InvalidArgument);
    badDomain = domain;
    badDomain.generation = 0;
    assert(topology::resetSequential(badDomain, 1, invalid) == Result::InvalidArgument);
    badDomain = domain;
    badDomain.generation = 2;
    assert(applyOwner(badDomain, false) == Result::InvalidHandle);
    assert(applyOwner(domain, true) != Result::Ok);
    auto stale = topology::SequentialEvent{};
    stale.node.ref = domain;
    stale.node.ref.particle = owner.lastParticle;
    stale.node.order = static_cast<std::int64_t>(owner.lastParticle);
    auto staleNext = topology::SequentialState{};
    const auto staleStorage = topology::SequentialStorage{nodeBuffers[buffer ^ 1].data(), capacity,
        edgeBuffers[buffer ^ 1].data(), capacity, tailBuffers[buffer ^ 1].data(), 1};
    assert(topology::updateSequential(owner, &stale, 1, finalNodes.data(), 0, staleStorage, staleNext) ==
        Result::InvalidHandle);
    synchronize();
    assert(queryId(late).previousId == 10.0 && queryId(late).segmentId == 9.0);

    // Journal overflow and a non-finite birth fail the journal; the world then
    // rejects advance, so the owner and the path never diverge silently.
    auto small = LifecycleJournal{};
    small.events.resize(1);
    small.enabled = true;
    small.record(CpuParticleLifecycleKind::Birth, storage, 0);
    small.record(CpuParticleLifecycleKind::Birth, storage, 1);
    assert(small.failure == Result::InsufficientWork && small.used == 1);
    auto nonFinite = LifecycleJournal{};
    nonFinite.events.resize(1);
    nonFinite.enabled = true;
    const auto savedX = storage.position[0][0];
    storage.position[0][0] = std::numeric_limits<double>::quiet_NaN();
    nonFinite.record(CpuParticleLifecycleKind::Birth, storage, 0);
    assert(nonFinite.failure == Result::NonFinite && nonFinite.used == 0);

    // Non-finite positions fail the capture and leave every slot off the path.
    assert(path.capture(storage, capacity) == Result::NonFinite);
    assert(!queryId(9).found && !queryId(10).found);
    storage.position[0][0] = 1e308;
    storage.position[0][5] = -1e308;
    assert(path.capture(storage, capacity) == Result::NonFinite);
    assert(!queryId(9).found);
    storage.position[0][0] = savedX;
    storage.position[0][5] = 31;

    // Pool reuse restarts spawn IDs and the lineage with a new owner lifetime.
    for (auto slot = std::size_t{}; slot < capacity; ++slot)
    {
        storage.active[slot] = 0;
    }
    path.resetLineage();
    assert(path.lastBorn == 0 && std::all_of(path.predecessor.begin(), path.predecessor.end(),
        [](std::uint64_t value)
        {
            return value == 0;
        }));
    assert(!path.query(0, 10).found);
    nextId = 1;
    journal.committed = journal.used = 0;
    domain.generation = 2;
    assert(topology::resetSequential(domain, 1, owner) == Result::Ok);
    birth(2, 0);
    birth(5, 2);
    synchronize();
    result = queryId(2);
    assert(result.previousId == 1.0 && result.index == 1.0 && result.length == 2.0 && result.segmentId == 1.0);

    // Runtime reads: 0x6C Bool kind 0, 0x6B Float kinds 1-8; others rejected.
    auto system = System{};
    system.particleData = storage;
    system.pathIndex = path;
    system.current = 5;
    auto context = Callback{&system, {}, 0x6C, 0};
    auto inputs = std::array<double, 4>{};
    auto output = std::array<double, 4>{};
    auto invocation = CustomNodeInvocation{};
    invocation.inputs = inputs.data();
    invocation.outputs = output.data();
    invocation.context = &context;
    assert(System::invoke(invocation) == Result::Ok && output[0] == 1.0);
    context.operation = 0x6B;
    const double expected[] = {1.0, 1.0, 2.0, 1.0, 2.0, 2.0, 1.0, 0.0, 1.0};
    for (auto kind = 1; kind <= 8; ++kind)
    {
        inputs[0] = kind;
        output[0] = 9;
        assert(System::invoke(invocation) == Result::Ok && output[0] == expected[kind]);
    }
    const double rejectedScalarKinds[] = {0.0, 9.0, -1.0, 1.5, std::nan("")};
    for (const auto kind : rejectedScalarKinds)
    {
        inputs[0] = kind;
        output[0] = 9;
        assert(System::invoke(invocation) == Result::InvalidArgument && output[0] == 0.0);
    }
    context.operation = 0x6C;
    inputs[0] = 1.0;
    output[0] = 9;
    assert(System::invoke(invocation) == Result::InvalidArgument && output[0] == 0.0);
    system.current = UINT32_MAX;
    inputs[0] = 0.0;
    assert(System::invoke(invocation) == Result::NotReady);
}
// Particle Path Position through a real CpuParticleWorld. Hand-built stage
// programs use the same typed instruction encoding as the other fixtures:
// Spawn sets life = (ID - center)^2 + offset, so lifetimes, a zero-life
// transient and middle deaths follow from real ages and step boundaries.
// Update queries every Path kind and writes it to custom slot = kind.
struct PathProgramBuilder final {
    Bytes bytes;
    explicit PathProgramBuilder(std::uint32_t count)
        : bytes(16 + std::size_t{count} * 256, 0)
    {
        std::memcpy(bytes.data(), "LFXB", 4);
        bytes[4] = 3;
        bytes[6] = 1;
        bytes[8] = static_cast<std::uint8_t>(count);
        bytes[13] = 1;
    }
    auto offset(std::uint32_t index) -> std::size_t
    {
        const auto at = std::size_t{16} + std::size_t{index} * 256;
        bytes[at] = static_cast<std::uint8_t>(index + 1);
        return at;
    }
    void custom(std::uint32_t index, bool signal, std::uint8_t operation, std::uint8_t inputCount)
    {
        const auto at = offset(index);
        const auto type = cpu_particle_detail::typeId(operation);
        bytes[at + 16] = signal ? 41 : 40;
        bytes[at + 17] = signal ? 0 : 1;
        bytes[at + 18] = inputCount;
        bytes[at + 19] = signal ? 1 : 0;
        std::copy(type.begin(), type.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 24));
        runtime_test_fixture::put32(bytes, at + 40, 1);
        for (auto input = 0u; input < 4; ++input)
        {
            runtime_test_fixture::put32(bytes, at + 48 + input * 8, UINT32_MAX);
            runtime_test_fixture::put32(bytes, at + 208 + input * 4, UINT32_MAX);
        }
    }
    void constantInput(std::uint32_t index, std::uint32_t input, double value)
    {
        const auto at = std::size_t{16} + std::size_t{index} * 256;
        std::memcpy(bytes.data() + at + 80 + input * 32, &value, sizeof(value));
    }
    void sourceInput(std::uint32_t index, std::uint32_t input, std::uint32_t source)
    {
        const auto at = std::size_t{16} + std::size_t{index} * 256;
        runtime_test_fixture::put32(bytes, at + 48 + input * 8, source);
        bytes[at + 52 + input * 8] = 1;
    }
    void branch(std::uint32_t index, std::uint32_t target)
    {
        const auto at = std::size_t{16} + std::size_t{index} * 256;
        runtime_test_fixture::put32(bytes, at + 208, target);
    }
    // Builtin scalar opcode: 1 constant, 3 add, 4 subtract, 5 multiply.
    void builtin(std::uint32_t index, std::uint8_t opcode, std::uint32_t left, std::uint32_t right, double value)
    {
        const auto at = offset(index);
        bytes[at + 16] = opcode;
        bytes[at + 17] = 1;
        bytes[at + 18] = left == UINT32_MAX ? 0 : 1;
        bytes[at + 19] = right == UINT32_MAX ? 0 : 1;
        runtime_test_fixture::put32(bytes, at + 24, left);
        runtime_test_fixture::put32(bytes, at + 28, right);
        std::memcpy(bytes.data() + at + 32, &value, sizeof(value));
    }
};
// Input shapes for typing only; System::initialize binds its own callbacks.
auto pathTypingDescriptors() -> std::array<CustomNodeDescriptor, 4>
{
    auto descriptors = std::array<CustomNodeDescriptor, 4>{};
    const auto operations = std::array<std::uint8_t, 4>{0x24, 0x27, 0x6B, 0x6C};
    for (auto index = std::size_t{}; index < descriptors.size(); ++index)
    {
        auto& descriptor = descriptors[index];
        const auto type = cpu_particle_detail::typeId(operations[index]);
        std::copy(type.begin(), type.end(), descriptor.typeId);
        descriptor.abiVersion = 1;
        const auto signal = operations[index] < 0x30;
        descriptor.execution = signal ? CustomExecution::Signal : CustomExecution::Parameter;
        descriptor.branchCount = signal ? 1 : 0;
        descriptor.outputWidth = signal ? 0 : 1;
        descriptor.inputCount = operations[index] == 0x27 ? 2 : 1;
        for (auto input = 0u; input < descriptor.inputCount; ++input)
        {
            descriptor.inputWidths[input] = 1;
        }
    }
    return descriptors;
}
auto pathSpawnLifeProgram(double center, double offset) -> Bytes
{
    // 0 stage event -> 7 SetLife((ID - center)^2 + offset).
    auto builder = PathProgramBuilder{8};
    builder.custom(0, true, 5, 0);
    builder.branch(0, 7);
    builder.custom(1, false, 0x16, 0);
    builder.builtin(2, 1, UINT32_MAX, UINT32_MAX, center);
    builder.builtin(3, 4, 1, 2, 0);
    builder.builtin(4, 5, 3, 3, 0);
    builder.builtin(5, 1, UINT32_MAX, UINT32_MAX, offset);
    builder.builtin(6, 3, 4, 5, 0);
    builder.custom(7, true, 0x24, 1);
    builder.sourceInput(7, 0, 6);
    const auto descriptors = pathTypingDescriptors();
    return runtime_test_fixture::promoteSimpleProgram(builder.bytes, descriptors.data(), descriptors.size());
}
constexpr auto pathKindCount = std::uint32_t{9};
auto pathQueryProgram() -> Bytes
{
    // 0 stage event -> 10..18 Set Material Scalar(slot k, Path kind k);
    // 1..9 are the queries (0x6C for kind 0, 0x6B for kinds 1..8).
    auto builder = PathProgramBuilder{1 + pathKindCount * 2};
    builder.custom(0, true, 5, 0);
    builder.branch(0, 1 + pathKindCount);
    for (auto kind = 0u; kind < pathKindCount; ++kind)
    {
        const auto query = 1 + kind;
        const auto command = 1 + pathKindCount + kind;
        builder.custom(query, false, kind == 0 ? 0x6C : 0x6B, 1);
        builder.constantInput(query, 0, kind);
        builder.custom(command, true, 0x27, 2);
        builder.constantInput(command, 0, kind);
        builder.sourceInput(command, 1, query);
        if (kind + 1 < pathKindCount)
        {
            builder.branch(command, command + 1);
        }
    }
    const auto descriptors = pathTypingDescriptors();
    return runtime_test_fixture::promoteSimpleProgram(builder.bytes, descriptors.data(), descriptors.size());
}
auto pathWorldPayload(std::uint32_t capacity, std::uint32_t burst, double rate, std::uint32_t customCount,
    const Bytes& spawnProgram, const Bytes& updateProgram) -> Bytes
{
    auto bytes = Bytes{};
    u32(bytes, 2);
    u32(bytes, 1);
    bytes.resize(24, 0);
    bytes[8] = 1;
    u32(bytes, capacity);
    u32(bytes, 1234);
    u32(bytes, 32);
    number(bytes, rate);
    u32(bytes, burst);
    number(bytes, 0.0);
    bytes.resize(bytes.size() + 16, 0);
    u32(bytes, 0);
    u32(bytes, customCount);
    for (const auto* program : {&spawnProgram, &updateProgram})
    {
        const auto entry = bytes.size();
        bytes.resize(entry + 16, 0);
        bytes[entry] = 1; // Stage event is instruction 0 (node ID 1).
        u32(bytes, static_cast<std::uint32_t>(program->size()));
        bytes.insert(bytes.end(), program->begin(), program->end());
        u32(bytes, 0);
    }
    u32(bytes, 0);
    return bytes;
}
void pathPositionWorldTests()
{
    using namespace cpu_particle_detail;
    const auto systemId = std::array<std::uint8_t, 16>{1};
    constexpr auto capacity = std::size_t{16};
    const auto queryProgram = pathQueryProgram();
    auto programBytes = emptyProgram();
    auto program = Program{};
    assert(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    assert(root.initialize(program, work.data(), work.size()) == Result::Ok);
    assert(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);

    // A system without Path nodes neither reserves nor captures the path.
    {
        const auto bytes = payload(4, 1, 0);
        auto systems = std::vector<std::unique_ptr<System>>{};
        assert(parse(bytes.data(), bytes.size(), systems) == Result::Ok);
        assert(systems[0]->initialize(nullptr, 0, false) == Result::Ok);
        assert(!systems[0]->usesPath && systems[0]->pathIndex.order.empty());
    }
    {
        const auto bytes = pathWorldPayload(4, 1, 0, pathKindCount, pathSpawnLifeProgram(6, 0), queryProgram);
        auto systems = std::vector<std::unique_ptr<System>>{};
        assert(parse(bytes.data(), bytes.size(), systems) == Result::Ok);
        assert(systems[0]->initialize(nullptr, 0, false) == Result::Ok);
        assert(systems[0]->usesPath && systems[0]->pathIndex.order.size() == 4);
    }
    // Spawn placement is rejected at load: a spawning particle is never on
    // the start-of-step path, so it could only read absence.
    {
        const auto bytes = pathWorldPayload(4, 1, 0, pathKindCount, queryProgram, queryProgram);
        auto world = std::unique_ptr<CpuParticleWorld>{};
        assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world, false) ==
            Result::UnsupportedBinary && !world);
    }

    auto domain = topology::NodeRef{};
    domain.scope = 1;
    std::copy(systemId.begin(), systemId.end(), domain.system);
    auto owner = topology::SequentialState{};
    auto nodeBuffers = std::array<std::array<topology::Node, capacity>, 2>{};
    auto edgeBuffers = std::array<std::array<topology::Edge, capacity>, 2>{};
    auto tailBuffers = std::array<std::array<topology::SequentialTail, 1>, 2>{};
    auto buffer = std::size_t{};
    const auto incomingOf = [&](std::uint64_t particle)
    {
        auto source = std::uint64_t{};
        for (auto index = std::size_t{}; index < owner.view.edgeCount; ++index)
        {
            if (owner.view.edges[index].targetRef.particle == particle)
            {
                assert(source == 0);
                source = owner.view.edges[index].sourceRef.particle;
            }
        }
        return source;
    };
    const auto outgoingOf = [&](std::uint64_t particle)
    {
        auto target = std::uint64_t{};
        for (auto index = std::size_t{}; index < owner.view.edgeCount; ++index)
        {
            if (owner.view.edges[index].sourceRef.particle == particle)
            {
                assert(target == 0);
                target = owner.view.edges[index].targetRef.particle;
            }
        }
        return target;
    };
    const auto ownerNode = [&](std::uint64_t particle) -> const topology::Node*
    {
        for (auto index = std::size_t{}; index < owner.view.nodeCount; ++index)
        {
            if (owner.view.nodes[index].ref.particle == particle)
            {
                return owner.view.nodes + index;
            }
        }
        return nullptr;
    };
    const auto gap = [&](std::uint64_t left, std::uint64_t right)
    {
        const auto* first = ownerNode(left);
        const auto* second = ownerNode(right);
        auto sum = 0.0;
        for (auto lane = 0u; lane < 3; ++lane)
        {
            const auto delta = second->position[lane] - first->position[lane];
            sum += delta * delta;
        }
        return std::sqrt(sum);
    };
    // Expected node values derived only from the Sequential owner's state at
    // the previous step boundary (the same instant as the runtime capture).
    const auto expectedFor = [&](std::uint64_t particle)
    {
        auto expected = std::array<double, pathKindCount>{0, -1, 0, -1, -1, 0, 0, 0, 0};
        if (!ownerNode(particle))
        {
            return expected;
        }
        auto head = particle;
        auto index = 0.0;
        while (incomingOf(head) != 0)
        {
            head = incomingOf(head);
            index += 1.0;
        }
        auto count = 1.0;
        auto distance = 0.0;
        auto length = 0.0;
        for (auto current = head; outgoingOf(current) != 0; current = outgoingOf(current))
        {
            length += gap(current, outgoingOf(current));
            count += 1.0;
            if (outgoingOf(current) == particle)
            {
                distance = length;
            }
        }
        expected[0] = 1;
        expected[1] = index;
        expected[2] = count;
        expected[3] = count > 1.0 ? index / (count - 1.0) : 0.0;
        expected[4] = distance;
        expected[5] = length;
        expected[6] = static_cast<double>(incomingOf(particle));
        expected[7] = static_cast<double>(outgoingOf(particle));
        expected[8] = static_cast<double>(head);
        return expected;
    };

    const auto run = [&](double lifeOffset, bool batching, const auto& inspect)
    {
        const auto bytes = pathWorldPayload(static_cast<std::uint32_t>(capacity), 3, 2, pathKindCount,
            pathSpawnLifeProgram(6, lifeOffset), queryProgram);
        auto world = std::unique_ptr<CpuParticleWorld>{};
        assert(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world, batching) == Result::Ok);
        // The second lifetime after a pool reset restarts IDs in a new
        // generation and must reproduce the first one exactly.
        for (auto generation = std::uint64_t{1}; generation <= 2; ++generation)
        {
            if (generation == 2)
            {
                assert(world->resetForPoolReuse() == Result::Ok);
            }
            assert(world->enableLifecycleJournal(systemId.data(), 32) == Result::Ok);
            domain.generation = generation;
            assert(topology::resetSequential(domain, 1, owner) == Result::Ok);
            for (auto step = 0u; step < 7; ++step)
            {
                assert(world->advance(root, step, true, {}) == Result::Ok);
                auto snapshots = std::array<CpuParticleSnapshot, capacity>{};
                auto written = std::size_t{};
                assert(world->read(systemId.data(), 0, snapshots.data(), nullptr, snapshots.size(), written) ==
                    Result::Ok && written == world->activeCount());
                auto slots = std::array<std::uint32_t, pathKindCount>{};
                for (auto kind = 0u; kind < pathKindCount; ++kind)
                {
                    slots[kind] = kind;
                }
                auto values = std::array<float, capacity * pathKindCount>{};
                auto valueCount = std::size_t{};
                assert(world->readMaterialCustom(systemId.data(), 0, slots.data(), slots.size(), values.data(),
                    capacity, valueCount) == Result::Ok && valueCount == written);
                auto newborns = std::size_t{};
                for (auto index = std::size_t{}; index < written; ++index)
                {
                    const auto expected = expectedFor(snapshots[index].id);
                    newborns += expected[0] == 0 ? 1 : 0;
                    for (auto kind = 0u; kind < pathKindCount; ++kind)
                    {
                        assert(values[index * pathKindCount + kind] == static_cast<float>(expected[kind]));
                    }
                }
                assert(newborns == (step == 0 ? 3u : 2u) - (lifeOffset == 0 && step == 2 ? 1u : 0u));
                const auto lookup = [&](std::uint64_t particle) -> const float*
                {
                    for (auto index = std::size_t{}; index < written; ++index)
                    {
                        if (snapshots[index].id == particle)
                        {
                            return values.data() + index * pathKindCount;
                        }
                    }
                    return nullptr;
                };
                inspect(step, lookup);

                // Commit this step to the owner at the same boundary.
                auto events = std::array<CpuParticleLifecycleEvent, 32>{};
                auto eventCount = std::size_t{};
                assert(world->drainLifecycleJournal(systemId.data(), events.data(), events.size(), eventCount) ==
                    Result::Ok);
                auto converted = std::array<topology::SequentialEvent, 32>{};
                auto convertedCount = std::size_t{};
                assert(topology::convertCpuTopologyEvents(domain, events.data(), eventCount, converted.data(),
                    converted.size(), convertedCount) == Result::Ok && convertedCount == eventCount);
                auto finalNodes = std::array<topology::Node, capacity>{};
                auto finalCount = std::size_t{};
                assert(world->topologySnapshot(systemId.data(), domain, finalNodes.data(), finalNodes.size(),
                    finalCount) == Result::Ok && finalCount == written);
                const auto output = buffer ^ 1;
                const auto storage = topology::SequentialStorage{nodeBuffers[output].data(), capacity,
                    edgeBuffers[output].data(), capacity, tailBuffers[output].data(), 1};
                auto next = topology::SequentialState{};
                assert(topology::updateSequential(owner, converted.data(), convertedCount, finalNodes.data(),
                    finalCount, storage, next) == Result::Ok);
                owner = next;
                buffer = output;
            }
        }
    };
    const auto expectValues = [](const float* values, double index, double count, double previous, double next,
        double segment)
    {
        assert(values && values[0] == 1.0f && values[1] == static_cast<float>(index));
        assert(values[2] == static_cast<float>(count) && values[6] == static_cast<float>(previous));
        assert(values[7] == static_cast<float>(next) && values[8] == static_cast<float>(segment));
    };
    const auto expectAbsent = [](const float* values)
    {
        assert(values && values[0] == 0.0f && values[1] == -1.0f && values[2] == 0.0f && values[3] == -1.0f);
        assert(values[4] == -1.0f && values[5] == 0.0f && values[6] == 0.0f && values[7] == 0.0f &&
            values[8] == 0.0f);
    };
    for (const auto batching : {false, true})
    {
        // Lives 25,16,9,4,1,0,1,4,... Two births per step after a burst of 3.
        // Step 2: tail 5 dies, then 6 (zero life) and 7 are born, all in slot 4.
        // Step 3: 7's predecessor 6 died at birth, so 7 starts a new segment.
        // Step 4: 8's predecessor 7 died (tail tombstone); 4 stays the tail.
        run(0.0, batching, [&](std::uint32_t step, const auto& lookup)
        {
            if (step == 2)
            {
                expectValues(lookup(4), 3, 5, 3, 5, 1);
                assert(!lookup(5) && !lookup(6));
                expectAbsent(lookup(7));
            }
            if (step == 4)
            {
                expectValues(lookup(4), 3, 4, 3, 0, 1);
                expectValues(lookup(8), 0, 2, 0, 9, 8);
                expectValues(lookup(9), 1, 2, 8, 0, 8);
                expectAbsent(lookup(10));
            }
        });
        // Lives 26,17,10,5,2,1,2,5,... Step 3: middle particles 5 and 6 die
        // between live 4 and 7. Step 4: 4 is never reconnected to 7.
        run(1.0, batching, [&](std::uint32_t step, const auto& lookup)
        {
            if (step == 3)
            {
                expectValues(lookup(4), 3, 7, 3, 5, 1);
                expectValues(lookup(7), 6, 7, 6, 0, 1);
                assert(!lookup(5) && !lookup(6));
            }
            if (step == 4)
            {
                expectValues(lookup(4), 3, 4, 3, 0, 1);
                assert(!lookup(7));
                expectValues(lookup(8), 1, 3, 7, 9, 7);
                expectValues(lookup(9), 2, 3, 8, 0, 7);
            }
            if (step == 5)
            {
                expectValues(lookup(8), 0, 4, 0, 9, 8);
                expectValues(lookup(11), 3, 4, 10, 0, 8);
            }
        });
    }
}
void readByIdOperationTests()
{
    using namespace cpu_particle_detail;
    constexpr auto capacity = std::size_t{3};
    auto system = System{};
    system.particleData.initialize(capacity);
    for (auto slot = 0u; slot < capacity; ++slot)
    {
        system.particleData.reset(slot, 10 + slot, 0);
    }
    system.particleData.active[0] = 1;
    system.particleData.active[1] = 1;
    system.particleData.active[2] = 0;
    system.particleData.position[0][1] = 1.0;
    system.particleData.position[1][1] = 0.5;
    system.particleData.position[2][1] = 0.25;
    system.particleData.life[1] = 1.5;
    system.readSnapshot.capture(system.particleData, capacity);
    system.neighborIndex.reserve(capacity);
    assert(system.neighborIndex.capture(system.particleData, capacity) == Result::Ok);
    system.current = 0;
    auto context = Callback{&system, {}, 0x67, 0};
    auto inputs = std::array<double, 16>{};
    auto output = std::array<double, 4>{};
    auto invocation = CustomNodeInvocation{};
    invocation.inputs = inputs.data();
    invocation.outputs = output.data();
    invocation.context = &context;

    // Nearby Nearest ID (kind 2) finds particle 11; inactive 12 is ignored.
    inputs[0] = 2.0;
    inputs[4] = 256.0;
    inputs[8] = 2.0;
    assert(System::invoke(invocation) == Result::Ok && output[0] == 11.0);
    const auto nearestId = output[0];

    // 0x6A: typed Bool Found.
    context.operation = 0x6A;
    inputs = {};
    inputs[0] = nearestId;
    inputs[1] = 6.0;
    inputs[2] = 3.0;
    output = {9, 9, 9, 9};
    assert(System::invoke(invocation) == Result::Ok && output[0] == 1.0);
    const double absentIds[] = {12.0, 99.0, 0.0, -1.0, std::nan("")};
    for (const auto id : absentIds)
    {
        inputs[0] = id;
        output[0] = 9;
        assert(System::invoke(invocation) == Result::Ok && output[0] == 0.0);
    }
    inputs[0] = nearestId;
    const double rejectedAttributes[] = {1.0, 5.0, 7.0, std::nan("")};
    for (const auto attr : rejectedAttributes)
    {
        inputs[4] = attr;
        output[0] = 9;
        assert(System::invoke(invocation) == Result::InvalidArgument && output[0] == 0.0);
    }

    // 0x1A..0x1D: attr/slot come from inputs[4]/inputs[8], not lanes 1/2.
    inputs = {};
    inputs[0] = nearestId;
    inputs[1] = 6.0;
    inputs[2] = 3.0;
    context.operation = 0x1A;
    inputs[4] = 0.0;
    assert(System::invoke(invocation) == Result::Ok && output[0] == 1.0);
    inputs[4] = 5.0;
    assert(System::invoke(invocation) == Result::Ok && output[0] == 1.5);
    inputs[4] = 7.0;
    inputs[8] = 0.0;
    assert(System::invoke(invocation) == Result::Ok && output[0] == 0.0);
    context.operation = 0x1C;
    inputs[4] = 1.0;
    inputs[8] = 0.0;
    assert(System::invoke(invocation) == Result::Ok);
    assert(output[0] == 1.0 && output[1] == 0.5 && output[2] == 0.25);
    inputs[0] = 12.0;
    assert(System::invoke(invocation) == Result::Ok);
    assert(output[0] == 0.0 && output[1] == 0.0 && output[2] == 0.0);
    inputs[0] = nearestId;
    inputs[8] = std::nan("");
    assert(System::invoke(invocation) == Result::Ok && output[0] == 0.0);
}
void neighborIndexTests()
{
    using cpu_particle_detail::NeighborIndex;
    using cpu_particle_detail::NeighborResult;
    using cpu_particle_detail::ParticleStorage;
    constexpr auto capacity = std::size_t{64};
    auto storage = ParticleStorage{};
    storage.initialize(capacity);
    auto seed = std::uint64_t{12345};
    auto next = [&seed]()
    {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>(seed >> 11) / 9007199254740992.0;
    };
    for (auto slot = std::size_t{}; slot < capacity; ++slot)
    {
        storage.active[slot] = slot % 5 != 3 ? 1 : 0;
        storage.id[slot] = 1000 - slot;
        for (auto axis = 0u; axis < 3; ++axis)
        {
            storage.position[axis][slot] = next() * 8.0 - 4.0;
        }
    }
    auto index = NeighborIndex{};
    index.reserve(capacity);
    assert(index.capture(storage, capacity) == Result::Ok);
    const double radii[] = {0.25, 0.75, 1.0, 1.5, 3.0, 6.0};
    for (const auto radius : radii)
    {
        for (auto slot = std::size_t{}; slot < capacity; ++slot)
        {
            if (!storage.active[slot])
            {
                continue;
            }
            const double position[3] = {storage.position[0][slot], storage.position[1][slot], storage.position[2][slot]};
            auto expectedCount = 0.0;
            auto expectedBest = radius;
            auto expectedId = std::uint64_t{};
            double sum[3] = {};
            for (auto other = std::size_t{}; other < capacity; ++other)
            {
                if (!storage.active[other] || storage.id[other] == storage.id[slot])
                {
                    continue;
                }
                const auto dx = storage.position[0][other] - position[0];
                const auto dy = storage.position[1][other] - position[1];
                const auto dz = storage.position[2][other] - position[2];
                const auto squared = dx * dx + dy * dy + dz * dz;
                if (!(squared < radius * radius))
                {
                    continue;
                }
                const auto distance = std::sqrt(squared);
                if (expectedCount == 0 || distance < expectedBest ||
                    (distance == expectedBest && storage.id[other] < expectedId))
                {
                    expectedBest = distance;
                    expectedId = storage.id[other];
                }
                ++expectedCount;
                sum[0] += storage.position[0][other];
                sum[1] += storage.position[1][other];
                sum[2] += storage.position[2][other];
            }
            auto result = NeighborResult{};
            assert(index.query(position, radius, 65536, storage.id[slot], result) == Result::Ok);
            assert(result.complete && result.count == expectedCount && result.found == (expectedCount != 0));
            assert(result.nearestDistance == expectedBest && result.nearestId == static_cast<double>(expectedId));
            for (auto axis = 0u; axis < 3; ++axis)
            {
                const auto center = expectedCount != 0 ? sum[axis] / expectedCount : position[axis];
                assert(std::abs(result.center[axis] - center) <= 1e-12);
            }
        }
    }
    // Six radii exceed the four lazily built levels; reused levels stay exact.
    assert(index.levelCount == NeighborIndex::maximumLevels);

    // Strict boundary, self exclusion, ID tie-break and empty fallbacks.
    auto small = ParticleStorage{};
    small.initialize(4);
    const double xs[] = {0.0, 1.0, -1.0, 0.5};
    const std::uint64_t smallIds[] = {7, 9, 8, 3};
    for (auto slot = 0u; slot < 4; ++slot)
    {
        small.active[slot] = slot < 3 ? 1 : 0;
        small.id[slot] = smallIds[slot];
        small.position[0][slot] = xs[slot];
    }
    auto exact = NeighborIndex{};
    exact.reserve(4);
    assert(exact.capture(small, 4) == Result::Ok);
    const double origin[3] = {0, 0, 0};
    auto result = NeighborResult{};
    assert(exact.query(origin, 1.0, 256, 7, result) == Result::Ok);
    assert(result.count == 0 && !result.found && result.nearestId == 0 && result.nearestDistance == 1.0);
    assert(result.center[0] == 0 && result.complete);
    assert(exact.query(origin, 1.5, 256, 7, result) == Result::Ok);
    assert(result.count == 2 && result.nearestId == 8 && result.nearestDistance == 1.0 && result.center[0] == 0);
    assert(exact.query(origin, 1.5, 256, 99, result) == Result::Ok);
    assert(result.count == 3 && result.nearestId == 7 && result.nearestDistance == 0);
    // Exhausting the search limit is reported, not hidden.
    assert(exact.query(origin, 1.5, 1, 7, result) == Result::Ok);
    assert(!result.complete && result.count == 0);
    // Invalid inputs fail visibly.
    const double invalid[3] = {std::numeric_limits<double>::quiet_NaN(), 0, 0};
    assert(exact.query(origin, 0.0, 256, 7, result) == Result::InvalidArgument);
    assert(exact.query(origin, -1.0, 256, 7, result) == Result::InvalidArgument);
    assert(exact.query(origin, std::numeric_limits<double>::infinity(), 256, 7, result) == Result::InvalidArgument);
    assert(exact.query(origin, 1.0, 0, 7, result) == Result::InvalidArgument);
    assert(exact.query(origin, 1.0, 1.5, 7, result) == Result::InvalidArgument);
    assert(exact.query(origin, 1.0, 65537, 7, result) == Result::InvalidArgument);
    assert(exact.query(invalid, 1.0, 256, 7, result) == Result::NonFinite);
    // A new capture invalidates the cached result.
    assert(exact.query(origin, 1.5, 256, 7, result) == Result::Ok && result.count == 2);
    small.active[1] = 0;
    assert(exact.capture(small, 4) == Result::Ok);
    assert(exact.query(origin, 1.5, 256, 7, result) == Result::Ok && result.count == 1 && result.nearestId == 8);
    small.position[1][2] = std::numeric_limits<double>::infinity();
    assert(exact.capture(small, 4) == Result::NonFinite && exact.count == 0);
}}
auto main(int argc, char** argv) -> int
{
    liberafx::cpu_particle_tests::topologyContinuationStorageTests();
    liberafx::cpu_particle_tests::privateRibbonProfileTests();
    liberafx::cpu_particle_tests::poolTests();
    liberafx::cpu_particle_tests::lifecycleJournalTests();
    liberafx::cpu_particle_tests::lifecycleJournalBatchTests();
    liberafx::cpu_particle_tests::lifecycleJournalMixedDeathTests();
    liberafx::cpu_particle_tests::lifecycleJournalEnableAllTests();
    liberafx::cpu_particle_tests::topologyWorldAndHostTests();
    liberafx::cpu_particle_tests::scopedNodeTests();
    liberafx::cpu_particle_tests::syntheticRibbonPlaybackTests();
    liberafx::cpu_particle_tests::neighborIndexTests();
    liberafx::cpu_particle_tests::readByIdOperationTests();
    liberafx::cpu_particle_tests::pathPositionTests();
    liberafx::cpu_particle_tests::pathPositionWorldTests();
    if (argc == 2)
    {
        liberafx::cpu_particle_tests::compiledFixture(argv[1]);
    }
    if (argc == 3 && std::strcmp(argv[1], "--material") == 0)
    {
        liberafx::cpu_particle_tests::materialFixture(argv[2]);
    }
    if (argc == 3 && std::strcmp(argv[1], "--material-z") == 0)
    {
        liberafx::cpu_particle_tests::materialFixture(argv[2], 2);
    }
    if (argc == 3 && std::strcmp(argv[1], "--material-high") == 0)
    {
        liberafx::cpu_particle_tests::materialFixture(argv[2], 0, true);
    }
    if (argc == 3 && std::strcmp(argv[1], "--material-dynamic") == 0)
    {
        liberafx::cpu_particle_tests::materialFixture(argv[2], 0, false, true);
    }
    return 0;
}
