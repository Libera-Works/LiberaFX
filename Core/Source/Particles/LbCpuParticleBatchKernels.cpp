// CPU particle batch kernels (#144 stage 4). Each step runs over a block of particles, one column per value word.
// Every kernel computes what the interpreter computes (LbVfxInstanceEvaluation.cpp, CustomNodeCalls.inl and the
// particle callbacks in LbCpuParticleNodes.cpp) with the same float operations in the same order: kernels vectorise
// across particles only, so batch and interpreter results are bit-identical. Table operations without a column
// kernel gather each particle's words and call the same reference function as the interpreter.
#include "liberafx/math/LbFloatPolicy.h"
#include "../Host/LbPhaseTimers.h"
#include "LbCpuParticlesInternal.h"
#include "../Vm/LbVfxRuntimeValueInternal.h"
#include "../Math/LbCurveLut.h"
#include "liberafx/LbVmReference.h"
#include "LbCpuParticleBatchKernels.h"

namespace liberafx::cpu_particle_batch_kernels_detail {
using namespace vfx_runtime_detail;
using cpu_particle_detail::ParticleBatchPlan;
using cpu_particle_detail::BatchStep;
using cpu_particle_detail::BatchGate;
using cpu_particle_detail::kLbNoMask;
using cpu_particle_detail::ParticleStorage;
using vm::LbVmOp;

enum class Arith { Add, Subtract, Multiply, Divide };

// The interpreter's arithmetic<op, width, bWidth>: divisors are checked first, then every result must be finite.
template <Arith op, unsigned width, unsigned bWidth>
auto arithmetic(float* out, const float* a, const float* b, std::size_t size, std::size_t stride) noexcept -> Result
{
    if constexpr (op == Arith::Divide)
    {
        for (auto word = 0u; word < bWidth; ++word)
            for (auto p = std::size_t{}; p < size; ++p)
                if (b[word * stride + p] == 0.0f) return Result::DivideByZero;
    }
    for (auto word = 0u; word < width; ++word)
    {
        float* __restrict o = out + word * stride;
        const float* __restrict x = a + word * stride;
        const float* __restrict y = b + (bWidth == 1 ? 0u : word) * stride;
        for (auto p = std::size_t{}; p < size; ++p)
        {
            if constexpr (op == Arith::Add) o[p] = x[p] + y[p];
            if constexpr (op == Arith::Subtract) o[p] = x[p] - y[p];
            if constexpr (op == Arith::Multiply) o[p] = x[p] * y[p];
            if constexpr (op == Arith::Divide) o[p] = x[p] / y[p];
        }
    }
    return finiteWords(out, width, size, stride) ? Result::Ok : Result::NonFinite;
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

auto table(ParticleBatchPlan& plan, const BatchStep& step, std::size_t size) noexcept -> Result
{
    const auto op = static_cast<LbVmOp>(step.op);
    if (step.op == 0 || step.op >= vm::kLbVmOpCount) return Result::UnsupportedBinary;
    const std::size_t stride = plan.width;
    auto* out = plan.column(step.output);
    const float* in[vm::kLbVmMaxInputs]{};
    for (auto input = 0u; input < step.inputCount && input < vm::kLbVmMaxInputs; ++input)
        in[input] = plan.column(plan.inputs[step.firstInput + input]);
    switch (op)
    {
    case LbVmOp::AddF1: return arithmetic<Arith::Add, 1, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::AddF2: return arithmetic<Arith::Add, 2, 2>(out, in[0], in[1], size, stride);
    case LbVmOp::AddF3: return arithmetic<Arith::Add, 3, 3>(out, in[0], in[1], size, stride);
    case LbVmOp::AddF4: return arithmetic<Arith::Add, 4, 4>(out, in[0], in[1], size, stride);
    case LbVmOp::SubtractF1: return arithmetic<Arith::Subtract, 1, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::SubtractF2: return arithmetic<Arith::Subtract, 2, 2>(out, in[0], in[1], size, stride);
    case LbVmOp::SubtractF3: return arithmetic<Arith::Subtract, 3, 3>(out, in[0], in[1], size, stride);
    case LbVmOp::SubtractF4: return arithmetic<Arith::Subtract, 4, 4>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF1: return arithmetic<Arith::Multiply, 1, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF2: return arithmetic<Arith::Multiply, 2, 2>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF3: return arithmetic<Arith::Multiply, 3, 3>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF4: return arithmetic<Arith::Multiply, 4, 4>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF2F1: return arithmetic<Arith::Multiply, 2, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF3F1: return arithmetic<Arith::Multiply, 3, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF4F1: return arithmetic<Arith::Multiply, 4, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF1: return arithmetic<Arith::Divide, 1, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF2: return arithmetic<Arith::Divide, 2, 2>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF3: return arithmetic<Arith::Divide, 3, 3>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF4: return arithmetic<Arith::Divide, 4, 4>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF2F1: return arithmetic<Arith::Divide, 2, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF3F1: return arithmetic<Arith::Divide, 3, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF4F1: return arithmetic<Arith::Divide, 4, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::AddI32:
    case LbVmOp::SubtractI32:
    case LbVmOp::MultiplyI32:
    case LbVmOp::DivideI32: return integer(op, out, in[0], in[1], size);
    case LbVmOp::MoveF1:
    case LbVmOp::MoveI32: copyWords(out, in[0], 1, size, stride); return Result::Ok;
    case LbVmOp::MoveF2: copyWords(out, in[0], 2, size, stride); return Result::Ok;
    case LbVmOp::MoveF3: copyWords(out, in[0], 3, size, stride); return Result::Ok;
    case LbVmOp::MoveF4: copyWords(out, in[0], 4, size, stride); return Result::Ok;
    case LbVmOp::MoveM33: copyWords(out, in[0], 9, size, stride); return Result::Ok;
    case LbVmOp::MoveM34: copyWords(out, in[0], 12, size, stride); return Result::Ok;
    case LbVmOp::MoveM44: copyWords(out, in[0], 16, size, stride); return Result::Ok;
    case LbVmOp::BroadcastF2:
    case LbVmOp::BroadcastF3:
    case LbVmOp::BroadcastF4:
    {
        const auto words = op == LbVmOp::BroadcastF2 ? 2u : op == LbVmOp::BroadcastF3 ? 3u : 4u;
        for (auto word = 0u; word < words; ++word) copyWords(out + word * stride, in[0], 1, size, stride);
        return Result::Ok;
    }
    case LbVmOp::ExtendF2F3: copyWords(out, in[0], 2, size, stride); copyWords(out + 2 * stride, in[1], 1, size, stride); return Result::Ok;
    case LbVmOp::ExtendF2F4:
        copyWords(out, in[0], 2, size, stride);
        copyWords(out + 2 * stride, in[1], 1, size, stride);
        copyWords(out + 3 * stride, in[1], 1, size, stride);
        return Result::Ok;
    case LbVmOp::ExtendF3F4: copyWords(out, in[0], 3, size, stride); copyWords(out + 3 * stride, in[1], 1, size, stride); return Result::Ok;
    case LbVmOp::TruncateF3F2:
    case LbVmOp::TruncateF4F2: copyWords(out, in[0], 2, size, stride); return Result::Ok;
    case LbVmOp::TruncateF4F3: copyWords(out, in[0], 3, size, stride); return Result::Ok;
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
        for (auto row = 0u; row < 3; ++row) copyWords(out + row * 4 * stride, in[row], 4, size, stride);
        return finiteWords(out, 12, size, stride) ? Result::Ok : Result::NonFinite;
    case LbVmOp::ComposeMatrixM44:
        for (auto row = 0u; row < 4; ++row) copyWords(out + row * 4 * stride, in[row], 4, size, stride);
        return finiteWords(out, 16, size, stride) ? Result::Ok : Result::NonFinite;
    default:
    {
        // #270: every other op through its compile-time column kernel (the same results as reference(), lane by lane).
        switch (vm::columnKernel(op)(out, in, size, stride))
        {
        case vm::LbColumnStatus::Ok: return Result::Ok;
        case vm::LbColumnStatus::NonFinite: return Result::NonFinite;
        default: return Result::InvalidValueType;
        }
    }
    }
}

// #151 a Compare node: the condition as 1 or 0 and, when its Signal goes somewhere, the particles that send it (a rising
// edge needs the last condition, which the block's commands write back).
template <typename Condition>
void compareColumns(float* out, const float* a, const float* b, std::size_t size, Condition condition) noexcept
{
    for (auto p = std::size_t{}; p < size; ++p) out[p] = condition(a[p], b[p]) ? 1.0f : 0.0f;
}

void compare(ParticleBatchPlan& plan, const BatchStep& step, const ParticleStorage& data, const std::uint32_t* particles,
    std::size_t size) noexcept
{
    auto* out = plan.column(step.output);
    const auto* a = plan.column(plan.inputs[step.firstInput]);
    const auto* b = plan.column(plan.inputs[step.firstInput + 1]);
    switch (step.op)
    {
    case 0: compareColumns(out, a, b, size, [](float x, float y) { return x < y; }); break;
    case 1: compareColumns(out, a, b, size, [](float x, float y) { return x <= y; }); break;
    case 2: compareColumns(out, a, b, size, [](float x, float y) { return x == y; }); break;
    case 3: compareColumns(out, a, b, size, [](float x, float y) { return x != y; }); break;
    case 4: compareColumns(out, a, b, size, [](float x, float y) { return x >= y; }); break;
    default: compareColumns(out, a, b, size, [](float x, float y) { return x > y; }); break;
    }
    if (step.aux == kLbNoMask) return;
    auto* mask = plan.column(step.aux);
    if (step.auxCount == 0)
    {
        std::copy_n(out, size, mask);
        return;
    }
    const auto* previous = data.conditions[step.auxCount - 1].data();
    for (auto p = std::size_t{}; p < size; ++p) mask[p] = previous[particles[p]] != 0 ? 0.0f : out[p];
}

// #151: a gate's number and working columns at the start of the step.
void startGate(ParticleBatchPlan& plan, const BatchGate& gate, const ParticleStorage& data, const std::uint32_t* particles,
    std::size_t size) noexcept
{
    auto* number = plan.column(gate.number);
    auto* first = plan.column(gate.working);
    std::fill_n(number, size, 0.0f);
    std::fill_n(first, size, 0.0f);
    std::fill_n(plan.column(gate.working + 1), size, 0.0f);
    if (gate.state == kLbNoMask) return;
    const auto* stored = data.logical[gate.state].data();
    if (gate.settings.kind != GateKind::And)
        for (auto p = std::size_t{}; p < size; ++p) number[p] = static_cast<float>(stored[particles[p]]);
    if (gate.settings.kind != GateKind::Counter)
        for (auto p = std::size_t{}; p < size; ++p) first[p] = static_cast<float>(stored[particles[p]]);
}

// #151: one Signal at a gate: the node's onSignal (LbLogicalNodes.cpp) for every particle it reaches.
auto signalGate(ParticleBatchPlan& plan, const BatchStep& step, const ParticleStorage& data, const std::uint32_t* particles,
    std::size_t size, const HostQualitySnapshot& quality) noexcept -> Result
{
    const auto& arrival = plan.gateSignals[step.aux];
    const auto& gate = plan.gates[arrival.gate];
    const auto* sent = arrival.sent == kLbNoMask ? nullptr : plan.column(arrival.sent);
    auto* number = plan.column(step.output);
    auto* first = plan.column(gate.working);
    auto* second = plan.column(gate.working + 1);
    auto* emitted = gate.settings.branches != 0 ? plan.column(arrival.masks) : nullptr;
    std::copy_n(plan.column(arrival.before), size, number);
    for (auto branch = 0u; branch < gate.settings.branches; ++branch) std::fill_n(plan.column(arrival.masks + branch), size, 0.0f);
    const auto each = [&](auto&& arrive) noexcept {
        for (auto p = std::size_t{}; p < size; ++p)
            if (sent == nullptr || sent[p] != 0) arrive(p);
    };
    switch (gate.settings.kind)
    {
    case GateKind::And:
    case GateKind::AndUpdate:
    case GateKind::Or:
    {
        if (arrival.slot == 2)
        {
            each([&](std::size_t p) noexcept { first[p] = number[p] = 0; });
            break;
        }
        const auto either = gate.settings.kind == GateKind::Or;
        const auto bit = arrival.slot + 1u;
        each([&](std::size_t p) noexcept {
            if (second[p] != 0) return; // once per step; what comes later is not remembered
            const auto arrived = either ? 3u : static_cast<std::uint32_t>(first[p]) | bit;
            first[p] = arrived == 3 ? 0.0f : static_cast<float>(arrived);
            if (arrived == 3) number[p] = second[p] = emitted[p] = 1;
        });
        break;
    }
    case GateKind::Pulse:
    case GateKind::Latch:
        each([&](std::size_t p) noexcept { first[p] = number[p] = arrival.slot == 0 ? 1.0f : 0.0f; });
        break;
    case GateKind::Counter:
    {
        if (arrival.slot == 1)
        {
            each([&](std::size_t p) noexcept {
                first[p] = 1;
                second[p] = number[p] = 0;
            });
            break;
        }
        const auto* stored = gate.state == kLbNoMask ? nullptr : data.logical[gate.state].data();
        auto full = false;
        each([&](std::size_t p) noexcept {
            const auto count = (stored == nullptr || first[p] != 0 ? 0.0 : stored[particles[p]]) + static_cast<double>(second[p]);
            full |= count >= kLbGateCounterLimit;
            second[p] += 1;
            number[p] = static_cast<float>(count + 1);
        });
        if (full) return Result::CounterOverflow;
        break;
    }
    case GateKind::Quality:
    {
        if (sent != nullptr && std::all_of(sent, sent + size, [](float value) { return value == 0; })) break;
        auto passes = false;
        const auto status = compareHostQuality(quality, static_cast<QualityComparison>(gate.settings.comparison),
            static_cast<HostQualityTier>(gate.settings.tier), passes);
        if (status != Result::Ok) return status;
        auto* taken = plan.column(arrival.masks + (passes ? 0u : 1u));
        each([&](std::size_t p) noexcept {
            first[p] = number[p] = passes ? 1.0f : 0.0f;
            taken[p] = 1;
        });
        break;
    }
    }
    return Result::Ok;
}

// #151: what the gates keep after the step, once the block's values hold.
void storeGates(const ParticleBatchPlan& plan, ParticleStorage& data, const std::uint32_t* particles, std::size_t firstLane,
    std::size_t size) noexcept
{
    for (const auto& gate : plan.gates)
    {
        if (gate.state == kLbNoMask) continue;
        auto* stored = data.logical[gate.state].data();
        const auto* first = plan.column(gate.working) + firstLane;
        const auto* second = plan.column(gate.working + 1) + firstLane;
        const auto counter = gate.settings.kind == GateKind::Counter;
        for (auto p = std::size_t{}; p < size; ++p)
        {
            auto& value = stored[particles[firstLane + p]];
            value = !counter ? first[p] : (first[p] != 0 ? 0.0 : value) + static_cast<double>(second[p]);
        }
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
    invocation.inputsFinite = step.inputsFinite;
    // #257: Point Set Count in a particle stage reads the scope's published counts, as the root graph does.
    if (pointSets && !pointSets->counts.empty())
    {
        invocation.pointSetCounts = pointSets->counts.data();
        invocation.pointSetCountSize = static_cast<std::uint32_t>(pointSets->counts.size());
        invocation.pointSetEventTotals = pointSets->eventTotals.data();
        invocation.pointSetEventTotalSize = static_cast<std::uint32_t>(pointSets->eventTotals.size());
    }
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
        setCurrent(particles[0]);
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
    // #270: every per-particle Call runs through this one block loop: particles in order, the first error returned.
    // A Core particle operation is found once per block and called directly; any other node calls its function.
    // #292: the words to gather, check and write are listed once per block, so each particle runs three flat loops
    // (the same copies, checks and order as the nested loops over slots and words they replace).
    const auto runBlock = [&](auto&& call) noexcept -> Result {
        const float* gatherFrom[kLbCustomMaxInputs * 16];
        std::uint32_t gatherTo[kLbCustomMaxInputs * 16];
        auto gathered = 0u;
        for (auto input = 0u; input < descriptor->inputCount; ++input)
        {
            const auto* column = plan.column(plan.inputs[step.firstInput + input]);
            for (auto word = 0u; word < inputSlots[input].words; ++word, ++gathered)
            {
                gatherFrom[gathered] = column + std::size_t{word} * plan.width;
                gatherTo[gathered] = inputSlots[input].offset + word;
            }
        }
        std::uint32_t checked[kLbCustomMaxOutputs * 16];
        auto checks = 0u;
        for (auto output = 0u; output < descriptor->outputCount; ++output)
            if (outputSlots[output].type != kLbTypeInt32)
                for (auto w = 0u; w < outputSlots[output].words; ++w) checked[checks++] = outputSlots[output].offset + w;
        float* outputColumns[kLbCustomMaxOutputs * 16];
        for (auto word = 0u; word < outputWords; ++word) outputColumns[word] = plan.column(step.output + word);
#if defined(LIBERAFX_PHASE_TIMERS)
        // #292 measure: gather / body / write-back cycles of each particle (timer builds only).
        auto gather = std::uint64_t{}, body = std::uint64_t{}, write = std::uint64_t{};
#endif
        for (auto p = std::size_t{}; p < size; ++p)
        {
#if defined(LIBERAFX_PHASE_TIMERS)
            const auto t0 = phase_timers::cycleCounter();
#endif
            const auto slot = particles[p];
            for (auto word = 0u; word < gathered; ++word) std::memcpy(inputs + gatherTo[word], gatherFrom[word] + p, sizeof(float));
            setCurrent(slot);
            invocation.time = particleData.age[slot];
            invocation.realInstanceAge = std::max(0.0, realTime - particleData.realStart[slot]);
#if defined(LIBERAFX_PHASE_TIMERS)
            const auto t1 = phase_timers::cycleCounter();
#endif
            const auto status = call(slot);
#if defined(LIBERAFX_PHASE_TIMERS)
            const auto t2 = phase_timers::cycleCounter();
#endif
            if (status != Result::Ok) return status;
            // Bit tests rather than std::isfinite: some MSVC toolsets call out per element (#151).
            auto bad = 0u;
            for (auto word = 0u; word < checks; ++word)
            {
                auto bits = std::uint32_t{};
                std::memcpy(&bits, outputs + checked[word], sizeof(bits));
                bad |= (bits & 0x7f800000u) == 0x7f800000u ? 1u : 0u;
            }
            if (bad != 0) return Result::NonFinite;
            for (auto word = 0u; word < outputWords; ++word) std::memcpy(outputColumns[word] + p, outputs + word, sizeof(float));
#if defined(LIBERAFX_PHASE_TIMERS)
            const auto t3 = phase_timers::cycleCounter();
            gather += t1 - t0;
            body += t2 - t1;
            write += t3 - t2;
#endif
        }
#if defined(LIBERAFX_PHASE_TIMERS)
        {
            auto& steps = phase_timers::stepTotals();
            const auto op = (descriptor->typeId[15] | (descriptor->typeId[14] & 3u) << 8) % phase_timers::kLbStepOps;
            steps.callGather[op] += gather;
            steps.callBody[op] += body;
            steps.callWrite[op] += write;
            steps.callParticles[op] += size;
            const auto* named = descriptor->function == System::invoke && descriptor->context != nullptr
                ? static_cast<const Callback*>(descriptor->context) : nullptr;
            steps.callOperation[op] = named != nullptr ? named->operation : UINT32_MAX;
            std::memcpy(steps.callTypeId[op], descriptor->typeId, 16);
        }
#endif
        return Result::Ok;
    };
    const auto* callback = descriptor->function == System::invoke && descriptor->context != nullptr
        ? static_cast<const Callback*>(descriptor->context) : nullptr;
    if (callback != nullptr && callback->system == this)
        if (const auto operation = particleOperation(callback->operation))
            return runBlock([&](std::uint32_t slot) noexcept { return operation(*this, *callback, slot, invocation); });
    return runBlock([&](std::uint32_t) noexcept { return descriptor->function(invocation); });
}

auto System::runBatchValues(ParticleBatchPlan& plan, const std::uint32_t* particles, std::size_t size, double time,
    const HostQualitySnapshot& quality) noexcept -> Result
{
    const auto shared = plan.constantSteps + plan.frameSteps;
    if (shared != 0)
    {
        // #270: what every particle shares, once (see ParticleBatchPlan::constantSteps). An error there fails the block,
        // as every particle would; the interpreter then reports it in order.
        const auto fill = [&](std::size_t first, std::size_t last, std::size_t firstColumn, std::size_t lastColumn,
                              std::size_t& filled) noexcept {
            if (first == last || filled >= size) return Result::Ok;
            if (filled == 0)
                if (const auto status = runBatchSteps(plan, first, last, particles, 1, time, quality); status != Result::Ok) return status;
            for (auto index = firstColumn; index < lastColumn; ++index)
            {
                auto* column = plan.column(plan.sharedColumns[index]);
                std::fill_n(column, size, column[0]);
            }
            filled = size;
            return Result::Ok;
        };
        auto status = fill(0, plan.constantSteps, 0, plan.constantColumns, plan.constantsFilled);
        if (status == Result::Ok)
            status = fill(plan.constantSteps, shared, plan.constantColumns, plan.sharedColumns.size(), plan.frameFilled);
        if (status != Result::Ok) return status;
    }
    return runBatchSteps(plan, shared, plan.values.size(), particles, size, time, quality);
}

auto System::runBatchSteps(ParticleBatchPlan& plan, std::size_t firstStep, std::size_t lastStep,
    const std::uint32_t* particles, std::size_t size, double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    auto& data = particleData;
    for (auto index = firstStep; index < lastStep; ++index)
    {
        const auto& step = plan.values[index];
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
        case BatchStepKind::OwnerPhase:
            if (ownerPhase.seconds < 0) status = Result::InvalidArgument;
            else std::fill_n(out, size, step.op == 0 ? intToWord(ownerPhase.phase) : static_cast<float>(ownerPhase.seconds));
            break;
        case BatchStepKind::Curve:
        {
            const auto* source = step.inputCount != 0 ? plan.column(plan.inputs[step.firstInput]) : nullptr;
            if (step.table != kLbNoCurveLut)
            {
                // #270: a baked table, the same float lookup as the interpreter.
                const auto lut = readCurveLut(plan.curveLuts, step.table);
                // The finite check is collected and returned after the loop, so the loop stays branch-free; the
                // result code is the same and nothing reads this step's output once it fails.
                auto finite = true;
                for (auto p = std::size_t{}; p < size; ++p)
                {
                    const auto sampleTime = source ? static_cast<double>(source[p]) : data.age[particles[p]];
                    finite &= std::isfinite(sampleTime);
                    out[p] = curveLutLookup(lut, static_cast<float>(sampleTime));
                }
                if (!finite) return Result::NonFinite;
                break;
            }
            const auto* keys = plan.curves + std::size_t{step.aux} * kLbCurveKeySize;
            // #270: keys in time order (as the editor writes them) find their segment by counting the keys before
            // the sample time, the same pair the binary search finds, without its branches.
            constexpr auto kLbCountedKeys = 64u;
            const auto count = step.auxCount;
            double times[kLbCountedKeys];
            auto ordered = count >= 1 && count <= kLbCountedKeys;
            for (auto key = 0u; ordered && key < count; ++key)
            {
                times[key] = readDouble(keys + std::size_t{key} * kLbCurveKeySize);
                ordered = key == 0 || times[key - 1] <= times[key];
            }
            if (ordered)
            {
                const auto first = readDouble(keys + 8), last = readDouble(keys + std::size_t{count - 1} * kLbCurveKeySize + 8);
                for (auto p = std::size_t{}; p < size; ++p)
                {
                    const auto sampleTime = source ? static_cast<double>(source[p]) : data.age[particles[p]];
                    if (!std::isfinite(sampleTime)) return Result::NonFinite;
                    auto curve = 0.0;
                    if (sampleTime <= times[0]) curve = first;
                    else if (sampleTime >= times[count - 1]) curve = last;
                    else
                    {
                        auto high = 1u;
                        for (auto key = 1u; key + 1 < count; ++key) high += times[key] < sampleTime ? 1u : 0u;
                        curve = curveSegment(keys + std::size_t{high - 1} * kLbCurveKeySize,
                            keys + std::size_t{high} * kLbCurveKeySize, sampleTime);
                    }
                    const auto value = static_cast<float>(curve);
                    if (!std::isfinite(value)) return Result::NonFinite;
                    out[p] = value;
                }
                break;
            }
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
                    for (auto p = std::size_t{}; p < size; ++p) out[word * plan.width + p] = columns[word][particles[p]];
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
            if (!finiteWords(out, count, size, plan.width)) return Result::NonFinite;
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
                out[plan.width + p] = green[p];
                out[2 * plan.width + p] = blue[p];
                out[3 * plan.width + p] = 1.0f - std::max(0.0f, std::min(ratio, 1.0f));
            }
            if (!finiteWords(out, 4, size, plan.width)) return Result::NonFinite;
            break;
        }
        case BatchStepKind::Compare: compare(plan, step, data, particles, size); break;
        case BatchStepKind::Gate: startGate(plan, plan.gates[step.aux], data, particles, size); break;
        case BatchStepKind::GateSignal: status = signalGate(plan, step, data, particles, size, quality); break;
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
            const auto cycles = phase_timers::cycleCounter() - stepStart;
            steps.cycles[kind][op] += cycles;
            ++steps.blocks[kind][op];
            steps.particles[kind][op] += size;
            auto words = std::uint64_t{};
            for (auto input = 0u; input < step.inputCount; ++input)
                words += vmTypeWords(plan.inputTypes[step.firstInput + input]);
            if (step.kind == BatchStepKind::Table && step.op < vm::kLbVmOpCount) words += vm::kLbVmOperations[step.op].resultWords;
            else words += 1; // Time, Attribute, Curve: one result word at least
            steps.words[kind][op] += words * size;
            const auto changes = static_cast<std::size_t>(step.changes) % 4;
            steps.classCycles[changes] += cycles;
            ++steps.classBlocks[changes];
        }
#endif
        if (status != Result::Ok) return status;
    }
    return Result::Ok;
}

auto System::runBatchCommand(const ParticleBatchPlan& plan, const BatchCommand& command, std::uint32_t slot,
    std::size_t lane, BatchEvents* blockEvents) noexcept -> Result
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
    case 0x28:
        if (blockEvents) deferEmittedEvent(*blockEvents, slot);
        return Result::Ok;
    case 0xC1: return readConstraint(plan, command, slot, lane, blockEvents);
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
        setCurrent(slot);
        return descriptor->function(invocation);
    }
    }
}

