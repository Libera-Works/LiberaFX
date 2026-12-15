// CPU particle batch kernels (#144 stage 4). Each step runs over a block of particles, one column per value word.
// Every kernel computes what the interpreter computes (LbVfxInstanceEvaluation.cpp, CustomNodeCalls.inl and the
// particle callbacks in LbCpuParticleNodes.cpp) with the same float operations in the same order: kernels vectorise
// across particles only, so batch and interpreter results are bit-identical. Table operations without a column
// kernel gather each particle's words and call the same reference function as the interpreter.
#include "liberafx/math/LbFloatPolicy.h"
#include "../LbPhaseTimers.h"
#include "LbCpuParticlesInternal.h"
#include "../LbVfxRuntimeValueInternal.h"
#include "liberafx/LbVmReference.h"

namespace liberafx::cpu_particle_batch_kernels_detail {
using namespace vfx_runtime_detail;
using cpu_particle_detail::ParticleBatchPlan;
using cpu_particle_detail::BatchStep;
using vm::LbVmOp;
constexpr auto kLbLanes = cpu_particle_detail::kLbBatchLanes;

inline auto finiteWords(const float* first, unsigned words, std::size_t size) noexcept -> bool
{
    auto bad = 0u;
    for (auto word = 0u; word < words; ++word)
    {
        const auto* column = first + std::size_t{word} * kLbLanes;
        for (auto p = std::size_t{}; p < size; ++p)
        {
            auto bits = std::uint32_t{};
            std::memcpy(&bits, column + p, sizeof(bits));
            bad |= (bits & 0x7f800000u) == 0x7f800000u ? 1u : 0u;
        }
    }
    return bad == 0;
}

inline void copyWords(float* out, const float* in, unsigned words, std::size_t size) noexcept
{
    for (auto word = 0u; word < words; ++word)
        std::memcpy(out + std::size_t{word} * kLbLanes, in + std::size_t{word} * kLbLanes, size * sizeof(float));
}

enum class Arith { Add, Subtract, Multiply, Divide };

// The interpreter's arithmetic<op, width, bWidth>: divisors are checked first, then every result must be finite.
template <Arith op, unsigned width, unsigned bWidth>
auto arithmetic(float* out, const float* a, const float* b, std::size_t size) noexcept -> Result
{
    if constexpr (op == Arith::Divide)
    {
        for (auto word = 0u; word < bWidth; ++word)
            for (auto p = std::size_t{}; p < size; ++p)
                if (b[word * kLbLanes + p] == 0.0f) return Result::DivideByZero;
    }
    for (auto word = 0u; word < width; ++word)
    {
        float* __restrict o = out + word * kLbLanes;
        const float* __restrict x = a + word * kLbLanes;
        const float* __restrict y = b + (bWidth == 1 ? 0u : word) * kLbLanes;
        for (auto p = std::size_t{}; p < size; ++p)
        {
            if constexpr (op == Arith::Add) o[p] = x[p] + y[p];
            if constexpr (op == Arith::Subtract) o[p] = x[p] - y[p];
            if constexpr (op == Arith::Multiply) o[p] = x[p] * y[p];
            if constexpr (op == Arith::Divide) o[p] = x[p] / y[p];
        }
    }
    return finiteWords(out, width, size) ? Result::Ok : Result::NonFinite;
}

auto integer(LbVmOp op, float* out, const float* a, const float* b, std::size_t size) noexcept -> Result
{
    for (auto p = std::size_t{}; p < size; ++p)
    {
        const auto x = std::int64_t{wordToInt(a[p])};
        const auto y = std::int64_t{wordToInt(b[p])};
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
        out[p] = intToWord(static_cast<std::int32_t>(result));
    }
    return Result::Ok;
}

// Any other table operation: the interpreter's reference() per particle.
auto reference(LbVmOp op, float* out, const float* const* inputs, std::size_t size) noexcept -> Result
{
    const auto& info = vm::kLbVmOperations[static_cast<std::uint16_t>(op)];
    alignas(16) float gathered[vm::kLbVmMaxInputs][16];
    const float* pointers[vm::kLbVmMaxInputs]{};
    for (auto input = 0u; input < info.inputCount; ++input) pointers[input] = gathered[input];
    alignas(16) float result[32];
    for (auto p = std::size_t{}; p < size; ++p)
    {
        for (auto input = 0u; input < info.inputCount; ++input)
        {
            const auto words = vmTypeWords(static_cast<std::uint8_t>(info.inputs[input]));
            for (auto word = 0u; word < words; ++word)
                std::memcpy(&gathered[input][word], inputs[input] + std::size_t{word} * kLbLanes + p, sizeof(float));
        }
        if (!vm::evaluateReference(op, pointers, result)) return Result::InvalidValueType;
        for (auto output = 0u; output < info.outputCount; ++output)
        {
            if (info.outputs[output] == vm::LbVmType::Int32) continue;
            const auto words = vmTypeWords(static_cast<std::uint8_t>(info.outputs[output]));
            for (auto word = 0u; word < words; ++word)
                if (!std::isfinite(result[info.outputOffsets[output] + word])) return Result::NonFinite;
        }
        for (auto word = 0u; word < info.resultWords; ++word)
            std::memcpy(out + std::size_t{word} * kLbLanes + p, &result[word], sizeof(float));
    }
    return Result::Ok;
}

auto table(ParticleBatchPlan& plan, const BatchStep& step, std::size_t size) noexcept -> Result
{
    const auto op = static_cast<LbVmOp>(step.op);
    if (step.op == 0 || step.op >= vm::kLbVmOpCount) return Result::UnsupportedBinary;
    auto* out = plan.column(step.output);
    const float* in[vm::kLbVmMaxInputs]{};
    for (auto input = 0u; input < step.inputCount && input < vm::kLbVmMaxInputs; ++input)
        in[input] = plan.column(plan.inputs[step.firstInput + input]);
    switch (op)
    {
    case LbVmOp::AddF1: return arithmetic<Arith::Add, 1, 1>(out, in[0], in[1], size);
    case LbVmOp::AddF2: return arithmetic<Arith::Add, 2, 2>(out, in[0], in[1], size);
    case LbVmOp::AddF3: return arithmetic<Arith::Add, 3, 3>(out, in[0], in[1], size);
    case LbVmOp::AddF4: return arithmetic<Arith::Add, 4, 4>(out, in[0], in[1], size);
    case LbVmOp::SubtractF1: return arithmetic<Arith::Subtract, 1, 1>(out, in[0], in[1], size);
    case LbVmOp::SubtractF2: return arithmetic<Arith::Subtract, 2, 2>(out, in[0], in[1], size);
    case LbVmOp::SubtractF3: return arithmetic<Arith::Subtract, 3, 3>(out, in[0], in[1], size);
    case LbVmOp::SubtractF4: return arithmetic<Arith::Subtract, 4, 4>(out, in[0], in[1], size);
    case LbVmOp::MultiplyF1: return arithmetic<Arith::Multiply, 1, 1>(out, in[0], in[1], size);
    case LbVmOp::MultiplyF2: return arithmetic<Arith::Multiply, 2, 2>(out, in[0], in[1], size);
    case LbVmOp::MultiplyF3: return arithmetic<Arith::Multiply, 3, 3>(out, in[0], in[1], size);
    case LbVmOp::MultiplyF4: return arithmetic<Arith::Multiply, 4, 4>(out, in[0], in[1], size);
    case LbVmOp::MultiplyF2F1: return arithmetic<Arith::Multiply, 2, 1>(out, in[0], in[1], size);
    case LbVmOp::MultiplyF3F1: return arithmetic<Arith::Multiply, 3, 1>(out, in[0], in[1], size);
    case LbVmOp::MultiplyF4F1: return arithmetic<Arith::Multiply, 4, 1>(out, in[0], in[1], size);
    case LbVmOp::DivideF1: return arithmetic<Arith::Divide, 1, 1>(out, in[0], in[1], size);
    case LbVmOp::DivideF2: return arithmetic<Arith::Divide, 2, 2>(out, in[0], in[1], size);
    case LbVmOp::DivideF3: return arithmetic<Arith::Divide, 3, 3>(out, in[0], in[1], size);
    case LbVmOp::DivideF4: return arithmetic<Arith::Divide, 4, 4>(out, in[0], in[1], size);
    case LbVmOp::DivideF2F1: return arithmetic<Arith::Divide, 2, 1>(out, in[0], in[1], size);
    case LbVmOp::DivideF3F1: return arithmetic<Arith::Divide, 3, 1>(out, in[0], in[1], size);
    case LbVmOp::DivideF4F1: return arithmetic<Arith::Divide, 4, 1>(out, in[0], in[1], size);
    case LbVmOp::AddI32:
    case LbVmOp::SubtractI32:
    case LbVmOp::MultiplyI32:
    case LbVmOp::DivideI32: return integer(op, out, in[0], in[1], size);
    case LbVmOp::MoveF1:
    case LbVmOp::MoveI32: copyWords(out, in[0], 1, size); return Result::Ok;
    case LbVmOp::MoveF2: copyWords(out, in[0], 2, size); return Result::Ok;
    case LbVmOp::MoveF3: copyWords(out, in[0], 3, size); return Result::Ok;
    case LbVmOp::MoveF4: copyWords(out, in[0], 4, size); return Result::Ok;
    case LbVmOp::MoveM33: copyWords(out, in[0], 9, size); return Result::Ok;
    case LbVmOp::MoveM34: copyWords(out, in[0], 12, size); return Result::Ok;
    case LbVmOp::MoveM44: copyWords(out, in[0], 16, size); return Result::Ok;
    case LbVmOp::BroadcastF2:
    case LbVmOp::BroadcastF3:
    case LbVmOp::BroadcastF4:
    {
        const auto words = op == LbVmOp::BroadcastF2 ? 2u : op == LbVmOp::BroadcastF3 ? 3u : 4u;
        for (auto word = 0u; word < words; ++word) copyWords(out + word * kLbLanes, in[0], 1, size);
        return Result::Ok;
    }
    case LbVmOp::ExtendF2F3: copyWords(out, in[0], 2, size); copyWords(out + 2 * kLbLanes, in[1], 1, size); return Result::Ok;
    case LbVmOp::ExtendF2F4:
        copyWords(out, in[0], 2, size);
        copyWords(out + 2 * kLbLanes, in[1], 1, size);
        copyWords(out + 3 * kLbLanes, in[1], 1, size);
        return Result::Ok;
    case LbVmOp::ExtendF3F4: copyWords(out, in[0], 3, size); copyWords(out + 3 * kLbLanes, in[1], 1, size); return Result::Ok;
    case LbVmOp::TruncateF3F2:
    case LbVmOp::TruncateF4F2: copyWords(out, in[0], 2, size); return Result::Ok;
    case LbVmOp::TruncateF4F3: copyWords(out, in[0], 3, size); return Result::Ok;
    case LbVmOp::FloatToInt32:
        for (auto p = std::size_t{}; p < size; ++p)
        {
            const auto value = in[0][p];
            if (!std::isfinite(value)) return Result::NonFinite;
            const auto truncated = std::trunc(value);
            if (truncated < -2147483648.0f || truncated >= 2147483648.0f) return Result::ArithmeticOverflow;
            out[p] = intToWord(static_cast<std::int32_t>(truncated));
        }
        return Result::Ok;
    case LbVmOp::Int32ToFloat:
        for (auto p = std::size_t{}; p < size; ++p) out[p] = static_cast<float>(wordToInt(in[0][p]));
        return Result::Ok;
    case LbVmOp::ComposeMatrixM34:
        for (auto row = 0u; row < 3; ++row) copyWords(out + row * 4 * kLbLanes, in[row], 4, size);
        return finiteWords(out, 12, size) ? Result::Ok : Result::NonFinite;
    case LbVmOp::ComposeMatrixM44:
        for (auto row = 0u; row < 4; ++row) copyWords(out + row * 4 * kLbLanes, in[row], 4, size);
        return finiteWords(out, 16, size) ? Result::Ok : Result::NonFinite;
    default: return reference(op, out, in, size);
    }
}
} // namespace liberafx::cpu_particle_batch_kernels_detail

