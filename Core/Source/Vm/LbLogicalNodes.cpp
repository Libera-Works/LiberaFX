#include "LbLogicalNodes.h"
#include "LbPhasePrimitives.h"
#include "LbValueNoteTexts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace liberafx {
namespace logical_nodes_detail {

constexpr auto compareTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x01};
constexpr auto andTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x02};
constexpr auto orTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x03};
constexpr auto signalToNumberTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x04};
constexpr auto loopClockTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x05};
constexpr auto qualityBranchTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x06};
constexpr auto signalCaptureTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x07};

constexpr auto emissionBurstTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x08};

constexpr auto temporal1TypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x09};

constexpr auto temporal2TypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x0a};

constexpr auto temporal3TypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x0b};

constexpr auto temporal4TypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x0c};

constexpr auto temporal5TypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x0d};

constexpr auto variableValueTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x01, 0x33};

constexpr auto variableSetTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x01, 0x34};

constexpr auto compareAbiVersion = std::uint32_t{1};
constexpr auto gateAbiVersion = std::uint32_t{1};
constexpr auto signalToNumberAbiVersion = std::uint32_t{1};
constexpr auto sameUpdateMode = std::uint8_t{0};
constexpr auto accumulateMode = std::uint8_t{1};
constexpr auto pulseMode = std::uint8_t{0};
constexpr auto latchMode = std::uint8_t{1};
constexpr auto counterMode = std::uint8_t{2};
constexpr auto maximumExactCounter = std::uint64_t{9007199254740991};

struct alignas(16) CompareState final {
    bool previousCondition = false;
    bool pendingCondition = false;
    bool pendingCommit = false;
};

struct alignas(16) GateState final {
    std::uint64_t accumulatedMask = 0;
    std::uint64_t sameUpdateMask = 0;
    std::uint64_t updateTick = 0;
    std::uint64_t emittedTick = 0;
    std::uint64_t pendingUpdateTick = 0;
    bool hasUpdateTick = false;
    bool hasEmittedTick = false;
    bool pendingUpdate = false;
    bool pendingSameUpdateReset = false;
};

struct alignas(16) SignalToNumberState final {
    std::uint64_t count = 0;
    bool latched = false;
};

struct alignas(16) SignalValueState final {
    std::array<double, 4> value{};
};

auto updateSignalValue(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (invocation.state == nullptr || invocation.stateBytes < sizeof(SignalValueState) ||
        invocation.outputs == nullptr || invocation.outputWidth < 1 || invocation.outputWidth > 4)
        return Result::InvalidArgument;
    auto state = static_cast<SignalValueState*>(invocation.state);
    std::copy_n(state->value.data(), invocation.outputWidth, invocation.outputs);
    invocation.emittedBranches = 0;
    return Result::Ok;
}

auto onQualitySignal(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (invocation.quality == nullptr || invocation.signalInputSlot != 0 ||
        (invocation.configuration & 0xffff0000u) != 0 || invocation.outputWidth != 1)
        return Result::InvalidArgument;
    auto result = updateSignalValue(invocation);
    if (result != Result::Ok) return result;
    auto selected = false;
    result = compareHostQuality(*invocation.quality,
        static_cast<QualityComparison>(invocation.configuration & 0xffu),
        static_cast<HostQualityTier>((invocation.configuration >> 8u) & 0xffu), selected);
    if (result != Result::Ok) return result;
    auto state = static_cast<SignalValueState*>(invocation.state);
    state->value[0] = invocation.outputs[0] = selected ? 1 : 0;
    invocation.emittedBranches = selected ? 1 : 2;
    return Result::Ok;
}

auto onCaptureSignal(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (invocation.inputs == nullptr || invocation.inputCount != 1 ||
        invocation.inputWidths == nullptr || invocation.inputWidths[0] != 4 ||
        invocation.signalInputSlot != 0 || invocation.outputWidth != 4 || invocation.configuration != 0)
        return Result::InvalidArgument;
    auto result = updateSignalValue(invocation);
    if (result != Result::Ok) return result;
    for (auto lane = 0u; lane < 4; ++lane)
        if (!std::isfinite(invocation.inputs[lane])) return Result::NonFinite;
    auto state = static_cast<SignalValueState*>(invocation.state);
    std::copy_n(invocation.inputs, 4, state->value.data());
    std::copy_n(invocation.inputs, 4, invocation.outputs);
    invocation.captureSignalValue = true;
    invocation.emittedBranches = 1;
    return Result::Ok;
}

