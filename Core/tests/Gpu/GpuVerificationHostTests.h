#pragma once
#include "liberafx/engine/Gpu/LbGpuVerificationHost.h"
#include "../Vm/ProgramFixture.h"
#include <limits>

// Real Host forceTerminate generates the payload; ONLY the receipt below is
// synthetic. This establishes portable ownership/ACK, NOT GPU completion.
inline auto verifyGpuRootForceEvents() -> bool
{
    using liberafx::Result;
    using Host = liberafx::gpu::VerificationHostFrame;
    auto source = Host::Frame{}, terminal = Host::Frame{}, untouched = Host::Frame{};
    if (Host::create(Host::clockFixture(), 0, 0, source) != Result::Ok ||
        Host::prepare(source, 0.125, 0.125, 1, false, terminal, 1, true) != Result::NotReady ||
        terminal || Host::prepare(source, 0, 0, 1, true, terminal, 1, true) != Result::NotReady)
    {
        return false;
    }
    // Aborting a prepared force does not stop or change the source ledger.
    if (Host::prepare(source, 0, 0, 1, false, terminal, 1, true) != Result::Ok ||
        !terminal->terminal() || terminal->pendingEvents() != 1 || !source->emissionOpen() ||
        source->pendingEvents() != 0)
    {
        return false;
    }
    terminal.reset();
    if (Host::prepare(source, 0, 0, 1, false, terminal, 1, true) != Result::Ok)
    {
        return false;
    }
    auto receipt = std::array<std::uint32_t, 9>{1, 7, 0, 0, 0, 0, 2, 9, 0};
    if (terminal->validatePublication(source, 1, 0, receipt, receipt, 5) != Result::Ok ||
        terminal->emissionOpen() || terminal->events()[0].kind != liberafx::SpawnableHostEventKind::ForceTerminated)
    {
        return false;
    }
    ++receipt[5];
    if (terminal->validatePublication(source, 1, 0, receipt, receipt, 5) != Result::NotReady)
    {
        return false;
    }
    auto cursor = Host::EventCursor{};
    auto event = liberafx::SpawnableHostEvent{};
    if (terminal->claimEvent(cursor, event) != Result::Ok || cursor.sequence != 1 ||
        event.kind != liberafx::SpawnableHostEventKind::ForceTerminated || event.time != 0 ||
        event.instanceId != 0 || event.seed != 0 ||
        terminal->claimEvent(cursor, event) != Result::Busy)
    {
        return false;
    }
    auto wrong = cursor;
    ++wrong.sequence;
    if (terminal->acknowledgeEvent(wrong) != Result::NotReady)
    {
        return false;
    }
    wrong = cursor;
    ++wrong.frame.generation;
    if (terminal->acknowledgeEvent(wrong) != Result::NotReady ||
        terminal->pendingEvents() != 1 || terminal->acknowledgeEvent(cursor) != Result::Ok ||
        terminal->acknowledgeEvent(cursor) != Result::Ok || terminal->pendingEvents() != 0 ||
        terminal->claimEvent(cursor, event) != Result::NotReady ||
        Host::prepare(terminal, 0.125, 0.125, 1, false, untouched) != Result::NotReady || untouched)
    {
        return false;
    }
    terminal->cancelScope();
    if (terminal->acknowledgeEvent(cursor) != Result::NotReady || source->isCurrent())
    {
        return false;
    }
    // UnACKed and in-flight real events also become permanently stale.
    if (Host::create(Host::clockFixture(), 0, 0, source) != Result::Ok ||
        Host::prepare(source, 0, 0, 1, false, terminal, 1, true) != Result::Ok ||
        terminal->claimEvent(cursor, event) != Result::Ok)
    {
        return false;
    }
    source->cancelScope();
    return terminal->acknowledgeEvent(cursor) == Result::NotReady &&
        terminal->claimEvent(cursor, event) == Result::NotReady &&
        event.kind == liberafx::SpawnableHostEventKind::ForceTerminated;
}

