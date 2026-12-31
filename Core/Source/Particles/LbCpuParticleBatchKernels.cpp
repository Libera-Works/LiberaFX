// CPU particle batch kernels (#144 stage 4). Each step runs over a block of particles, one column per value word.
// Every kernel computes what the interpreter computes (LbVfxInstanceEvaluation.cpp, CustomNodeCalls.inl and the
// particle callbacks in LbCpuParticleNodes.cpp) with the same float operations in the same order: kernels vectorise
// across particles only, so batch and interpreter results are bit-identical. Table operations without a column
// kernel gather each particle's words and call the same reference function as the interpreter.
#include "../Math/LbFloatPolicy.h"
#include "../Host/LbPhaseTimers.h"
#include "LbCpuParticlesInternal.h"
#include "../Vm/LbVfxRuntimeValueInternal.h"
#include "../Math/LbCurveLut.h"
#include "../Vm/LbVmFormulas.generated.h"
#include "../Vm/LbValueRules.h"
#include "../Vm/LbVmReference.h"
#include "LbCpuParticleBatchKernels.h"

namespace liberafx::cpu_particle_batch_kernels_detail {
using namespace vfx_runtime_detail;
using cpu_particle_detail::BatchWork;
using cpu_particle_detail::BatchStep;
using cpu_particle_detail::BatchGate;
using cpu_particle_detail::kLbNoMask;
using cpu_particle_detail::ParticleStorage;
using vm::LbVmOp;

// The interpreter's arithmetic<op, width, bWidth>: divisors are checked first, then every result must be finite.
template <typename Formula, unsigned width, unsigned bWidth>
auto arithmetic(float* out, const float* a, const float* b, std::size_t size, std::size_t stride) noexcept -> Result
{
    if constexpr (Formula::kLimited)
    {
        for (auto word = 0u; word < bWidth; ++word)
            for (auto p = std::size_t{}; p < size; ++p)
                if (!Formula::allowed(0.0f, b[word * stride + p])) return Formula::kError;
    }
    for (auto word = 0u; word < width; ++word)
    {
        float* __restrict o = out + word * stride;
        const float* __restrict x = a + word * stride;
        const float* __restrict y = b + (bWidth == 1 ? 0u : word) * stride;
        for (auto p = std::size_t{}; p < size; ++p) o[p] = Formula::value(x[p], y[p]);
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

// #359 Select: number, limit, below, reached.
auto select(float* out, const float* const* in, unsigned words, std::size_t size, std::size_t stride) noexcept -> Result
{
    const auto* number = in[0];
    const auto* limit = in[1];
    for (auto word = 0u; word < words; ++word)
    {
        float* __restrict o = out + word * stride;
        const float* below = in[2] + word * stride;
        const float* reached = in[3] + word * stride;
        for (auto p = std::size_t{}; p < size; ++p) o[p] = number[p] < limit[p] ? below[p] : reached[p];
    }
    return finiteWords(out, words, size, stride) ? Result::Ok : Result::NonFinite;
}

auto tableColumns(BatchWork& work, const BatchStep& step, std::size_t size) noexcept -> Result
{
    const auto& plan = *work.plan;
    const auto op = static_cast<LbVmOp>(step.op);
    if (step.op == 0 || step.op >= vm::kLbVmOpCount) return Result::UnsupportedBinary;
    const std::size_t stride = work.width;
    auto* out = work.column(step.output);
    const float* in[vm::kLbVmMaxInputs]{};
    for (auto input = 0u; input < step.inputCount && input < vm::kLbVmMaxInputs; ++input)
        in[input] = work.column(plan.inputs[step.firstInput + input]);
    switch (op)
    {
    case LbVmOp::AddF1: return arithmetic<vm_formula::Add, 1, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::AddF2: return arithmetic<vm_formula::Add, 2, 2>(out, in[0], in[1], size, stride);
    case LbVmOp::AddF3: return arithmetic<vm_formula::Add, 3, 3>(out, in[0], in[1], size, stride);
    case LbVmOp::AddF4: return arithmetic<vm_formula::Add, 4, 4>(out, in[0], in[1], size, stride);
    case LbVmOp::SubtractF1: return arithmetic<vm_formula::Sub, 1, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::SubtractF2: return arithmetic<vm_formula::Sub, 2, 2>(out, in[0], in[1], size, stride);
    case LbVmOp::SubtractF3: return arithmetic<vm_formula::Sub, 3, 3>(out, in[0], in[1], size, stride);
    case LbVmOp::SubtractF4: return arithmetic<vm_formula::Sub, 4, 4>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF1: return arithmetic<vm_formula::Mul, 1, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF2: return arithmetic<vm_formula::Mul, 2, 2>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF3: return arithmetic<vm_formula::Mul, 3, 3>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF4: return arithmetic<vm_formula::Mul, 4, 4>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF2F1: return arithmetic<vm_formula::Mul, 2, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF3F1: return arithmetic<vm_formula::Mul, 3, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::MultiplyF4F1: return arithmetic<vm_formula::Mul, 4, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF1: return arithmetic<vm_formula::Div, 1, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF2: return arithmetic<vm_formula::Div, 2, 2>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF3: return arithmetic<vm_formula::Div, 3, 3>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF4: return arithmetic<vm_formula::Div, 4, 4>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF2F1: return arithmetic<vm_formula::Div, 2, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF3F1: return arithmetic<vm_formula::Div, 3, 1>(out, in[0], in[1], size, stride);
    case LbVmOp::DivideF4F1: return arithmetic<vm_formula::Div, 4, 1>(out, in[0], in[1], size, stride);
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
    case LbVmOp::SelectF1:
    case LbVmOp::SelectF2:
    case LbVmOp::SelectF3:
    case LbVmOp::SelectF4:
    case LbVmOp::SelectM33:
    case LbVmOp::SelectM34:
    case LbVmOp::SelectM44: return select(out, in, vm::kLbVmOperations[step.op].resultWords, size, stride);
    default:
    {
        // #270: every other op through its compile-time column kernel (the same results as reference(), lane by lane).
        switch (vm::columnKernel(op)(out, in, size, stride))
        {
        case vm::LbColumnStatus::Ok: return Result::Ok;
        case vm::LbColumnStatus::NonFinite: return Result::NonFinite;
        default: return Result::InvalidArgument; // a channel of a Mask
        }
    }
    }
}

// Instance::readsFinite for a block.
auto readsFinite(const BatchWork& work, const BatchStep& step, std::size_t size) noexcept -> bool
{
    const auto& plan = *work.plan;
    if (step.inputsFinite && !work.wrongValues) return true;
    const auto count = step.kind == cpu_particle_detail::BatchStepKind::Table ? checkedInputs(step.op, step.inputCount) : std::uint32_t{step.inputCount};
    for (auto input = 0u; input < count; ++input)
    {
        const auto type = plan.inputTypes[step.firstInput + input];
        if (type != kLbTypeInt32 && !finiteWords(work.column(plan.inputs[step.firstInput + input]), vmTypeWords(type), size, work.width)) return false;
    }
    return true;
}

auto table(BatchWork& work, const BatchStep& step, std::size_t size) noexcept -> Result
{
    const auto status = tableColumns(work, step, size);
    if (status == Result::Ok || value_rules::noteOf(status) == nullptr) return status;
    // #581: particle by particle, by the rules for wrong values. The good ones get what they had.
    const auto& plan = *work.plan;
    const auto& info = vm::kLbVmOperations[step.op];
    float gathered[vm::kLbVmMaxInputs][16];
    const float* in[vm::kLbVmMaxInputs]{};
    float result[32];
    for (auto p = std::size_t{}; p < size; ++p)
    {
        for (auto input = 0u; input < info.inputCount; ++input)
        {
            const auto words = vmTypeWords(static_cast<std::uint8_t>(info.inputs[input]));
            for (auto word = 0u; word < words; ++word) gathered[input][word] = work.column(plan.inputs[step.firstInput + input] + word)[p];
            in[input] = gathered[input];
        }
        value_rules::evaluate(static_cast<LbVmOp>(step.op), in, result);
        for (auto word = 0u; word < info.resultWords; ++word) work.column(step.output + word)[p] = result[word];
    }
    return status;
}

// #151 a Compare node: the condition as 1 or 0 and, when its Signal goes somewhere, the particles that send it (a rising
// edge needs the last condition, which the block's commands write back).
template <typename Condition>
void compareColumns(float* out, const float* a, const float* b, std::size_t size, Condition condition) noexcept
{
    for (auto p = std::size_t{}; p < size; ++p) out[p] = condition(a[p], b[p]) ? 1.0f : 0.0f;
}

void compare(BatchWork& work, const BatchStep& step, const ParticleStorage& data, const std::uint32_t* particles,
    std::size_t size) noexcept
{
    const auto& plan = *work.plan;
    auto* out = work.column(step.output);
    const auto* a = work.column(plan.inputs[step.firstInput]);
    const auto* b = work.column(plan.inputs[step.firstInput + 1]);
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
    auto* mask = work.column(step.aux);
    if (step.auxCount == 0)
    {
        std::copy_n(out, size, mask);
        return;
    }
    const auto* previous = data.conditions[step.auxCount - 1].data();
    for (auto p = std::size_t{}; p < size; ++p) mask[p] = previous[particles[p]] != 0 ? 0.0f : out[p];
}

// #151: a node of Previous Value (sampleTemporal in LbTemporalNodes.h).
auto temporal(BatchWork& work, const BatchStep& step, const ParticleStorage& data, const std::uint32_t* particles,
    std::size_t size) noexcept -> Result
{
    const auto& node = work.plan->extra().temporals[step.aux];
    const auto width = std::uint32_t{node.settings.width};
    if (width != 0 && (!step.inputsFinite || work.wrongValues) && !finiteWords(work.column(node.input), width, size, work.width)) return Result::NonFinite;
    const auto* evaluated = node.state == kLbNoMask ? nullptr : data.logical[node.state].data();
    if (width == 0)
        for (auto p = std::size_t{}; p < size; ++p) work.column(step.output)[p] = evaluated && evaluated[particles[p]] != 0 ? 1.0f : 0.0f;
    for (auto word = 0u; word < width; ++word)
    {
        auto* out = work.column(step.output + word);
        const auto* in = work.column(node.input + word);
        if (node.settings.snapshot || !evaluated)
        {
            std::copy_n(in, size, out);
            continue;
        }
        const auto* before = data.logical[node.state + 1 + word].data();
        for (auto p = std::size_t{}; p < size; ++p)
            out[p] = evaluated[particles[p]] != 0 ? static_cast<float>(before[particles[p]]) : in[p];
    }
    return Result::Ok;
}

// #151: a gate's number and working columns at the start of the step.
void startGate(BatchWork& work, const BatchGate& gate, const ParticleStorage& data, const std::uint32_t* particles,
    std::size_t size) noexcept
{
    auto* number = work.column(gate.number);
    auto* first = work.column(gate.working);
    std::fill_n(number, size, 0.0f);
    std::fill_n(first, size, 0.0f);
    std::fill_n(work.column(gate.working + 1), size, 0.0f);
    if (gate.state == kLbNoMask) return;
    const auto* stored = data.logical[gate.state].data();
    if (gate.settings.kind != GateKind::And)
        for (auto p = std::size_t{}; p < size; ++p) number[p] = static_cast<float>(stored[particles[p]]);
    if (gate.settings.kind != GateKind::Counter)
        for (auto p = std::size_t{}; p < size; ++p) first[p] = static_cast<float>(stored[particles[p]]);
}

// #151: one Signal at a gate: the node's onSignal (LbLogicalNodes.cpp) for every particle it reaches.
auto signalGate(BatchWork& work, const BatchStep& step, const ParticleStorage& data, const std::uint32_t* particles,
    std::size_t size, const HostQualitySnapshot& quality) noexcept -> Result
{
    const auto& plan = *work.plan;
    const auto& arrival = plan.gateSignals[step.aux];
    const auto& gate = plan.gates[arrival.gate];
    const auto* sent = arrival.sent == kLbNoMask ? nullptr : work.column(arrival.sent);
    auto* number = work.column(step.output);
    auto* first = work.column(gate.working);
    auto* second = work.column(gate.working + 1);
    auto* emitted = gate.settings.branches != 0 ? work.column(arrival.masks) : nullptr;
    std::copy_n(work.column(arrival.before), size, number);
    for (auto branch = 0u; branch < gate.settings.branches; ++branch) std::fill_n(work.column(arrival.masks + branch), size, 0.0f);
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
        each([&](std::size_t p) noexcept {
            const auto count = (stored == nullptr || first[p] != 0 ? 0.0 : stored[particles[p]]) + static_cast<double>(second[p]);
            // The largest number that can be counted stays (#581).
            const auto more = count < kLbGateCounterLimit ? 1.0f : 0.0f;
            second[p] += more;
            number[p] = static_cast<float>(count + more);
        });
        break;
    }
    case GateKind::Quality:
    {
        if (sent != nullptr && std::all_of(sent, sent + size, [](float value) { return value == 0; })) break;
        auto passes = false;
        const auto status = compareHostQuality(quality, static_cast<QualityComparison>(gate.settings.comparison),
            static_cast<HostQualityTier>(gate.settings.tier), passes);
        if (status != Result::Ok) return status;
        auto* taken = work.column(arrival.masks + (passes ? 0u : 1u));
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
void storeGates(const BatchWork& work, ParticleStorage& data, const std::uint32_t* particles, std::size_t firstLane,
    std::size_t size) noexcept
{
    const auto& plan = *work.plan;
    for (const auto& gate : plan.gates)
    {
        if (gate.state == kLbNoMask) continue;
        auto* stored = data.logical[gate.state].data();
        const auto* first = work.column(gate.working) + firstLane;
        const auto* second = work.column(gate.working + 1) + firstLane;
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

auto System::callBatchStep(BatchWork& work, const BatchStep& step, const std::uint32_t* particles,
    std::size_t size, double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    const auto& plan = *work.plan;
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
    invocation.time = ownerPhase.time;
    invocation.effectTime = time;
    invocation.realInstanceAge = ownerRealAge;
    invocation.frameDelta = frameDelta;
    invocation.hasTimeContext = true;
    invocation.realEffectTime = realTime;
    invocation.realFrameDelta = realDelta;
    invocation.quality = &quality;
    invocation.inputsFinite = step.inputsFinite && !work.wrongValues;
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
                inputColumns[inputCount++] = work.column(plan.inputs[step.firstInput + input] + word);
        for (auto output = 0u; output < descriptor->outputCount; ++output)
            for (auto word = 0u; word < outputSlots[output].words; ++word)
                outputColumns[outputCount++] = work.column(step.output + outputSlots[output].offset + word);
        setCurrent(particles[0]);
        const auto status = descriptor->functionBatch(invocation, size, inputColumns, outputColumns);
        if (status == Result::ValueReplaced) tellWrong(work, step, invocation.note);
        if (status == Result::Ok || status == Result::ValueReplaced)
        {
            // The columns were just collected: check them directly.
            auto finite = true;
            for (auto output = 0u, column = 0u; output < descriptor->outputCount; ++output)
                for (auto word = 0u; word < outputSlots[output].words; ++word, ++column)
                    if (outputSlots[output].type != kLbTypeInt32) finite &= finiteWords(outputColumns[column], 1, size);
            if (!finite) replaced(work, step, Result::NonFinite, size);
            return Result::Ok;
        }
        if (value_rules::noteOf(status) == nullptr) return status;
        invocation.note = nullptr; // #581: one of the particles has a wrong value; particle by particle below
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
            const auto* column = work.column(plan.inputs[step.firstInput + input]);
            for (auto word = 0u; word < inputSlots[input].words; ++word, ++gathered)
            {
                gatherFrom[gathered] = column + std::size_t{word} * work.width;
                gatherTo[gathered] = inputSlots[input].offset + word;
            }
        }
        std::uint32_t checked[kLbCustomMaxOutputs * 16];
        auto checks = 0u;
        for (auto output = 0u; output < descriptor->outputCount; ++output)
            if (outputSlots[output].type != kLbTypeInt32)
                for (auto w = 0u; w < outputSlots[output].words; ++w) checked[checks++] = outputSlots[output].offset + w;
        float* outputColumns[kLbCustomMaxOutputs * 16];
        for (auto word = 0u; word < outputWords; ++word) outputColumns[word] = work.column(step.output + word);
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
            invocation.evaluationTime = particleData.age[slot];
#if defined(LIBERAFX_PHASE_TIMERS)
            const auto t1 = phase_timers::cycleCounter();
#endif
            const auto status = call(slot);
#if defined(LIBERAFX_PHASE_TIMERS)
            const auto t2 = phase_timers::cycleCounter();
#endif
            if (status != Result::Ok)
            {
                // #581: a node that does not know what to do with a value gives 0.
                const auto* note = status == Result::ValueReplaced ? invocation.note : value_rules::noteOf(status);
                if (status != Result::ValueReplaced)
                {
                    if (note == nullptr) return status;
                    std::fill_n(outputs, outputWords, 0.0f);
                    if (!readsFinite(work, step, size)) note = nullptr;
                }
                tellWrong(work, step, note);
                invocation.note = nullptr;
            }
            // Bit tests rather than std::isfinite: some MSVC toolsets call out per element (#151).
            auto bad = 0u;
            for (auto word = 0u; word < checks; ++word)
            {
                auto bits = std::uint32_t{};
                std::memcpy(&bits, outputs + checked[word], sizeof(bits));
                bad |= (bits & 0x7f800000u) == 0x7f800000u ? 1u : 0u;
            }
            if (bad != 0) replaced(work, step, Result::NonFinite, size); // #581: it stays, as on the GPU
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
    const auto* callback = descriptor->function == System::invoke ? static_cast<const Callback*>(descriptor->context) : nullptr;
    if (callback != nullptr)
        if (const auto operation = particleOperation(callback->operation))
            return runBlock([&](std::uint32_t slot) noexcept { return operation(*this, *callback, slot, invocation); });
    return runBlock([&](std::uint32_t) noexcept { return descriptor->function(invocation); });
}

auto System::runBatchValues(BatchWork& work, const std::uint32_t* particles, std::size_t size, double time,
    const HostQualitySnapshot& quality) noexcept -> Result
{
    const auto& plan = *work.plan;
    const auto shared = plan.constantSteps + plan.frameSteps;
    // #437: births along the way have an Emitter Matrix each, so nothing is shared (a constant that only a shared step reads is in
    // the first row alone).
    if (shared != 0 && plan.spawnStage && birthSpread && birthSpread->places())
    {
        const auto status = runBatchSteps(work, 0, plan.values.size(), particles, size, time, quality);
        return status == Result::Ok && work.selectWrong && lookAtSelects(work, size) ? Result::NonFinite : status;
    }
    if (shared != 0)
    {
        // #270: what every particle shares, once (see ParticleBatchPlan::constantSteps). An error there fails the block,
        // as every particle would; the interpreter then reports it in order.
        const auto fill = [&](std::size_t first, std::size_t last, std::size_t firstColumn, std::size_t lastColumn,
                              std::size_t& filled) noexcept {
            if (first == last || filled >= size) return Result::Ok;
            if (filled == 0)
                if (const auto status = runBatchSteps(work, first, last, particles, 1, time, quality); status != Result::Ok) return status;
            for (auto index = firstColumn; index < lastColumn; ++index)
            {
                auto* column = work.column(plan.sharedColumns[index]);
                std::fill_n(column, size, column[0]);
            }
            filled = size;
            return Result::Ok;
        };
        auto status = fill(0, plan.constantSteps, 0, plan.constantColumns, work.constantsFilled);
        if (status == Result::Ok)
            status = fill(plan.constantSteps, shared, plan.constantColumns, plan.sharedColumns.size(), work.frameFilled);
        if (status != Result::Ok) return status;
    }
    const auto status = runBatchSteps(work, shared, plan.values.size(), particles, size, time, quality);
    return status == Result::Ok && work.selectWrong && lookAtSelects(work, size) ? Result::NonFinite : status;
}

// #581: tells what a node did with a value. One that only Selects read (#359) is told when a Select chose it, which the
// interpreter knows: see lookAtSelects.
void System::tellWrong(BatchWork& work, const BatchStep& step, const ValueNoteText* note) const noexcept
{
    if (note == nullptr) return;
    if (step.forSelect) work.selectWrong = true;
    else told(*work.plan, step.node, Result::ValueReplaced, note);
}

// #581: a step whose columns hold what the rules for wrong values give (LbValueRules.h). False for any other error.
auto System::replaced(BatchWork& work, const BatchStep& step, Result error, std::size_t size) const noexcept -> bool
{
    const auto* note = value_rules::noteOf(error);
    if (note == nullptr) return false;
    const auto began = step.forSelect || error == Result::DivideByZero || readsFinite(work, step, size);
    work.wrongValues = true;
    if (began) tellWrong(work, step, note);
    return true;
}

// #581: whether the interpreter runs this block, to find the wrong values that a Select chose. At the 1st, 2nd, 4th, 8th ... block
// with one only, because a graph may divide by 0 for every particle where no Select looks. A chunk wider than a block comes again
// block by block (evaluateBatch).
auto System::lookAtSelects(BatchWork& work, std::size_t size) const noexcept -> bool
{
    work.selectWrong = false;
    if (!work.selectLook)
    {
        ++work.selectLooks;
        work.selectLook = (work.selectLooks & (work.selectLooks - 1)) == 0;
    }
    const auto look = work.selectLook;
    if (size <= kLbBatchLanes) work.selectLook = false;
    return look;
}

auto System::runBatchSteps(BatchWork& work, std::size_t firstStep, std::size_t lastStep,
    const std::uint32_t* particles, std::size_t size, double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    const auto& plan = *work.plan;
    auto& data = particleData;
    for (auto index = firstStep; index < lastStep; ++index)
    {
        const auto& step = plan.values[index];
        auto* out = work.column(step.output);
        auto status = Result::Ok;
#if defined(LIBERAFX_PHASE_TIMERS)
        const auto stepStart = phase_timers::cycleCounter();
#endif
        switch (step.kind)
        {
        case BatchStepKind::Table:
            status = table(work, step, size);
            if (status != Result::Ok && replaced(work, step, status, size)) status = Result::Ok;
            break;
        case BatchStepKind::Time:
            std::fill_n(out, size, static_cast<float>(ownerPhase.time));
            break;
        case BatchStepKind::Temporal: status = temporal(work, step, data, particles, size); break;
        case BatchStepKind::BranchClock:
            for (auto p = std::size_t{}; p < size; ++p)
                out[p] = data.clocks.empty() || plan.spawnStage ? 0.0f
                    : static_cast<float>(branchClock(data.clocks[step.aux][particles[p]], true));
            break;
        case BatchStepKind::OwnerPhase:
            if (ownerPhase.seconds < 0) status = Result::InvalidArgument;
            else std::fill_n(out, size, step.op == 0 ? intToWord(ownerPhase.phase) : static_cast<float>(ownerPhase.seconds));
            break;
        case BatchStepKind::Curve:
        {
            const auto* source = step.inputCount != 0 ? work.column(plan.inputs[step.firstInput]) : nullptr;
            if (step.table != kLbNoCurveLut)
            {
                // #270: a baked table, the same float lookup as the interpreter.
                const auto lut = readCurveLut(plan.curveLuts, step.table);
                for (auto p = std::size_t{}; p < size; ++p)
                {
                    // An endless time is the end and no number the start, by the lookup's own comparisons (#581).
                    const auto sampleTime = source ? static_cast<double>(source[p]) : ownerPhase.time;
                    out[p] = curveLutLookup(lut, static_cast<float>(sampleTime));
                }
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
                    const auto sampleTime = value_rules::curveTime(source ? static_cast<double>(source[p]) : ownerPhase.time);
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
                const auto sampleTime = value_rules::curveTime(source ? static_cast<double>(source[p]) : ownerPhase.time);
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
                    for (auto p = std::size_t{}; p < size; ++p) out[word * work.width + p] = columns[word][particles[p]];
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
            case 0x18:
                if (updatesSpreadBirths()) for (auto p = std::size_t{}; p < size; ++p) out[p] = static_cast<float>(deltaOf(particles[p]));
                else std::fill_n(out, size, static_cast<float>(stepDelta));
                break;
            case 0x19: // #500: one column, whichever of the attribute's numbers it is
            {
                const auto* own = data.custom[step.aux].data();
                for (auto p = std::size_t{}; p < size; ++p) out[p] = own[particles[p]];
                break;
            }
            default: return Result::InvalidArgument;
            }
            const auto count = step.op <= 0x11 ? 3u : step.op == 0x12 ? 4u : step.op == 0x13 ? 2u : 1u;
            if (!finiteWords(out, count, size, work.width)) return Result::NonFinite;
            break;
        }
        case BatchStepKind::Compare: compare(work, step, data, particles, size); break;
        case BatchStepKind::Gate: startGate(work, plan.gates[step.aux], data, particles, size); break;
        case BatchStepKind::GateSignal: status = signalGate(work, step, data, particles, size, quality); break;
        case BatchStepKind::Call:
        case BatchStepKind::CallBatch: status = callBatchStep(work, step, particles, size, time, quality); break;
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
} // namespace liberafx::cpu_particle_detail