auto onEmissionBurst(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (invocation.inputs == nullptr || invocation.inputCount != 1 || invocation.inputWidths == nullptr || invocation.inputWidths[0] != 1 || invocation.signalInputSlot != 0 || invocation.outputWidth != 1 || invocation.configuration != 0) return Result::InvalidArgument;
    const auto result = updateSignalValue(invocation);
    if (result != Result::Ok) return result;
    auto count = invocation.inputs[0];
    const auto wrong = value_notes::wholeCount(count);
    auto state = static_cast<SignalValueState*>(invocation.state);
    state->value[0] = invocation.outputs[0] = state->value[0] + count;
    invocation.emittedBranches = 1;
    if (!wrong) return Result::Ok;
    invocation.note = &value_notes::kLbBurst;
    return Result::ValueReplaced;
}

#include "LbTemporalNodes.h"
#include "LbVariableNodes.h"

struct LoopValues final {
    LoopClock clock{};
    FutureBoundaryArm arm{};
    LoopSample sample{};
    double time = 0;
    bool initialized = false;
    bool still = false;
};

struct alignas(16) LoopState final {
    LoopValues value{};
    LoopValues pending{};
    bool pendingCommit = false;
};

auto sampleLoop(LogicalNodeInvocation& invocation, bool reset) noexcept -> Result
{
    if (invocation.state == nullptr || invocation.stateBytes < sizeof(LoopState) ||
        invocation.inputs == nullptr || invocation.inputCount != 4 ||
        invocation.inputWidths == nullptr || invocation.outputs == nullptr ||
        invocation.outputWidth != 4 || invocation.configuration != 0)
        return Result::InvalidArgument;
    for (auto index = 0u; index < 4; ++index)
        if (invocation.inputWidths[index] != 1 || !std::isfinite(invocation.inputs[index * 4]))
            return Result::InvalidArgument;
    auto time = invocation.inputs[0] == -1 ? invocation.time : invocation.inputs[0];
    auto length = invocation.inputs[4];
    auto count = invocation.inputs[8];
    auto bounded = invocation.inputs[12];
    if (bounded != 0 && bounded != 1) return Result::InvalidArgument;
    // #581: a time or a length below 0 is 0, a number of loops is rounded down.
    const auto most = static_cast<double>(maximumExactCounter);
    const auto wrong = time < 0 || length < 0 || !(count >= 0 && count <= most) || std::trunc(count) != count;
    if (wrong)
    {
        time = std::max(time, 0.0);
        length = std::max(length, 0.0);
        count = std::floor(std::clamp(count, 0.0, most));
        invocation.note = &value_notes::kLbLoop;
    }
    auto state = static_cast<LoopState*>(invocation.state);
    auto next = state->value;
    if (reset || !next.initialized || time < next.time)
    {
        // #581: loops without an end and without a length, or more of them than a number can count, are a clock that stands still at 0.
        next.still = bounded == 0 && length == 0;
        auto result = next.clock.reset(reset ? time : 0, next.still ? 1 : length, bounded != 0,
            static_cast<std::uint64_t>(count));
        if (result != Result::Ok) return result;
        next.arm.clear();
        next.sample = {};
        next.initialized = true;
    }
    auto sample = LoopSample{};
    if (!next.still)
    {
        const auto result = next.clock.advance(time, sample);
        if (result != Result::Ok && result != Result::CounterOverflow) return result;
        next.still = result == Result::CounterOverflow || sample.boundaryCount > maximumExactCounter;
    }
    if (next.still)
    {
        sample = {};
        next.arm.clear();
        invocation.note = &value_notes::kLbLoop;
    }
    invocation.emittedBranches = (sample.boundariesCrossed != 0 ? std::uint64_t{1} : 0) |
        (sample.complete && !next.sample.complete ? std::uint64_t{2} : 0) |
        (next.arm.consume(sample) ? std::uint64_t{4} : 0);
    next.sample = sample;
    next.time = time;
    invocation.outputs[0] = sample.loopTime;
    invocation.outputs[1] = static_cast<double>(sample.loopIndex);
    invocation.outputs[2] = static_cast<double>(sample.boundaryCount);
    invocation.outputs[3] = sample.complete ? 1 : 0;
    state->pending = next;
    state->pendingCommit = true;
    return wrong || next.still ? Result::ValueReplaced : Result::Ok;
}