inline auto verifyGpuHostTransactions() -> bool
{
    if (!verifyGpuRootForceEvents())
    {
        return false;
    }
    // REAL normal-progress Spawn -> Destroy/Stop from one fully owned, exact
    // canonical constant-lifetime VM pool. No synthetic event DATA here.
    {
        using Host = liberafx::gpu::VerificationHostFrame;
        using Result = liberafx::Result;
        const auto canonical = Host::eventFixture();
        {
            // The hand-written typed programs load in the real loader.
            auto builtinCount = std::size_t{};
            auto builtins = liberafx::builtinNodes(builtinCount);
            auto signal = liberafx::CustomNodeDescriptor{};
            signal.typeId[15] = 77;
            signal.abiVersion = 1;
            signal.execution = liberafx::CustomExecution::Signal;
            signal.branchCount = 1;
            signal.function = [](liberafx::CustomNodeInvocation&) noexcept { return Result::Ok; };
            auto registry = std::vector<liberafx::CustomNodeDescriptor>(builtins, builtins + builtinCount);
            registry.push_back(signal);
            auto bindings = std::vector<liberafx::CustomNodeBinding>(2);
            auto program = liberafx::Program{};
            if (liberafx::Program::load(canonical.parentBytecode.data(), canonical.parentBytecode.size(), registry.data(),
                    registry.size(), bindings.data(), bindings.size(), program) != Result::Ok ||
                liberafx::Program::load(canonical.templates[0].bytecode.data(), canonical.templates[0].bytecode.size(),
                    program) != Result::Ok)
            {
                return false;
            }
        }
        auto source = Host::Frame{}, spawned = Host::Frame{}, ended = Host::Frame{}, unused = Host::Frame{};
        if (Host::create(Host::eventFixture(), 0, 0, source) != Result::Ok || source->pendingEvents() != 0 ||
            Host::prepare(source, 0.125, 0.125, 1, false, spawned, 2, false, true) != Result::Ok ||
            spawned->terminal() || !spawned->emissionOpen() || spawned->pendingEvents() != 1 ||
            spawned->events()[0].kind != liberafx::SpawnableHostEventKind::Spawn ||
            spawned->events()[0].time != 0.125 ||
            Host::prepare(spawned, 0.375, 0.25, 1, false, unused, 2) != Result::Busy || unused)
        {
            return false;
        }
        const auto firstEvent = spawned->events()[0];
        spawned.reset(); // Abort must not spawn in the active source pool.
        if (source->pendingEvents() != 0 ||
            Host::prepare(source, 0.125, 0.125, 1, false, spawned, 2, false, true) != Result::Ok ||
            spawned->events()[0].instanceId != firstEvent.instanceId ||
            spawned->events()[0].seed != firstEvent.seed)
        {
            return false;
        }
        const auto progressReceipt = std::array<std::uint32_t, 9>{1,7,0,1,0,1,2,9,0};
        if (spawned->validatePublication(source, 2, 0, progressReceipt, progressReceipt, 5) != Result::Ok)
        {
            return false; // CPU audit only; receipt remains explicitly synthetic.
        }
        auto cursor = Host::EventCursor{};
        auto event = liberafx::SpawnableHostEvent{};
        if (spawned->claimEvent(cursor, event) != Result::Ok || spawned->acknowledgeEvent(cursor) != Result::Ok ||
            Host::prepare(spawned, 0.375, 0.25, 1, false, ended, 3) != Result::Ok ||
            ended->terminal() || !ended->emissionOpen() || ended->pendingEvents() != 2 ||
            ended->events()[0].kind != liberafx::SpawnableHostEventKind::Destroy ||
            ended->events()[1].kind != liberafx::SpawnableHostEventKind::Stop ||
            ended->events()[0].time != 0.375 || ended->events()[1].time != 0.375 ||
            ended->acknowledgeEvent(cursor) != Result::NotReady)
        {
            return false;
        }
        if (ended->claimEvent(cursor, event) != Result::Ok || cursor.sequence != 1 ||
            ended->acknowledgeEvent(cursor) != Result::Ok || ended->claimEvent(cursor, event) != Result::Ok ||
            cursor.sequence != 2)
        {
            return false;
        }
        source->cancelScope(); // stop/reset invalidates an actual in-flight batch.
        if (ended->acknowledgeEvent(cursor) != Result::NotReady)
        {
            return false;
        }
        auto unsupported = Host::eventFixture();
        unsupported.templates[0].cpuPrograms.push_back(1);
        if (Host::create(std::move(unsupported), 0, 0, unused) != Result::NotReady || unused)
        {
            return false;
        }
    }
    using liberafx::Result;
    using liberafx::gpu::VerificationHostFrame;
    using Frame = VerificationHostFrame::Frame;
    // Synthetic owned event DATA tests exercise the exact batch used by Host
    // frames, not a second model. Real nonempty root force is covered above;
    // multi-event child/signal DATA below is still synthetic, not Host support.
    auto epoch = std::make_shared<liberafx::gpu::GenerationEpoch>();
    auto batch = liberafx::gpu::VerificationEventBatch({42, 3, 5, 1},
        liberafx::gpu::captureGeneration(epoch));
    auto eventData = liberafx::SpawnableHostEvent{};
    eventData.kind = liberafx::SpawnableHostEventKind::Signal;
    eventData.seed = 7;
    if (batch.append(eventData) != Result::Ok)
    {
        return false;
    }
    eventData.seed = 8;
    if (batch.append(eventData) != Result::Ok)
    {
        return false;
    }
    batch.seal();
    auto eventCursor = VerificationHostFrame::EventCursor{};
    if (batch.append(eventData) != Result::NotReady ||
        batch.claim(eventCursor, eventData) != Result::Ok || eventCursor.sequence != 1 || eventData.seed != 7 ||
        batch.claim(eventCursor, eventData) != Result::Busy || batch.pending() != 2)
    {
        return false;
    }
    auto invalidCursor = eventCursor;
    ++invalidCursor.sequence;
    if (batch.acknowledge(invalidCursor) != Result::NotReady || !batch.inFlight() ||
        batch.acknowledge(eventCursor) != Result::Ok || batch.acknowledge(eventCursor) != Result::Ok ||
        batch.pending() != 1 || batch.inFlight())
    {
        return false;
    }
    invalidCursor = eventCursor;
    ++invalidCursor.frame.revision;
    if (batch.acknowledge(invalidCursor) != Result::NotReady ||
        batch.claim(eventCursor, eventData) != Result::Ok || eventCursor.sequence != 2 || eventData.seed != 8)
    {
        return false;
    }
    if (batch.acknowledge({{42, 3, 5, 1}, 1}) != Result::Ok || !batch.inFlight())
    {
        return false; // A duplicate OLD ACK must not release the NEXT claim.
    }
    epoch->close(); // Ambiguous delivery: cancellation, never redelivery.
    if (batch.acknowledge(eventCursor) != Result::NotReady ||
        batch.claim(eventCursor, eventData) != Result::NotReady)
    {
        return false;
    }
    auto boundedEpoch = std::make_shared<liberafx::gpu::GenerationEpoch>();
    auto eventBound = liberafx::gpu::VerificationEventBatch({43, 4, 6, 1},
        liberafx::gpu::captureGeneration(boundedEpoch));
    for (auto index = 0u; index < 256; ++index)
    {
        eventData.seed = index;
        if (eventBound.append(eventData) != Result::Ok)
        {
            return false;
        }
    }
    if (eventBound.append(eventData) != Result::InsufficientWork || eventBound.pending() != 256)
    {
        return false;
    }
    eventBound.seal();
    for (auto index = 0u; index < 256; ++index)
    {
        if (eventBound.claim(eventCursor, eventData) != Result::Ok ||
            eventCursor.sequence != index + 1 || eventData.seed != index ||
            eventBound.acknowledge(eventCursor) != Result::Ok)
        {
            return false;
        }
    }
    if (eventBound.pending() != 0 || eventBound.claim(eventCursor, eventData) != Result::NotReady ||
        eventBound.acknowledge(eventCursor) != Result::Ok)
    {
        return false;
    }
    boundedEpoch->invalidate();
    if (eventBound.acknowledge(eventCursor) != Result::NotReady)
    {
        return false;
    }
    auto source = Frame{};
    if (VerificationHostFrame::create(VerificationHostFrame::clockFixture(), 0.875, 0.875, source) != Result::Ok)
    {
        return false;
    }
    auto valueMatches = [](const Frame& frame, std::uint8_t node, double expected)
    {
        auto id = std::array<std::uint8_t, 16>{};
        id[15] = node;
        auto value = std::array<double, 4>{};
        auto width = std::uint8_t{};
        return frame->rootValue(id.data(), value.data(), width) == Result::Ok &&
            width == 1 && value[0] == expected;
    };
    auto first = Frame{}, sibling = Frame{};
    if (!valueMatches(source, 1, 0.875) ||
        VerificationHostFrame::prepare(source, 1.0, 0.125, 1, false, first) != Result::Ok ||
        VerificationHostFrame::prepare(source, 1.0, 0.125, 1, false, sibling) != Result::Ok ||
        !first->isPreparedFrom(source) || !sibling->isPreparedFrom(source) ||
        first->isPreparedFrom(sibling) || !valueMatches(first, 1, 1.0) ||
        !valueMatches(source, 1, 0.875) || !source->events().empty())
    {
        return false;
    }
    first.reset(); // Abort must not execute a compensating mutation on the source.
    if (VerificationHostFrame::prepare(source, 1.0, 0.125, 1, false, first) != Result::Ok ||
        !valueMatches(first, 1, 1.0) || !valueMatches(source, 1, 0.875))
    {
        return false;
    }
    auto unchanged = first;
    if (VerificationHostFrame::prepare(source, 0.5, 0.125, 1, false, first) != Result::InvalidArgument ||
        first != unchanged ||
        VerificationHostFrame::prepare(source, 1.0, 0.125,
            std::numeric_limits<double>::quiet_NaN(), false, first) != Result::InvalidArgument || first != unchanged)
    {
        return false;
    }
    auto foreign = Frame{};
    if (VerificationHostFrame::create(VerificationHostFrame::clockFixture(), 0.875, 0.875, foreign) != Result::Ok ||
        first->isPreparedFrom(foreign))
    {
        return false;
    }
    // CPU-only publication contract, deliberately synthetic receipts. These
    // checks DO NOT establish execution/fence completion on any GPU backend.
    const auto sourceStamp = source->stamp();
    const auto firstStamp = first->stamp();
    const auto receipt = std::array<std::uint32_t, 9>{1, 7, 0, 1, 0, 1, 2, 9, 0};
    if (sourceStamp.generation == 0 || sourceStamp.revision != 1 || firstStamp.revision != 2 ||
        firstStamp.generation != sourceStamp.generation ||
        first->validatePublication(source, 1, 0, receipt, receipt, 5) != Result::Ok ||
        first->validatePublication(source, 2, 0, receipt, receipt, 5) != Result::NotReady ||
        first->validatePublication(sibling, 1, 0, receipt, receipt, 5) != Result::NotReady ||
        first->validatePublication(foreign, 1, 0, receipt, receipt, 5) != Result::NotReady ||
        first->validatePublication(source, 1, 0, receipt, receipt, 6) != Result::NotReady ||
        first->validatePublication(source, 1, 0xfffffffeu, receipt, receipt, 1) != Result::NotReady)
    {
        return false;
    }
    for (auto fault = 0u; fault < 6; ++fault)
    {
        auto corrupted = receipt;
        switch (fault)
        {
        case 0: corrupted[0] = 3; break; // Ready | Failed is never success.
        case 1: corrupted[1] = 0; break; // Zero scope.
        case 2: corrupted[7] = 0; break; // Zero nonce.
        case 3: corrupted[4] = 0x80000000u; break; // IDs are 63-bit.
        case 4: corrupted[6] = 5; break; // Source selector, not candidate.
        case 5: corrupted[2] = 0x80000000u; break;
        }
        if (first->validatePublication(source, 1, 0, corrupted, corrupted, 5) != Result::NotReady)
        {
            return false;
        }
    }
    auto revised = Frame{};
    if (VerificationHostFrame::prepare(source, 1.0, 0.125, 1, false, revised, 2) != Result::Ok ||
        revised->stamp().inputRevision != 2 ||
        revised->validatePublication(source, 2, 0, receipt, receipt, 5) != Result::Ok ||
        revised->validatePublication(source, 1, 0, receipt, receipt, 5) != Result::NotReady ||
        VerificationHostFrame::prepare(revised, 1.125, 0.125, 1, false, first, 1) != Result::NotReady ||
        first != unchanged)
    {
        return false;
    }
    auto cursor = VerificationHostFrame::EventCursor{firstStamp, 42};
    auto noEvent = liberafx::SpawnableHostEvent{};
    noEvent.seed = 123;
    if (first->pendingEvents() != 0 || first->claimEvent(cursor, noEvent) != Result::NotReady ||
        cursor.sequence != 42 || noEvent.seed != 123 ||
        first->acknowledgeEvent({firstStamp, 1}) != Result::NotReady)
    {
        return false; // Empty ledger is NOT evidence of nonempty event delivery.
    }
    auto unsupported = VerificationHostFrame::clockFixture();
    unsupported.templates.emplace_back();
    if (VerificationHostFrame::create(std::move(unsupported), 0, 0, first) != Result::NotReady || first != unchanged)
    {
        return false;
    }
    unsupported = VerificationHostFrame::clockFixture();
    unsupported.gameIoPorts.emplace_back();
    if (VerificationHostFrame::create(std::move(unsupported), 0, 0, first) != Result::NotReady || first != unchanged)
    {
        return false;
    }
    unsupported = VerificationHostFrame::clockFixture();
    unsupported.parentBytecode[runtime_test_fixture::blockPayloadOffset(unsupported.parentBytecode, "TYPE")] ^= 1; // Unregistered/project callback, never executed.
    if (VerificationHostFrame::create(std::move(unsupported), 0, 0, first) != Result::NotReady || first != unchanged)
    {
        return false;
    }

    // Stateful REAL VM: Remaining Time captures the FIRST Frame Delta at age
    // zero. Recreating only the latest interval would capture .0625, not .25.
    auto package = VerificationHostFrame::clockFixture();
    auto old = std::vector<std::uint8_t>(16 + 2 * 256, 0);
    std::memcpy(old.data(), "LFXB", 4);
    old[4] = 3; old[8] = 2;
    constexpr auto frameDelta = std::array<std::uint8_t, 16>{
        0xc9,0x82,0xe1,0xbe,0x8f,0x78,0x4d,0x28,0x9a,0x65,0x4f,0x4a,0xa4,0x52,0x49,0xe7};
    for (auto record = 0u; record < 2; ++record)
    {
        auto* op = old.data() + 16 + record * 256;
        op[15] = static_cast<std::uint8_t>(record + 1);
        op[16] = 40; op[17] = 1; op[40] = 1;
        std::copy(frameDelta.begin(), frameDelta.end(), op + 24);
        for (auto index = 0u; index < 4; ++index)
        {
            runtime_test_fixture::put32(old, 16 + record * 256 + 48 + index * 8, UINT32_MAX);
            runtime_test_fixture::put32(old, 16 + record * 256 + 208 + index * 4, UINT32_MAX);
        }
    }
    old[272 + 18] = 1;
    constexpr auto lifetime = std::array<std::uint8_t, 16>{
        0x4a,0x94,0xe8,0x82,0x39,0xe8,0x4e,0xfb,0x92,0xc7,0x18,0,0,0,0,1};
    std::copy(lifetime.begin(), lifetime.end(), old.begin() + 272 + 24);
    runtime_test_fixture::put32(old, 272 + 48, 0); // Capture node zero, component zero.
    old[272 + 52] = 1; // Input width is 1 scalar.
    package.parentBytecode = runtime_test_fixture::promoteSimpleProgram(old);
    auto captured = Frame{}, progressed = Frame{}, scaled = Frame{};
    if (VerificationHostFrame::create(std::move(package), 0.125, 0.25, captured) != Result::Ok ||
        !valueMatches(captured, 2, 0.125) ||
        VerificationHostFrame::prepare(captured, 0.1875, 0.0625, 1, false, progressed) != Result::Ok ||
        !valueMatches(progressed, 2, 0.0625) || !valueMatches(captured, 2, 0.125) ||
        VerificationHostFrame::prepare(progressed, 0.25, 0.0625, 0.5, false, scaled) != Result::Ok ||
        scaled->clock().effectTime != 0.21875 || scaled->clock().effectDelta != 0.03125 ||
        !valueMatches(scaled, 2, 0.03125))
    {
        return false;
    }
    // Natural-end state is private too. This strict root-only subset has NO
    // child/signal events: empty ledgers are not general event rollback coverage.
    auto ended = Frame{};
    if (VerificationHostFrame::prepare(source, 1.0, 0.125, 1, true, ended) != Result::Ok ||
        ended->emissionOpen() || !source->emissionOpen() ||
        ended->validatePublication(source, 1, 0, receipt, receipt, 5) != Result::NotReady ||
        !ended->events().empty() || !source->events().empty() || !valueMatches(source, 1, 0.875))
    {
        return false;
    }
    auto bounded = source;
    for (auto index = 0u; index < 255; ++index)
    {
        auto next = Frame{};
        if (VerificationHostFrame::prepare(bounded, bounded->clock().realTime + 0.125, 0.125, 1, false, next) != Result::Ok)
        {
            return false;
        }
        bounded = std::move(next);
    }
    if (VerificationHostFrame::prepare(bounded, bounded->clock().realTime + 0.125, 0.125, 1, false, first) !=
        Result::InsufficientWork || first != unchanged)
    {
        return false;
    }
    source->cancelScope();
    if (source->isCurrent() || sibling->isCurrent() || bounded->isCurrent() || ended->isCurrent() ||
        VerificationHostFrame::prepare(source, 1.0, 0.125, 1, false, first) != Result::NotReady ||
        first != unchanged || !foreign->isCurrent() || !captured->isCurrent() ||
        first->validatePublication(source, 1, 0, receipt, receipt, 5) != Result::NotReady ||
        first->acknowledgeEvent({firstStamp, 1}) != Result::NotReady)
    {
        return false;
    }
    return true;
}