// #270: the entry's commands one at a time over all the block's particles when every one is a built-in attribute write.
// Each touches only its own particle, so the per-particle order of the writes is kept. Returns false, with nothing
// changed, when a write would fail: the caller then runs the block particle by particle and reports the same error
// at the same particle.
auto System::runColumnCommands(ParticleBatchPlan& plan, const std::uint32_t* particles, std::size_t size,
    std::size_t first, std::vector<std::uint32_t>* deaths, BatchEvents* blockEvents) noexcept -> bool
{
    auto& data = particleData;
    const std::size_t stride = plan.width;
    const auto* commands = plan.commands.data() + plan.generated;
    const auto* commandsEnd = plan.commands.data() + plan.commands.size();
    auto move = false;
    for (const auto* entry = commands; entry != commandsEnd; ++entry)
    {
        const auto& command = *entry;
        if (command.operation < 0x20 || command.operation > 0x26)
        {
            if (command.operation == 0xC1 && checkConstraints(plan, command, particles, size, first)) continue;
            return false;
        }
        const auto* in = plan.column(plan.inputs[command.firstInput]) + first;
        auto bad = 0u;
        switch (command.operation)
        {
        case 0x23:
            for (auto p = std::size_t{}; p < size; ++p) bad |= (in[p] < 0 || in[stride + p] < 0) ? 1u : 0u;
            break;
        case 0x24: for (auto p = std::size_t{}; p < size; ++p) bad |= in[p] < 0 ? 1u : 0u; break;
        case 0x25: move = true; break;
        case 0x26:
            for (auto p = std::size_t{}; p < size; ++p)
            {
                auto bits = std::uint32_t{};
                std::memcpy(&bits, in + p, sizeof(bits));
                bad |= ((bits & 0x7f800000u) == 0x7f800000u || in[p] < 0) ? 1u : 0u;
            }
            break;
        default: break;
        }
        if (bad != 0) return false;
    }
    std::vector<float>* written[13] = {&data.position[0], &data.position[1], &data.position[2], &data.velocity[0],
        &data.velocity[1], &data.velocity[2], &data.color[0], &data.color[1], &data.color[2], &data.color[3],
        &data.size[0], &data.size[1], &data.life};
    // What the writes overwrite, kept while Move may still fail so the per-particle replay starts from the same state.
    float snapshot[13 * kLbLanes];
    double ageSnapshot[kLbLanes];
    if (move)
    {
        for (auto word = 0u; word < 13; ++word)
            for (auto p = std::size_t{}; p < size; ++p) snapshot[word * kLbLanes + p] = (*written[word])[particles[p]];
        for (auto p = std::size_t{}; p < size; ++p) ageSnapshot[p] = data.age[particles[p]];
    }
    const auto dt = static_cast<float>(stepDelta);
    auto bad = 0u;
    for (const auto* entry = commands; entry != commandsEnd; ++entry)
    {
        const auto& command = *entry;
        const auto* in = plan.column(plan.inputs[command.firstInput]) + first;
        const auto write = [&](auto& columns, unsigned words) noexcept {
            for (auto word = 0u; word < words; ++word)
            {
                auto* column = columns[word].data();
                for (auto p = std::size_t{}; p < size; ++p) column[particles[p]] = in[word * stride + p];
            }
        };
        switch (command.operation)
        {
        case 0x20: write(data.position, 3); break;
        case 0x21: write(data.velocity, 3); break;
        case 0x22: write(data.color, 4); break;
        case 0x23: write(data.size, 2); break;
        case 0x24: for (auto p = std::size_t{}; p < size; ++p) data.life[particles[p]] = in[p]; break;
        case 0x25:
            // moveParticle, lane by lane over the block.
            for (auto word = 0u; word < 3; ++word)
            {
                auto* velocity = data.velocity[word].data();
                auto* position = data.position[word].data();
                for (auto p = std::size_t{}; p < size; ++p)
                {
                    const auto slot = particles[p];
                    const auto v = velocity[slot] + in[word * stride + p] * dt;
                    const auto x = position[slot] + v * dt;
                    velocity[slot] = v;
                    position[slot] = x;
                    auto vBits = std::uint32_t{}, xBits = std::uint32_t{};
                    std::memcpy(&vBits, &v, sizeof(vBits));
                    std::memcpy(&xBits, &x, sizeof(xBits));
                    bad |= ((vBits & 0x7f800000u) == 0x7f800000u || (xBits & 0x7f800000u) == 0x7f800000u) ? 1u : 0u;
                }
            }
            break;
        case 0x26: for (auto p = std::size_t{}; p < size; ++p) data.age[particles[p]] = in[p]; break;
        case 0xC1: static_cast<void>(readConstraint(plan, command, particles[size - 1], first + size - 1, blockEvents)); break;
        default: break;
        }
    }
    if (bad != 0)
    {
        for (auto word = 0u; word < 13; ++word)
            for (auto p = std::size_t{}; p < size; ++p) (*written[word])[particles[p]] = snapshot[word * kLbLanes + p];
        for (auto p = std::size_t{}; p < size; ++p) data.age[particles[p]] = ageSnapshot[p];
        return false;
    }
    if (deaths)
        for (auto p = std::size_t{}; p < size; ++p)
        {
            const auto slot = particles[p];
            if (data.age[slot] >= data.life[slot])
            {
                data.active[slot] = false;
                deaths->push_back(slot);
            }
        }
    return true;
}