auto updateLoop(LogicalNodeInvocation& invocation) noexcept -> Result
{
    return sampleLoop(invocation, false);
}

auto commitLoop(LogicalNodeInvocation& invocation) noexcept -> void
{
    if (invocation.state == nullptr || invocation.stateBytes < sizeof(LoopState)) return;
    auto state = static_cast<LoopState*>(invocation.state);
    if (!state->pendingCommit) return;
    state->value = state->pending;
    state->pendingCommit = false;
}

auto onLoopSignal(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (invocation.signalInputSlot > 1) return Result::InvalidArgument;
    auto result = sampleLoop(invocation, invocation.signalInputSlot == 1);
    if (result != Result::Ok && result != Result::ValueReplaced) return result;
    auto state = static_cast<LoopState*>(invocation.state);
    if (invocation.signalInputSlot == 0 && !state->pending.sample.complete)
        state->pending.arm.arm(state->pending.sample);
    commitLoop(invocation);
    return result;
}

auto isValidInvocation(const LogicalNodeInvocation& invocation, std::size_t stateBytes) noexcept -> bool
{
    return invocation.state != nullptr && invocation.stateBytes >= stateBytes &&
        invocation.outputs != nullptr && invocation.outputWidth == 1;
}

auto compareOperation(double left, double right, std::uint8_t operation) noexcept -> bool
{
    switch (operation)
    {
    case 0: return left < right;
    case 1: return left <= right;
    case 2: return left == right;
    case 3: return left != right;
    case 4: return left >= right;
    case 5: return left > right;
    default: return false;
    }
}

auto updateCompare(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (!isValidInvocation(invocation, sizeof(CompareState)) ||
        invocation.inputs == nullptr || invocation.inputCount != 2 ||
        invocation.inputWidths == nullptr || invocation.inputWidths[0] != 1 ||
        invocation.inputWidths[1] != 1)
        return Result::InvalidArgument;

    auto operation = static_cast<std::uint8_t>(invocation.configuration & 0xffu);
    auto mode = static_cast<std::uint8_t>((invocation.configuration >> 8u) & 0xffu);
    if ((invocation.configuration & 0xffff0000u) != 0 || operation > 5 || mode > 1)
        return Result::InvalidValueType;

    auto* state = static_cast<CompareState*>(invocation.state);
    auto isTrue = compareOperation(invocation.inputs[0], invocation.inputs[4], operation);
    auto shouldEmit = mode == 0 ? isTrue && !state->previousCondition : isTrue;
    state->pendingCondition = isTrue;
    state->pendingCommit = true;
    invocation.outputs[0] = isTrue ? 1.0 : 0.0;
    invocation.emittedBranches = shouldEmit ? std::uint64_t{1} : std::uint64_t{0};
    return Result::Ok;
}

auto commitCompare(LogicalNodeInvocation& invocation) noexcept -> void
{
    if (!isValidInvocation(invocation, sizeof(CompareState))) return;
    auto* state = static_cast<CompareState*>(invocation.state);
    if (!state->pendingCommit) return;
    state->previousCondition = state->pendingCondition;
    state->pendingCommit = false;
}

auto updateAnd(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (!isValidInvocation(invocation, sizeof(GateState)))
        return Result::InvalidArgument;
    if (invocation.configuration > accumulateMode) return Result::InvalidValueType;
    auto* state = static_cast<GateState*>(invocation.state);
    if (!state->hasUpdateTick || state->updateTick != invocation.eventTick)
    {
        state->pendingSameUpdateReset = true;
        state->pendingUpdateTick = invocation.eventTick;
        state->pendingUpdate = true;
    }
    invocation.outputs[0] = 0;
    invocation.emittedBranches = 0;
    return Result::Ok;
}

auto commitAnd(LogicalNodeInvocation& invocation) noexcept -> void
{
    if (!isValidInvocation(invocation, sizeof(GateState))) return;
    auto* state = static_cast<GateState*>(invocation.state);
    if (!state->pendingUpdate) return;
    if (state->pendingSameUpdateReset) state->sameUpdateMask = 0;
    state->updateTick = state->pendingUpdateTick;
    state->hasUpdateTick = true;
    state->pendingUpdate = false;
    state->pendingSameUpdateReset = false;
}

