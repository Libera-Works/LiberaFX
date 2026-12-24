// The typed interpreter (#144): a switch over table operations and system instructions.
#include "LbVfxRuntimeInternal.h"
#include "../Math/LbCurveLut.h"
#include "../Host/LbTicks.h"
#include "../Host/LbPhaseTimers.h"

#include "LbVmReference.h"

namespace liberafx::vfx_evaluation_detail
{
using namespace vfx_runtime_detail;
using vm::LbVmOp;

inline auto finite(const float* values, unsigned count) noexcept -> bool
{
    for (auto index = 0u; index < count; ++index)
    {
        if (!std::isfinite(values[index])) return false;
    }
    return true;
}

enum class Arith
{
    Add,
    Subtract,
    Multiply,
    Divide
};

// Lane counts are compile-time constants; bWidth is 1 for the scalar forms (F2F1 ...).
template <Arith op, unsigned width, unsigned bWidth>
inline auto arithmetic(float* out, const float* a, const float* b) noexcept -> Result
{
    if constexpr (op == Arith::Divide)
    {
        for (auto lane = 0u; lane < bWidth; ++lane)
        {
            if (b[lane] == 0.0f) return Result::DivideByZero;
        }
    }
    float result[width];
    for (auto lane = 0u; lane < width; ++lane)
    {
        const auto x = a[lane];
        const auto y = b[bWidth == 1 ? 0 : lane];
        if constexpr (op == Arith::Add) result[lane] = x + y;
        if constexpr (op == Arith::Subtract) result[lane] = x - y;
        if constexpr (op == Arith::Multiply) result[lane] = x * y;
        if constexpr (op == Arith::Divide) result[lane] = x / y;
    }
    if (!finite(result, width)) return Result::NonFinite;
    for (auto lane = 0u; lane < width; ++lane) out[lane] = result[lane];
    return Result::Ok;
}

template <unsigned words> inline void move(float* out, const float* a) noexcept
{
    std::memcpy(out, a, words * sizeof(float));
}

inline auto integer(LbVmOp op, float* out, const float* a, const float* b) noexcept -> Result
{
    const auto x = std::int64_t{wordToInt(a[0])};
    const auto y = std::int64_t{wordToInt(b[0])};
    auto result = std::int64_t{};
    switch (op)
    {
    case LbVmOp::AddI32: result = x + y; break;
    case LbVmOp::SubtractI32: result = x - y; break;
    case LbVmOp::MultiplyI32: result = x * y; break;
    default:
        if (y == 0) return Result::DivideByZero;
        result = x / y;
        break;
    }
    if (result < std::numeric_limits<std::int32_t>::min() || result > std::numeric_limits<std::int32_t>::max())
        return Result::ArithmeticOverflow;
    out[0] = intToWord(static_cast<std::int32_t>(result));
    return Result::Ok;
}

// Every other table operation goes through the reference kernels (matrices, quaternions, deterministic
// functions), through a scratch record so a destination never aliases its sources mid-write.
inline auto reference(LbVmOp op, const float* const* inputs, float* out) noexcept -> Result
{
    const auto& info = vm::kLbVmOperations[static_cast<std::uint16_t>(op)];
    alignas(16) float scratch[32];
    if (!vm::evaluateReference(op, inputs, scratch)) return Result::InvalidValueType;
    for (auto output = 0u; output < info.outputCount; ++output)
    {
        if (info.outputs[output] == vm::LbVmType::Int32) continue;
        if (!finite(scratch + info.outputOffsets[output],
                    vmTypeWords(static_cast<std::uint8_t>(info.outputs[output]))))
            return Result::NonFinite;
    }
    std::memcpy(out, scratch, std::size_t{info.resultWords} * sizeof(float));
    return Result::Ok;
}

// #359 Select: the chosen value alone has to be a finite number.
template <unsigned width>
inline auto select(float* out, const float* number, const float* limit, const float* below, const float* reached) noexcept -> Result
{
    move<width>(out, number[0] < limit[0] ? below : reached);
    return finite(out, width) ? Result::Ok : Result::NonFinite;
}

// Executes one table operation; operands[0] is the destination, the sources follow.
inline auto execute(std::uint16_t opcode, const std::uint32_t* operands, float* values,
                    const float* constants) noexcept -> Result
{
    auto source = [&](unsigned index) noexcept -> const float* {
        const auto operand = operands[1 + index];
        return (operand & kLbConstantBit) != 0 ? constants + (operand & ~kLbConstantBit) : values + operand;
    };
    auto out = values + operands[0];
    const auto op = static_cast<LbVmOp>(opcode);
    switch (op)
    {
    case LbVmOp::AddF1: return arithmetic<Arith::Add, 1, 1>(out, source(0), source(1));
    case LbVmOp::AddF2: return arithmetic<Arith::Add, 2, 2>(out, source(0), source(1));
    case LbVmOp::AddF3: return arithmetic<Arith::Add, 3, 3>(out, source(0), source(1));
    case LbVmOp::AddF4: return arithmetic<Arith::Add, 4, 4>(out, source(0), source(1));
    case LbVmOp::SubtractF1: return arithmetic<Arith::Subtract, 1, 1>(out, source(0), source(1));
    case LbVmOp::SubtractF2: return arithmetic<Arith::Subtract, 2, 2>(out, source(0), source(1));
    case LbVmOp::SubtractF3: return arithmetic<Arith::Subtract, 3, 3>(out, source(0), source(1));
    case LbVmOp::SubtractF4: return arithmetic<Arith::Subtract, 4, 4>(out, source(0), source(1));
    case LbVmOp::MultiplyF1: return arithmetic<Arith::Multiply, 1, 1>(out, source(0), source(1));
    case LbVmOp::MultiplyF2: return arithmetic<Arith::Multiply, 2, 2>(out, source(0), source(1));
    case LbVmOp::MultiplyF3: return arithmetic<Arith::Multiply, 3, 3>(out, source(0), source(1));
    case LbVmOp::MultiplyF4: return arithmetic<Arith::Multiply, 4, 4>(out, source(0), source(1));
    case LbVmOp::MultiplyF2F1: return arithmetic<Arith::Multiply, 2, 1>(out, source(0), source(1));
    case LbVmOp::MultiplyF3F1: return arithmetic<Arith::Multiply, 3, 1>(out, source(0), source(1));
    case LbVmOp::MultiplyF4F1: return arithmetic<Arith::Multiply, 4, 1>(out, source(0), source(1));
    case LbVmOp::DivideF1: return arithmetic<Arith::Divide, 1, 1>(out, source(0), source(1));
    case LbVmOp::DivideF2: return arithmetic<Arith::Divide, 2, 2>(out, source(0), source(1));
    case LbVmOp::DivideF3: return arithmetic<Arith::Divide, 3, 3>(out, source(0), source(1));
    case LbVmOp::DivideF4: return arithmetic<Arith::Divide, 4, 4>(out, source(0), source(1));
    case LbVmOp::DivideF2F1: return arithmetic<Arith::Divide, 2, 1>(out, source(0), source(1));
    case LbVmOp::DivideF3F1: return arithmetic<Arith::Divide, 3, 1>(out, source(0), source(1));
    case LbVmOp::DivideF4F1: return arithmetic<Arith::Divide, 4, 1>(out, source(0), source(1));
    case LbVmOp::AddI32:
    case LbVmOp::SubtractI32:
    case LbVmOp::MultiplyI32:
    case LbVmOp::DivideI32: return integer(op, out, source(0), source(1));
    case LbVmOp::MoveF1:
    case LbVmOp::MoveI32: out[0] = source(0)[0]; return Result::Ok;
    case LbVmOp::MoveF2: move<2>(out, source(0)); return Result::Ok;
    case LbVmOp::MoveF3: move<3>(out, source(0)); return Result::Ok;
    case LbVmOp::MoveF4: move<4>(out, source(0)); return Result::Ok;
    case LbVmOp::MoveM33: move<9>(out, source(0)); return Result::Ok;
    case LbVmOp::MoveM34: move<12>(out, source(0)); return Result::Ok;
    case LbVmOp::MoveM44: move<16>(out, source(0)); return Result::Ok;
    case LbVmOp::BroadcastF2: out[0] = out[1] = source(0)[0]; return Result::Ok;
    case LbVmOp::BroadcastF3: out[0] = out[1] = out[2] = source(0)[0]; return Result::Ok;
    case LbVmOp::BroadcastF4: out[0] = out[1] = out[2] = out[3] = source(0)[0]; return Result::Ok;
    case LbVmOp::ExtendF2F3: move<2>(out, source(0)); out[2] = source(1)[0]; return Result::Ok;
    case LbVmOp::ExtendF2F4: move<2>(out, source(0)); out[2] = out[3] = source(1)[0]; return Result::Ok;
    case LbVmOp::ExtendF3F4: move<3>(out, source(0)); out[3] = source(1)[0]; return Result::Ok;
    case LbVmOp::TruncateF3F2:
    case LbVmOp::TruncateF4F2: move<2>(out, source(0)); return Result::Ok;
    case LbVmOp::TruncateF4F3: move<3>(out, source(0)); return Result::Ok;
    case LbVmOp::FloatToInt32:
    {
        const auto value = source(0)[0];
        if (!std::isfinite(value)) return Result::NonFinite;
        const auto truncated = std::trunc(value);
        if (truncated < -2147483648.0f || truncated >= 2147483648.0f) return Result::ArithmeticOverflow;
        out[0] = intToWord(static_cast<std::int32_t>(truncated));
        return Result::Ok;
    }
    case LbVmOp::Int32ToFloat: out[0] = static_cast<float>(wordToInt(source(0)[0])); return Result::Ok;
    case LbVmOp::ComposeMatrixM34:
        move<4>(out, source(0));
        move<4>(out + 4, source(1));
        move<4>(out + 8, source(2));
        return finite(out, 12) ? Result::Ok : Result::NonFinite;
    case LbVmOp::ComposeMatrixM44:
        move<4>(out, source(0));
        move<4>(out + 4, source(1));
        move<4>(out + 8, source(2));
        move<4>(out + 12, source(3));
        return finite(out, 16) ? Result::Ok : Result::NonFinite;
    case LbVmOp::SelectF1: return select<1>(out, source(0), source(1), source(2), source(3));
    case LbVmOp::SelectF2: return select<2>(out, source(0), source(1), source(2), source(3));
    case LbVmOp::SelectF3: return select<3>(out, source(0), source(1), source(2), source(3));
    case LbVmOp::SelectF4: return select<4>(out, source(0), source(1), source(2), source(3));
    case LbVmOp::SelectM33: return select<9>(out, source(0), source(1), source(2), source(3));
    case LbVmOp::SelectM34: return select<12>(out, source(0), source(1), source(2), source(3));
    case LbVmOp::SelectM44: return select<16>(out, source(0), source(1), source(2), source(3));
    default:
    {
        if (opcode == 0 || opcode >= vm::kLbVmOpCount) return Result::UnsupportedBinary;
        const auto& info = vm::kLbVmOperations[opcode];
        const float* inputs[vm::kLbVmMaxInputs]{};
        for (auto input = 0u; input < info.inputCount; ++input) inputs[input] = source(input);
        return reference(op, inputs, out);
    }
    }
}
} // namespace liberafx::vfx_evaluation_detail