// #151: whether particle p did not send the Signal this command answers.
inline auto masked(const ParticleBatchPlan& plan, const BatchCommand& command, std::size_t p) noexcept -> bool
{
    return command.mask != kLbNoMask && plan.column(command.mask)[p] == 0;
}

// What a plan with Compare nodes or gates does before a block's commands. Returns the first command left to run for the
// block.
auto System::runCompareCommands(ParticleBatchPlan& plan, const std::uint32_t* particles, std::size_t first,
    std::size_t size, BatchEvents* blockEvents) noexcept -> std::size_t
{
    // #151: the block's values hold, so its Compare nodes now remember this step's condition (the interpreter commits
    // it here too).
    for (auto index = std::size_t{}; index < plan.conditionColumns.size(); ++index)
    {
        auto* last = particleData.conditions[index].data();
        const auto* now = plan.column(plan.conditionColumns[index]) + first;
        for (auto p = std::size_t{}; p < size; ++p) last[particles[first + p]] = now[p] != 0 ? 1 : 0;
    }
    storeGates(plan, particleData, particles, first, size);
    auto sends = false;
    for (const auto mask : plan.masks)
    {
        const auto* sent = plan.column(mask) + first;
        auto any = 0u;
        for (auto p = std::size_t{}; p < size; ++p) any |= sent[p] != 0 ? 1u : 0u;
        sends |= any != 0;
    }
    if (!sends) return plan.generated;
    // The Compare nodes' commands before the entry's. For the whole block at once when none of them can fail; else
    // particle by particle below, so that the first error is the interpreter's.
    auto ahead = plan.generatedFirst;
    for (auto index = std::size_t{}; index < plan.generated && ahead; ++index)
    {
        const auto& command = plan.commands[index];
        if (command.operation != 0x23 && command.operation != 0x24 && command.operation != 0x26) continue;
        for (auto word = 0u; word < (command.operation == 0x23 ? 2u : 1u); ++word)
        {
            const auto* in = plan.column(plan.inputs[command.firstInput] + word);
            for (auto p = first; p < first + size; ++p) ahead &= masked(plan, command, p) || (std::isfinite(in[p]) && in[p] >= 0);
        }
    }
    if (!ahead) return 0;
    for (auto p = first; p < first + size; ++p)
        for (auto index = std::size_t{}; index < plan.generated; ++index)
            if (!masked(plan, plan.commands[index], p))
                static_cast<void>(runBatchCommand(plan, plan.commands[index], particles[p], p, blockEvents));
    return plan.generated;
}