auto updateOr(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (!isValidInvocation(invocation, sizeof(GateState)) || invocation.configuration != 0)
        return Result::InvalidArgument;
    invocation.outputs[0] = 0;
    invocation.emittedBranches = 0;
    return Result::Ok;
}

auto onAndSignal(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (!isValidInvocation(invocation, sizeof(GateState)) || invocation.signalInputSlot > 2 ||
        invocation.configuration > accumulateMode)
        return Result::InvalidArgument;

    auto* state = static_cast<GateState*>(invocation.state);
    invocation.emittedBranches = 0;
    if (invocation.signalInputSlot == 2)
    {
        state->accumulatedMask = 0;
        state->sameUpdateMask = 0;
        invocation.outputs[0] = 0;
        return Result::Ok;
    }

    if (state->hasEmittedTick && state->emittedTick == invocation.eventTick)
        return Result::Ok;

    auto slotMask = std::uint64_t{1} << invocation.signalInputSlot;
    auto& arrivedMask = invocation.configuration == sameUpdateMode
        ? state->sameUpdateMask : state->accumulatedMask;
    arrivedMask |= slotMask;
    if ((arrivedMask & std::uint64_t{0x3}) != std::uint64_t{0x3})
        return Result::Ok;

    arrivedMask = 0;
    state->emittedTick = invocation.eventTick;
    state->hasEmittedTick = true;
    invocation.outputs[0] = 1;
    invocation.emittedBranches = 1;
    return Result::Ok;
}

auto onOrSignal(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (!isValidInvocation(invocation, sizeof(GateState)) || invocation.signalInputSlot > 2 ||
        invocation.configuration != 0)
        return Result::InvalidArgument;

    auto* state = static_cast<GateState*>(invocation.state);
    invocation.emittedBranches = 0;
    if (invocation.signalInputSlot == 2)
    {
        invocation.outputs[0] = 0;
        return Result::Ok;
    }
    if (state->hasEmittedTick && state->emittedTick == invocation.eventTick)
        return Result::Ok;

    state->emittedTick = invocation.eventTick;
    state->hasEmittedTick = true;
    invocation.outputs[0] = 1;
    invocation.emittedBranches = 1;
    return Result::Ok;
}

auto updateSignalToNumber(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (!isValidInvocation(invocation, sizeof(SignalToNumberState)) ||
        invocation.configuration > counterMode)
        return Result::InvalidArgument;

    auto* state = static_cast<SignalToNumberState*>(invocation.state);
    invocation.outputs[0] = invocation.configuration == latchMode && state->latched ? 1.0 :
        invocation.configuration == counterMode ? static_cast<double>(state->count) : 0.0;
    invocation.emittedBranches = 0;
    return Result::Ok;
}

auto onSignalToNumber(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (!isValidInvocation(invocation, sizeof(SignalToNumberState)) ||
        invocation.signalInputSlot > 1 || invocation.configuration > counterMode)
        return Result::InvalidArgument;

    auto* state = static_cast<SignalToNumberState*>(invocation.state);
    invocation.emittedBranches = 0;
    if (invocation.signalInputSlot == 1)
    {
        state->count = 0;
        state->latched = false;
        invocation.outputs[0] = 0;
        return Result::Ok;
    }

    switch (invocation.configuration)
    {
    case pulseMode:
        invocation.outputs[0] = 1;
        return Result::Ok;
    case latchMode:
        state->latched = true;
        invocation.outputs[0] = 1;
        return Result::Ok;
    case counterMode:
        // The largest number that can be counted stays (#581): 4.8 million years at 60 Signals a second.
        state->count = std::min(state->count + 1, maximumExactCounter);
        invocation.outputs[0] = static_cast<double>(state->count);
        return Result::Ok;
    default:
        return Result::InvalidValueType;
    }
}