namespace liberafx
{
using namespace vfx_runtime_detail;
using namespace vfx_evaluation_detail;

auto Instance::constantBase() const noexcept -> const float*
{
    if (defaults_ != nullptr) return reinterpret_cast<const float*>(defaults_);
    if (constantCopy_ != nullptr) return constantCopy_;
    return reinterpret_cast<const float*>(program_->bytes_ + program_->constantsOffset_);
}

auto Instance::mutableConstants() const noexcept -> float*
{
    return defaults_ != nullptr ? reinterpret_cast<float*>(defaults_) : nullptr;
}

auto Instance::isBranchActive(std::uint32_t guardId) const noexcept -> bool
{
    if (program_ == nullptr || guardId == kLbNoInput) return true;
    auto chain = std::array<std::uint32_t, 64>{};
    auto depth = std::size_t{0};
    for (auto current = guardId; current != kLbNoInput;)
    {
        if (depth == chain.size() || current >= program_->branchGuardCount_) return false;
        chain[depth++] = current;
        current = read32(program_->bytes_ + program_->enumGuardRecordsOffset_ +
                         std::size_t{current} * kLbEnumGuardRecordSize + 20);
    }
    while (depth != 0)
    {
        if (!guardMatches(chain[--depth])) return false;
    }
    return true;
}

auto Instance::updateBranchClocks(std::uint32_t guardId, bool& active) noexcept -> Result
{
    active = true;
    if (program_ == nullptr || guardId == kLbNoInput) return Result::Ok;
    auto chain = std::array<std::uint32_t, 64>{};
    auto depth = std::size_t{0};
    for (auto current = guardId; current != kLbNoInput;)
    {
        if (depth == chain.size() || current >= program_->branchGuardCount_) return Result::InvalidBinary;
        chain[depth++] = current;
        current = read32(program_->bytes_ + program_->enumGuardRecordsOffset_ +
                         std::size_t{current} * kLbEnumGuardRecordSize + 20);
    }
    auto globalTime = evaluatedTimeContext_ ? effectTime_ : time_;
    while (depth != 0)
    {
        auto guardIndex = chain[--depth];
        active = active && guardMatches(guardIndex);
        auto clock = reinterpret_cast<std::uint8_t*>(work_) + program_->branchClockOffset_ + std::size_t{guardIndex} * 24;
        auto localTime = readDouble(clock);
        auto lastGlobalTime = readDouble(clock + 8);
        auto lastSerial = read64(clock + 16);
        if (lastSerial != updateSerial_)
        {
            auto delta = evaluatedTimeContext_ ? frameDelta_
                         : (globalTime >= lastGlobalTime ? ticks::elapsedSeconds(globalTime, lastGlobalTime) : 0.0);
            if (lastSerial == 0) delta = 0;
            if (active && delta > 0) localTime = ticks::add(localTime, delta);
            if (!std::isfinite(localTime)) return Result::NonFinite;
            writeDouble(clock, localTime);
            writeDouble(clock + 8, globalTime);
            write64(clock + 16, updateSerial_);
        }
    }
    return Result::Ok;
}

// The selector (an enum source node) against the guard's case list.
auto Instance::guardMatches(std::uint32_t guardIndex) const noexcept -> bool
{
    auto record = program_->bytes_ + program_->enumGuardRecordsOffset_ + std::size_t{guardIndex} * kLbEnumGuardRecordSize;
    auto selected = selectorValue(read32(record));
    auto contains = [&](std::uint16_t count, std::uint32_t offset) noexcept {
        for (auto index = 0u; index < count; ++index)
        {
            if (readI32(program_->bytes_ + program_->enumBranchMetadataOffset_ + offset + std::size_t{index} * 4) == selected)
                return true;
        }
        return false;
    };
    auto matched = contains(read16(record + 28), read32(record + 32));
    if ((read32(record + 24) & 1u) != 0) matched = matched || !contains(read16(record + 30), read32(record + 36));
    return matched;
}

auto Instance::selectorValue(std::uint32_t nodeIndex) const noexcept -> std::int32_t
{
    auto node = readNode(program_->bytes_, program_->nodeMapOffset_, nodeIndex);
    auto value = readValue(program_->bytes_, program_->valuesOffset_, node.firstValue);
    return wordToInt(*operandPointer(value.offset));
}

// #359: whether what an instruction for a Select needs is a finite number; else it passes NaN on.
auto Instance::readsFinite(std::uint32_t index, std::uint16_t op, std::uint8_t nodeKind, const std::uint32_t* operands) const noexcept -> bool
{
    const auto kind = static_cast<NodeKind>(nodeKind);
    if (kind == NodeKind::Curve) return operands[1] == kLbNoInput || std::isfinite(*operandPointer(operands[1]));
    const auto* descriptor = kind == NodeKind::CustomParameter ? program_->bindings_[index].descriptor : nullptr;
    if (kind == NodeKind::CustomParameter && descriptor == nullptr) return true;
    const auto count = descriptor != nullptr ? descriptor->inputCount : checkedInputs(op, vm::kLbVmOperations[op].inputCount);
    for (auto input = 0u; input < count; ++input)
    {
        const auto type = descriptor != nullptr ? descriptor->inputTypes[input] : static_cast<std::uint8_t>(vm::kLbVmOperations[op].inputs[input]);
        if (type != kLbTypeInt32 && !finite(operandPointer(operands[(descriptor != nullptr ? 3u : 1u) + input]), vmTypeWords(type))) return false;
    }
    return true;
}

void Instance::leaveForSelect(std::uint32_t index, std::uint16_t op, std::uint8_t nodeKind, const std::uint32_t* operands) noexcept
{
    const auto kind = static_cast<NodeKind>(nodeKind);
    constexpr auto nothing = std::numeric_limits<float>::quiet_NaN();
    if (kind != NodeKind::CustomParameter)
    {
        const auto words = kind == NodeKind::Curve ? 1u : std::uint32_t{vm::kLbVmOperations[op].resultWords};
        std::fill_n(values() + operands[0], words, nothing);
        return;
    }
    const auto& descriptor = *program_->bindings_[index].descriptor;
    auto* out = values() + operands[2];
    for (auto output = 0u; output < descriptor.outputCount; ++output)
    {
        const auto words = vmTypeWords(descriptor.outputTypes[output]);
        std::fill_n(out, words, nothing);
        out += packedWords(words);
    }
}

auto Instance::operandPointer(std::uint32_t operand) const noexcept -> const float*
{
    return (operand & kLbConstantBit) != 0 ? constantBase() + (operand & ~kLbConstantBit) : values() + operand;
}

auto Instance::evaluate(bool pureRefresh, const bool* dirty) noexcept -> Result
{
    auto profileScope = ProfileScope(profiling_, ProfileEvent::Evaluate);
    if (pureRefresh && dirty == nullptr) return Result::InvalidArgument;
    if (!pureRefresh && ++updateSerial_ == 0)
    {
        updateSerial_ = 1;
        for (auto index = 0u; index < program_->branchGuardCount_; ++index)
            write64(reinterpret_cast<std::uint8_t*>(work_) + program_->branchClockOffset_ + std::size_t{index} * 24 + 16, 0);
    }
    if (!pureRefresh)
    {
        pendingEvaluationSerial_ = evaluationSerial_ + 1;
        std::memset(reinterpret_cast<std::uint8_t*>(work_) + program_->logicalEventMaskOffset_, 0,
                    std::size_t{program_->nodeCount_} * sizeof(std::uint64_t));
    }
    const auto bytes = program_->bytes_;
    const auto code = bytes + program_->codeOffset_;
    const auto constants = constantBase();
    const auto vals = values();
    std::uint32_t operandCopy[3 + kLbCustomMaxInputs];
    // #276: the nodes decoded at load when there is a table; the same fields from the bytes otherwise.
    const auto decoded = program_->decoded_.get();
    // #297: nodes that only read constants keep their values until a parameter is written. A debugger and a node
    // profiler see every node.
    const auto steady = !pureRefresh && decoded != nullptr && !constantsChanged_ &&
                                debugging_.beforeNode == nullptr && !profiling_.nodes
                            ? decoded + program_->steadyNodesAt_
                            : nullptr;
    const auto stepCount = steady != nullptr ? program_->steadyNodeCount_ : program_->nodeCount_;
    for (auto step = std::uint32_t{0}; step < stepCount; ++step)
    {
        const auto index = steady != nullptr ? steady[step] : step;
        auto node = DecodedNode{};
        if (decoded != nullptr)
        {
            node = decodedNode(decoded, index);
        }
        else
        {
            const auto record = readNode(bytes, program_->nodeMapOffset_, index);
            node.code = record.code;
            node.guard = record.guard;
            node.kind = record.kind;
        }
        if (pureRefresh && (!dirty[index] || node.kind == NodeKind::Logical || node.kind == NodeKind::Alias ||
                            node.kind == NodeKind::CustomSignal))
            continue;
        if (node.guard != kLbNoInput)
        {
            if (pureRefresh)
            {
                if (!isBranchActive(node.guard)) continue;
            }
            else
            {
                // Every guarded node advances its branch clocks, Signal nodes too: a deferred Signal in a paused
                // branch waits on that clock.
                auto active = false;
                auto clockStatus = updateBranchClocks(node.guard, active);
                if (clockStatus != Result::Ok) return failed(index, clockStatus);
                if (!active) continue;
            }
        }
        if (node.kind == NodeKind::Alias || node.kind == NodeKind::CustomSignal) continue;
#if defined(LIBERAFX_PHASE_TIMERS)
        ++phase_timers::totals().calls[static_cast<std::size_t>(phase_timers::Phase::EvaluateNodes)];
#endif
        if (decoded == nullptr)
        {
            const auto instruction = code + node.code;
            const auto header = readInstruction(instruction);
            node.op = header.op;
            node.forSelect = (header.flags & kLbInstructionForSelect) != 0;
            node.operandCount = header.operandCount;
            // Little-endian hosts only (every supported target); operands are 4-byte words.
            std::memcpy(operandCopy, instruction + 4, std::size_t{header.operandCount} * 4);
            node.operands = operandCopy;
        }
        const auto operands = node.operands;
        if (node.kind != NodeKind::CustomParameter && node.kind != NodeKind::Logical &&
            node.kind != NodeKind::EnumSelect && debugging_.beforeNode != nullptr)
        {
            auto debugStatus = beforeDebugNode(index);
            if (debugStatus != Result::Ok) return debugStatus;
        }
        auto nodeScope = ProfileScope(profiling_, ProfileEvent::Node, index, profiling_.nodes);
        auto status = Result::Ok;
        if (node.forSelect && !readsFinite(index, node.op, static_cast<std::uint8_t>(node.kind), operands))
        {
            leaveForSelect(index, node.op, static_cast<std::uint8_t>(node.kind), operands);
            continue;
        }
        switch (node.kind)
        {
        case NodeKind::Operation:
        case NodeKind::EnumValue:
            status = execute(node.op, operands, vals, constants);
            break;
        case NodeKind::Time:
            vals[operands[0]] = static_cast<float>(nodeTime());
            break;
        case NodeKind::CurrentPhase:
        case NodeKind::PhaseTime:
            if (ownerPhase_ != nullptr)
            {
                if (ownerPhase_->seconds < 0) return failed(index, Result::InvalidArgument);
                vals[operands[0]] = node.kind == NodeKind::CurrentPhase ? intToWord(ownerPhase_->phase)
                                                                        : static_cast<float>(ownerPhase_->seconds);
                break;
            }
            if (time_ < phaseStartTime_) return failed(index, Result::InvalidArgument);
            vals[operands[0]] = node.kind == NodeKind::CurrentPhase ? intToWord(currentPhase_)
                                                                    : static_cast<float>(ticks::elapsedSeconds(time_, phaseStartTime_));
            break;
        case NodeKind::BranchTime:
            vals[operands[0]] = static_cast<float>(
                readDouble(reinterpret_cast<std::uint8_t*>(work_) + program_->branchClockOffset_ + std::size_t{operands[1]} * 24));
            break;
        case NodeKind::Curve:
        {
            const auto sampleTime =
                operands[1] == kLbNoInput ? nodeTime() : static_cast<double>(*operandPointer(operands[1]));
            if (!std::isfinite(sampleTime))
            {
                status = Result::NonFinite;
                break;
            }
            // #270: a baked table reads in float (operand 5); otherwise the keys evaluate in double.
            auto value = operands[5] != kLbNoCurveLut
                ? static_cast<double>(curveLutLookup(readCurveLut(bytes + program_->curveLutsOffset_, operands[5]),
                                                     static_cast<float>(sampleTime)))
                : evaluateCurve(bytes + program_->curvesOffset_ + std::size_t{operands[3]} * kLbCurveKeySize,
                                operands[4], sampleTime);
            for (auto overrideIndex = std::size_t{}; overrideIndex < curveOverrideCount_; ++overrideIndex)
            {
                const auto& overrideValue = curveOverrides_[overrideIndex];
                if (overrideValue.nodeIndex == index)
                {
                    value = evaluateCurve(overrideValue.keys, overrideValue.count, sampleTime);
                    break;
                }
            }
            const auto result = static_cast<float>(value);
            if (!std::isfinite(result)) status = Result::NonFinite;
            vals[operands[0]] = result;
            break;
        }
        case NodeKind::EnumSelect:
            status = evaluateEnumSelect(index, operands[0]);
            break;
        case NodeKind::CustomParameter:
        {
            auto descriptor = program_->bindings_[index].descriptor;
            if (descriptor == nullptr) return failed(index, Result::UnknownCustomNode);
            if (pureRefresh && !isLatePureBuiltin(descriptor)) return failed(index, Result::UnsupportedBinary);
            status = callCustom(index, operands, nullptr, nullptr);
            break;
        }
        case NodeKind::Logical:
        {
            auto captured = false;
            auto emitted = std::uint64_t{};
            status = callLogical(index, operands, 0xff, pendingEvaluationSerial_, 0, nullptr, emitted, captured);
            break;
        }
        default:
            return failed(index, Result::UnsupportedBinary);
        }
        if (node.forSelect && (status == Result::NonFinite || status == Result::DivideByZero))
            leaveForSelect(index, node.op, static_cast<std::uint8_t>(node.kind), operands);
        else if (status != Result::Ok) return failed(index, status);
    }
    if (!pureRefresh) constantsChanged_ = false;
    return Result::Ok;
}

// Core-owned values a time refresh may recompute without running stateful callbacks again.
auto Instance::isPureNode(std::uint32_t index) const noexcept -> bool
{
    auto node = readNode(program_->bytes_, program_->nodeMapOffset_, index);
    return node.kind == NodeKind::Operation || node.kind == NodeKind::Time || node.kind == NodeKind::Curve ||
           (node.kind == NodeKind::CustomParameter && isLatePureBuiltin(program_->bindings_[index].descriptor));
}

auto Instance::evaluateEnumSelect(std::uint32_t index, std::uint32_t target) noexcept -> Result
{
    auto selectRecord = static_cast<const std::uint8_t*>(nullptr);
    for (auto selectIndex = 0u; selectIndex < program_->enumSelectCount_; ++selectIndex)
    {
        auto candidate = program_->bytes_ + program_->enumSelectRecordsOffset_ +
                         std::size_t{selectIndex} * kLbEnumSelectRecordSize;
        if (read32(candidate) == index)
        {
            selectRecord = candidate;
            break;
        }
    }
    if (selectRecord == nullptr) return Result::InvalidBinary;
    auto selector = read32(selectRecord + 4);
    auto selected = selectorValue(selector);
    auto caseCount = selectRecord[29];
    auto casesOffset = read32(selectRecord + 32);
    auto selectedCase = static_cast<const std::uint8_t*>(nullptr);
    for (auto caseIndex = 0u; caseIndex < caseCount; ++caseIndex)
    {
        auto candidate = program_->bytes_ + program_->enumBranchMetadataOffset_ + casesOffset +
                         std::size_t{caseIndex} * kLbEnumCaseRecordSize;
        if (readI32(candidate) == selected)
        {
            selectedCase = candidate;
            break;
        }
    }
    auto sourceIndex = kLbNoInput;
    auto defaultValues = static_cast<const std::uint8_t*>(nullptr);
    if (selectedCase != nullptr)
    {
        sourceIndex = read32(selectedCase + 4);
        defaultValues = selectedCase + 8;
        if (sourceIndex == kLbNoInput && read32(selectRecord + 8) != kLbNoInput) sourceIndex = read32(selectRecord + 8);
    }
    else
    {
        sourceIndex = read32(selectRecord + 8);
        defaultValues = selectRecord + 36;
    }
    auto node = readNode(program_->bytes_, program_->nodeMapOffset_, index);
    auto value = readValue(program_->bytes_, program_->valuesOffset_, node.firstValue);
    auto words = vmTypeWords(value.type);
    float result[4]{};
    if (sourceIndex != kLbNoInput)
    {
        auto sourceNode = readNode(program_->bytes_, program_->nodeMapOffset_, sourceIndex);
        auto sourceValue = readValue(program_->bytes_, program_->valuesOffset_, sourceNode.firstValue);
        std::memcpy(result, operandPointer(sourceValue.offset), words * sizeof(float));
    }
    else
    {
        for (auto lane = 0u; lane < words; ++lane)
        {
            auto component = readDouble(defaultValues + lane * 8);
            result[lane] = value.type == kLbTypeInt32 ? intToWord(static_cast<std::int32_t>(component))
                                                      : static_cast<float>(component);
        }
    }
    if (debugging_.beforeNode != nullptr)
    {
        auto status = debugEnumSelect(index, selector, sourceIndex, result, value.type, value.flags);
        if (status != Result::Ok) return status;
    }
    std::memcpy(values() + target, result, words * sizeof(float));
    return Result::Ok;
}
} // namespace liberafx