// The commands of particles[first, first + size) (at most one 32-particle block), whose values are in the plan's
// columns at the same lanes.
auto System::runBatchCommands(ParticleBatchPlan& plan, const std::uint32_t* particles, std::size_t first,
    std::size_t size, std::vector<std::uint32_t>* deaths, BatchEvents* blockEvents) noexcept -> Result
{
    const auto begin = plan.masks.empty() && plan.gates.empty() ? std::size_t{}
        : runCompareCommands(plan, particles, first, size, blockEvents);
    if (begin == plan.generated && !plan.entryMasked &&
        runColumnCommands(plan, particles + first, size, first, deaths, blockEvents)) return Result::Ok;
    for (auto p = first; p < first + size; ++p)
    {
        const auto slot = particles[p];
        for (auto index = begin; index < plan.commands.size(); ++index)
        {
            const auto& command = plan.commands[index];
            if (masked(plan, command, p)) continue;
            const auto result = runBatchCommand(plan, command, slot, p, blockEvents);
            if (result != Result::Ok) return result;
        }
        // Update retires the particle now; its death is recorded by the caller in slot order (#151).
        if (deaths && particleData.age[slot] >= particleData.life[slot])
        {
            particleData.active[slot] = false;
            deaths->push_back(slot);
        }
    }
    return Result::Ok;
}