auto makeDescriptor(const std::array<std::uint8_t, 16>& typeId, std::uint32_t abiVersion,
                    std::uint8_t inputCount, std::array<std::uint8_t, 4> inputWidths,
                    std::uint8_t parameterCount, std::uint8_t signalInputCount,
                    std::uint8_t outputWidth, std::uint8_t signalBranchCount,
                    std::size_t stateBytes, std::size_t stateAlignment,
                    LogicalNodeUpdate update, LogicalNodeSignal onSignal,
                    LogicalNodeCommit commit = nullptr) noexcept -> LogicalNodeDescriptor
{
    auto descriptor = LogicalNodeDescriptor{};
    std::memcpy(descriptor.typeId, typeId.data(), typeId.size());
    descriptor.abiVersion = abiVersion;
    descriptor.inputCount = inputCount;
    std::copy(inputWidths.begin(), inputWidths.end(), descriptor.inputWidths);
    descriptor.parameterCount = parameterCount;
    descriptor.signalInputCount = signalInputCount;
    descriptor.outputWidth = outputWidth;
    descriptor.signalBranchCount = signalBranchCount;
    descriptor.stateBytes = stateBytes;
    descriptor.stateAlignment = stateAlignment;
    descriptor.update = update;
    descriptor.onSignal = onSignal;
    descriptor.commit = commit;
    return descriptor;
}

const auto descriptors = std::array<LogicalNodeDescriptor, 15>{
    makeDescriptor(compareTypeId, compareAbiVersion, 2, {1, 1, 0, 0}, 2, 0, 1, 1,
        sizeof(CompareState), alignof(CompareState), updateCompare, nullptr, commitCompare),
    makeDescriptor(andTypeId, gateAbiVersion, 0, {}, 1, 3, 1, 1,
        sizeof(GateState), alignof(GateState), updateAnd, onAndSignal, commitAnd),
    makeDescriptor(orTypeId, gateAbiVersion, 0, {}, 0, 3, 1, 1,
        sizeof(GateState), alignof(GateState), updateOr, onOrSignal),
    makeDescriptor(signalToNumberTypeId, signalToNumberAbiVersion, 0, {}, 1, 2, 1, 0,
        sizeof(SignalToNumberState), alignof(SignalToNumberState),
        updateSignalToNumber, onSignalToNumber),
    makeDescriptor(loopClockTypeId, 1, 4, {1, 1, 1, 1}, 0, 2, 4, 3,
        sizeof(LoopState), alignof(LoopState), updateLoop, onLoopSignal, commitLoop),
    makeDescriptor(qualityBranchTypeId, 1, 0, {}, 2, 1, 1, 2,
        sizeof(SignalValueState), alignof(SignalValueState), updateSignalValue, onQualitySignal),
    makeDescriptor(signalCaptureTypeId, 1, 1, {4, 0, 0, 0}, 0, 1, 4, 1,
        sizeof(SignalValueState), alignof(SignalValueState), updateSignalValue, onCaptureSignal),
    makeDescriptor(emissionBurstTypeId, 1, 1, {1, 0, 0, 0}, 0, 1, 1, 1,
        sizeof(SignalValueState), alignof(SignalValueState), updateSignalValue, onEmissionBurst),
    makeDescriptor(temporal1TypeId, 1, 1, {1, 0, 0, 0}, 1, 1, 1, 0,
        sizeof(TemporalState), alignof(TemporalState), updateTemporal, resetTemporal, commitTemporal),
    makeDescriptor(temporal2TypeId, 1, 1, {2, 0, 0, 0}, 1, 1, 2, 0,
        sizeof(TemporalState), alignof(TemporalState), updateTemporal, resetTemporal, commitTemporal),
    makeDescriptor(temporal3TypeId, 1, 1, {3, 0, 0, 0}, 1, 1, 3, 0,
        sizeof(TemporalState), alignof(TemporalState), updateTemporal, resetTemporal, commitTemporal),
    makeDescriptor(temporal4TypeId, 1, 1, {4, 0, 0, 0}, 1, 1, 4, 0,
        sizeof(TemporalState), alignof(TemporalState), updateTemporal, resetTemporal, commitTemporal),
    makeDescriptor(temporal5TypeId, 1, 0, {0, 0, 0, 0}, 0, 1, 1, 0,
        sizeof(TemporalState), alignof(TemporalState), updateTemporal, resetTemporal, commitTemporal),
    // The Set reads the variable's value too, so that it is evaluated after it.
    makeDescriptor(variableValueTypeId, 1, 1, {4, 0, 0, 0}, 0, 0, 4, 0,
        sizeof(VariableState), alignof(VariableState), updateVariable, nullptr, commitVariable),
    makeDescriptor(variableSetTypeId, 1, 2, {4, 4, 0, 0}, 0, 1, 1, 1,
        0, 16, updateVariableSet, onVariableSet)
};

} // namespace logical_nodes_detail
using namespace logical_nodes_detail;

