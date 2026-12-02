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