namespace liberafx::cpu_particle_detail {
using namespace vfx_runtime_detail;
using namespace cpu_particle_batch_kernels_detail;

auto System::callBatchStep(ParticleBatchPlan& plan, const BatchStep& step, const std::uint32_t* particles,
    std::size_t size, double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    const auto* descriptor = plan.bindings[step.node].descriptor;
    if (descriptor == nullptr) return Result::UnknownCustomNode;
    CustomValueSlot inputSlots[kLbCustomMaxInputs];
    CustomValueSlot outputSlots[kLbCustomMaxOutputs];
    auto inputWords = std::uint32_t{0};
    for (auto input = 0u; input < descriptor->inputCount; ++input)
    {
        const auto words = vmTypeWords(descriptor->inputTypes[input]);
        inputSlots[input] = {descriptor->inputTypes[input], descriptor->inputIsColor[input], static_cast<std::uint16_t>(words), inputWords};
        inputWords += packedWords(words);
    }
    auto outputWords = std::uint32_t{0};
    for (auto output = 0u; output < descriptor->outputCount; ++output)
    {
        const auto words = vmTypeWords(descriptor->outputTypes[output]);
        outputSlots[output] = {descriptor->outputTypes[output], descriptor->outputIsColor[output], static_cast<std::uint16_t>(words), outputWords};
        outputWords += packedWords(words);
    }
    alignas(16) float inputs[kLbCustomMaxInputs * 16];
    alignas(16) float outputs[kLbCustomMaxOutputs * 16];
    alignas(64) std::uint8_t state[64]{};
    auto invocation = CustomNodeInvocation{};
    invocation.inputCount = descriptor->inputCount;
    invocation.inputSlots = inputSlots;
    invocation.outputCount = descriptor->outputCount;
    invocation.outputSlots = outputSlots;
    invocation.constants = plan.callConstants.data() + step.aux;
    invocation.constantCount = inputWords;
    invocation.state = state;
    invocation.context = descriptor->context;
    invocation.effectTime = time;
    invocation.frameDelta = frameDelta;
    invocation.hasTimeContext = true;
    invocation.realEffectTime = realTime;
    invocation.realFrameDelta = realDelta;
    invocation.quality = &quality;
    // Bit tests rather than std::isfinite: some MSVC toolsets call out per element (#151).
    const auto finiteOutputs = [&](std::size_t count, auto&& word) noexcept {
        auto bad = 0u;
        for (auto output = 0u; output < descriptor->outputCount; ++output)
        {
            if (outputSlots[output].type == kLbTypeInt32) continue;
            for (auto w = 0u; w < outputSlots[output].words; ++w)
                for (auto p = std::size_t{}; p < count; ++p)
                {
                    auto bits = std::uint32_t{};
                    const auto value = word(outputSlots[output].offset + w, p);
                    std::memcpy(&bits, &value, sizeof(bits));
                    bad |= (bits & 0x7f800000u) == 0x7f800000u ? 1u : 0u;
                }
        }
        return bad == 0;
    };
    if (step.kind == BatchStepKind::CallBatch)
    {
        const float* inputColumns[kLbCustomMaxInputs * 16];
        float* outputColumns[kLbCustomMaxOutputs * 16];
        auto inputCount = 0u, outputCount = 0u;
        for (auto input = 0u; input < descriptor->inputCount; ++input)
            for (auto word = 0u; word < inputSlots[input].words; ++word)
                inputColumns[inputCount++] = plan.column(plan.inputs[step.firstInput + input] + word);
        for (auto output = 0u; output < descriptor->outputCount; ++output)
            for (auto word = 0u; word < outputSlots[output].words; ++word)
                outputColumns[outputCount++] = plan.column(step.output + outputSlots[output].offset + word);
        current = particles[0];
        invocation.time = particleData.age[particles[0]];
        invocation.realInstanceAge = std::max(0.0, realTime - particleData.realStart[particles[0]]);
        const auto status = descriptor->functionBatch(invocation, size, inputColumns, outputColumns);
        if (status != Result::Ok) return status;
        // The columns were just collected: check them directly.
        auto finite = true;
        for (auto output = 0u, column = 0u; output < descriptor->outputCount; ++output)
            for (auto word = 0u; word < outputSlots[output].words; ++word, ++column)
                if (outputSlots[output].type != kLbTypeInt32) finite &= finiteWords(outputColumns[column], 1, size);
        return finite ? Result::Ok : Result::NonFinite;
    }
    invocation.inputs = inputs;
    invocation.outputs = outputs;
    for (auto p = std::size_t{}; p < size; ++p)
    {
        const auto slot = particles[p];
        for (auto input = 0u; input < descriptor->inputCount; ++input)
        {
            const auto* column = plan.column(plan.inputs[step.firstInput + input]);
            for (auto word = 0u; word < inputSlots[input].words; ++word)
                std::memcpy(inputs + inputSlots[input].offset + word, column + std::size_t{word} * kLbLanes + p, sizeof(float));
        }
        current = slot;
        invocation.time = particleData.age[slot];
        invocation.realInstanceAge = std::max(0.0, realTime - particleData.realStart[slot]);
        const auto status = descriptor->function(invocation);
        if (status != Result::Ok) return status;
        if (!finiteOutputs(1, [&](std::uint32_t word, std::size_t) { return outputs[word]; })) return Result::NonFinite;
        for (auto word = 0u; word < outputWords; ++word)
            std::memcpy(plan.column(step.output + word) + p, outputs + word, sizeof(float));
    }
    return Result::Ok;
}

auto System::runBatchValues(ParticleBatchPlan& plan, const std::uint32_t* particles, std::size_t size, double time,
    const HostQualitySnapshot& quality) noexcept -> Result
{
    auto& data = particleData;
    for (const auto& step : plan.values)
    {
        auto* out = plan.column(step.output);
        auto status = Result::Ok;
#if defined(LIBERAFX_PHASE_TIMERS)
        const auto stepStart = phase_timers::cycleCounter();
#endif
        switch (step.kind)
        {
        case BatchStepKind::Table: status = table(plan, step, size); break;
        case BatchStepKind::Time:
            for (auto p = std::size_t{}; p < size; ++p) out[p] = static_cast<float>(data.age[particles[p]]);
            break;
        case BatchStepKind::Curve:
        {
            const auto* source = step.inputCount != 0 ? plan.column(plan.inputs[step.firstInput]) : nullptr;
            const auto* keys = plan.curves + std::size_t{step.aux} * kLbCurveKeySize;
            for (auto p = std::size_t{}; p < size; ++p)
            {
                const auto sampleTime = source ? static_cast<double>(source[p]) : data.age[particles[p]];
                if (!std::isfinite(sampleTime)) return Result::NonFinite;
                const auto value = static_cast<float>(evaluateCurve(keys, step.auxCount, sampleTime));
                if (!std::isfinite(value)) return Result::NonFinite;
                out[p] = value;
            }
            break;
        }
        case BatchStepKind::Attribute:
        {
            const auto words = [&](const auto& columns, unsigned count) noexcept {
                for (auto word = 0u; word < count; ++word)
                    for (auto p = std::size_t{}; p < size; ++p) out[word * kLbLanes + p] = columns[word][particles[p]];
            };
            switch (step.op)
            {
            case 0x10: words(data.position, 3); break;
            case 0x11: words(data.velocity, 3); break;
            case 0x12: words(data.color, 4); break;
            case 0x13: words(data.size, 2); break;
            case 0x14: for (auto p = std::size_t{}; p < size; ++p) out[p] = data.life[particles[p]]; break;
            case 0x15: for (auto p = std::size_t{}; p < size; ++p) out[p] = static_cast<float>(data.age[particles[p]]); break;
            case 0x16:
                for (auto p = std::size_t{}; p < size; ++p) out[p] = static_cast<float>(static_cast<double>(data.id[particles[p]]));
                break;
            case 0x17:
                for (auto p = std::size_t{}; p < size; ++p) out[p] = static_cast<float>(particleSeed(seed, data.id[particles[p]]));
                break;
            case 0x18: for (auto p = std::size_t{}; p < size; ++p) out[p] = static_cast<float>(stepDelta); break;
            default: return Result::InvalidArgument;
            }
            const auto count = step.op <= 0x11 ? 3u : step.op == 0x12 ? 4u : step.op == 0x13 ? 2u : 1u;
            if (!finiteWords(out, count, size)) return Result::NonFinite;
            break;
        }
        case BatchStepKind::LifetimeColor:
        {
            // Particle operation 0x49: Age / Lifetime, Clamp 0..1, 1 - x, in float.
            const auto* red = plan.column(plan.inputs[step.firstInput]);
            const auto* green = plan.column(plan.inputs[step.firstInput + 1]);
            const auto* blue = plan.column(plan.inputs[step.firstInput + 2]);
            for (auto p = std::size_t{}; p < size; ++p)
            {
                const auto age = static_cast<float>(data.age[particles[p]]), life = data.life[particles[p]];
                if (life == 0) return Result::DivideByZero;
                const auto ratio = age / life;
                if (!std::isfinite(ratio)) return Result::NonFinite;
                out[p] = red[p];
                out[kLbLanes + p] = green[p];
                out[2 * kLbLanes + p] = blue[p];
                out[3 * kLbLanes + p] = 1.0f - std::max(0.0f, std::min(ratio, 1.0f));
            }
            if (!finiteWords(out, 4, size)) return Result::NonFinite;
            break;
        }
        case BatchStepKind::Call:
        case BatchStepKind::CallBatch: status = callBatchStep(plan, step, particles, size, time, quality); break;
        }
#if defined(LIBERAFX_PHASE_TIMERS)
        {
            auto& steps = phase_timers::stepTotals();
            const auto kind = static_cast<std::size_t>(step.kind) % phase_timers::kLbStepKinds;
            // Calls are keyed by the custom node's type id (its last 10 bits), the rest by the op.
            const auto* called = (step.kind == BatchStepKind::Call || step.kind == BatchStepKind::CallBatch)
                ? plan.bindings[step.node].descriptor : nullptr;
            const auto op = called ? (called->typeId[15] | (called->typeId[14] & 3u) << 8)
                                   : static_cast<std::size_t>(step.op) % phase_timers::kLbStepOps;
            steps.cycles[kind][op] += phase_timers::cycleCounter() - stepStart;
            ++steps.blocks[kind][op];
        }
#endif
        if (status != Result::Ok) return status;
    }
    return Result::Ok;
}

auto System::runBatchCommand(const ParticleBatchPlan& plan, const BatchCommand& command, std::uint32_t slot,
    std::size_t lane) noexcept -> Result
{
    auto& data = particleData;
    const auto in = [&](unsigned input, unsigned word) noexcept {
        return plan.column(plan.inputs[command.firstInput + input] + word)[lane];
    };
    switch (command.operation)
    {
    case 0x20: for (auto word = 0u; word < 3; ++word) data.position[word][slot] = in(0, word); return Result::Ok;
    case 0x21: for (auto word = 0u; word < 3; ++word) data.velocity[word][slot] = in(0, word); return Result::Ok;
    case 0x22: for (auto word = 0u; word < 4; ++word) data.color[word][slot] = in(0, word); return Result::Ok;
    case 0x23:
        if (in(0, 0) < 0 || in(0, 1) < 0) return Result::InvalidArgument;
        for (auto word = 0u; word < 2; ++word) data.size[word][slot] = in(0, word);
        return Result::Ok;
    case 0x24:
        if (in(0, 0) < 0) return Result::InvalidArgument;
        data.life[slot] = in(0, 0);
        return Result::Ok;
    case 0x25:
    {
        const float acceleration[3] = {in(0, 0), in(0, 1), in(0, 2)};
        return moveParticle(data, slot, acceleration, static_cast<float>(stepDelta));
    }
    case 0x26:
        if (!std::isfinite(in(0, 0)) || in(0, 0) < 0) return Result::InvalidArgument;
        data.age[slot] = in(0, 0);
        return Result::Ok;
    default:
    {
        // Set Custom and the Location write: the particle callback itself, with the packed inputs.
        const auto* descriptor = plan.bindings[command.node].descriptor;
        if (descriptor == nullptr) return Result::UnknownCustomNode;
        alignas(16) float inputs[kLbCustomMaxInputs * 16]{};
        alignas(16) float constants[kLbCustomMaxInputs * 16]{};
        CustomValueSlot slots[kLbCustomMaxInputs];
        auto offset = std::uint32_t{0};
        for (auto input = 0u; input < command.inputCount; ++input)
        {
            const auto words = vmTypeWords(plan.inputTypes[command.firstInput + input]);
            slots[input] = {plan.inputTypes[command.firstInput + input], descriptor->inputIsColor[input], static_cast<std::uint16_t>(words), offset};
            for (auto word = 0u; word < words; ++word) inputs[offset + word] = in(input, word);
            offset += packedWords(words);
        }
        auto invocation = CustomNodeInvocation{};
        invocation.inputs = inputs;
        invocation.inputCount = command.inputCount;
        invocation.inputSlots = slots;
        invocation.constants = constants;
        invocation.constantCount = offset;
        invocation.context = descriptor->context;
        current = slot;
        return descriptor->function(invocation);
    }
    }
}

auto System::evaluateBatch(ParticleBatchPlan& plan, const std::uint32_t* particles, std::size_t size, double time,
    const HostQualitySnapshot& quality, bool* commandsStarted) noexcept -> Result
{
    if (plan.uniformStatus != Result::Ok) return plan.uniformStatus;
    auto valuesPhase = phase_timers::Scope{phase_timers::Phase::BatchValues};
    const auto status = runBatchValues(plan, particles, size, time, quality);
    valuesPhase.stop();
    if (status != Result::Ok) return status;
    phase_timers::Scope commandsPhase{phase_timers::Phase::BatchCommands};
    // All values are sampled before Signals, as in the interpreter. The Update caller requests ordered retirement as
    // well as the marker that distinguishes pure failures from already committed commands.
    if (commandsStarted) *commandsStarted = true;
    for (auto p = std::size_t{}; p < size; ++p)
    {
        const auto slot = particles[p];
        for (const auto& command : plan.commands)
        {
            const auto result = runBatchCommand(plan, command, slot, p);
            if (result != Result::Ok) return result;
        }
        if (commandsStarted && particleData.age[slot] >= particleData.life[slot])
        {
            lifecycleJournal.record(CpuParticleLifecycleKind::Death, particleData, slot);
            recordEventPoint(kLbEventDeath, slot);
            particleData.active[slot] = false;
            --live;
        }
    }
    return Result::Ok;
}
} // namespace liberafx::cpu_particle_detail