auto compareSettings(const LogicalNodeDescriptor* descriptor, std::uint32_t configuration, CompareSettings& out) noexcept -> bool
{
    if (descriptor == nullptr || descriptor->update != updateCompare) return false;
    out.operation = static_cast<std::uint8_t>(configuration & 0xffu);
    out.risingEdge = ((configuration >> 8u) & 0xffu) == 0;
    return configuration <= 0x1ffu && out.operation <= 5;
}

auto comparePrevious(const void* state) noexcept -> bool { return static_cast<const CompareState*>(state)->previousCondition; }

auto setComparePrevious(void* state, bool condition) noexcept -> void
{
    static_cast<CompareState*>(state)->previousCondition = condition;
}

auto gateSettings(const LogicalNodeDescriptor* descriptor, std::uint32_t configuration, GateSettings& out) noexcept -> bool
{
    if (descriptor == nullptr) return false;
    out = {};
    out.signalInputs = descriptor->signalInputCount;
    out.branches = descriptor->signalBranchCount;
    if (descriptor->onSignal == onAndSignal)
    {
        out.kind = configuration == accumulateMode ? GateKind::And : GateKind::AndUpdate;
        return configuration <= accumulateMode;
    }
    if (descriptor->onSignal == onOrSignal) return configuration == 0;
    if (descriptor->onSignal == onSignalToNumber)
    {
        out.kind = configuration == counterMode ? GateKind::Counter : configuration == latchMode ? GateKind::Latch : GateKind::Pulse;
        return configuration <= counterMode;
    }
    if (descriptor->onSignal != onQualitySignal) return false;
    out.kind = GateKind::Quality;
    out.comparison = static_cast<std::uint8_t>(configuration & 0xffu);
    out.tier = static_cast<std::uint8_t>((configuration >> 8u) & 0xffu);
    return (configuration & 0xffff0000u) == 0;
}

auto gateState(GateKind kind, const void* state) noexcept -> double
{
    switch (kind)
    {
    case GateKind::And: return static_cast<double>(static_cast<const GateState*>(state)->accumulatedMask);
    case GateKind::Latch: return static_cast<const SignalToNumberState*>(state)->latched ? 1.0 : 0.0;
    case GateKind::Counter: return static_cast<double>(static_cast<const SignalToNumberState*>(state)->count);
    case GateKind::Quality: return static_cast<const SignalValueState*>(state)->value[0];
    default: return 0;
    }
}

auto setGateState(GateKind kind, void* state, double value) noexcept -> void
{
    switch (kind)
    {
    case GateKind::And: static_cast<GateState*>(state)->accumulatedMask = static_cast<std::uint64_t>(value); break;
    case GateKind::Latch: static_cast<SignalToNumberState*>(state)->latched = value != 0; break;
    case GateKind::Counter: static_cast<SignalToNumberState*>(state)->count = static_cast<std::uint64_t>(value); break;
    case GateKind::Quality: static_cast<SignalValueState*>(state)->value[0] = value; break;
    default: break;
    }
}

auto temporalSettings(const LogicalNodeDescriptor* descriptor, std::uint32_t configuration, TemporalSettings& out) noexcept -> bool
{
    if (descriptor == nullptr || descriptor->update != updateTemporal) return false;
    out.width = descriptor->inputCount == 0 ? std::uint8_t{0} : descriptor->inputWidths[0];
    out.snapshot = configuration == 1;
    return configuration <= (out.width == 0 ? 0u : 1u);
}

auto temporalInput(const void* state, double out[4]) noexcept -> bool
{
    const auto& temporal = *static_cast<const TemporalState*>(state);
    std::copy_n(temporal.current.data(), 4, out);
    return temporal.initialized;
}

auto setTemporalInput(void* state, bool evaluated, const double input[4]) noexcept -> void
{
    auto& temporal = *static_cast<TemporalState*>(state);
    temporal = {};
    std::copy_n(input, 4, temporal.current.data());
    temporal.initialized = evaluated;
}

auto logicalNodes(std::size_t& count) noexcept -> const LogicalNodeDescriptor*
{
    count = descriptors.size();
    return descriptors.data();
}

}