auto System::evaluateBatch(ParticleBatchPlan& plan, const std::uint32_t* particles, std::size_t size, double time,
    const HostQualitySnapshot& quality, bool* commandsStarted, std::vector<std::uint32_t>* deaths,
    std::size_t* failedAt, BatchEvents* blockEvents) noexcept -> Result
{
    if (failedAt) *failedAt = 0;
    if (plan.uniformStatus != Result::Ok) return plan.uniformStatus;
    auto valuesPhase = phase_timers::Scope{phase_timers::Phase::BatchValues};
    auto status = runBatchValues(plan, particles, size, time, quality);
    valuesPhase.stop();
    if (status != Result::Ok)
    {
        if (size <= kLbBatchLanes) return status;
        // #270 D: a chunk wider than one block failed. Values are pure, so run it again block by block, values then
        // commands, as 32-particle blocks always ran: the first failing block and everything before it end up as
        // they would have. `failedAt` tells the caller where that block starts.
        for (auto first = std::size_t{}; first < size; first += kLbBatchLanes)
        {
            const auto count = std::min<std::size_t>(kLbBatchLanes, size - first);
            if (commandsStarted) *commandsStarted = false;
            status = runBatchValues(plan, particles + first, count, time, quality);
            if (status == Result::Ok)
            {
                if (commandsStarted) *commandsStarted = true;
                status = runBatchCommands(plan, particles + first, 0, count, deaths, blockEvents);
            }
            if (status != Result::Ok)
            {
                if (failedAt) *failedAt = first;
                return status;
            }
        }
        return Result::Ok;
    }
    phase_timers::Scope commandsPhase{phase_timers::Phase::BatchCommands};
    // All values are sampled before Signals, as in the interpreter. The Update caller requests ordered retirement as
    // well as the marker that distinguishes pure failures from already committed commands.
    if (commandsStarted) *commandsStarted = true;
    for (auto first = std::size_t{}; first < size; first += kLbBatchLanes)
    {
        status = runBatchCommands(plan, particles, first, std::min<std::size_t>(kLbBatchLanes, size - first), deaths, blockEvents);
        if (status != Result::Ok)
        {
            if (failedAt) *failedAt = first;
            return status;
        }
    }
    return Result::Ok;
}
} // namespace liberafx::cpu_particle_detail
