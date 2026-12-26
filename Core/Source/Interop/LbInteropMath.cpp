// Curve sampling and the weighted expansion must keep their bits on every compiler (#291): rule 1 of #144.
#include "../Math/LbFloatPolicy.h"
#include "LbInteropInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Math/LbMathDeterminism.h"
#include "../Vm/LbVmReference.h"
#include "liberafx/engine/Host/LbHostSignalContext.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "../Math/LbRandomMath.h"

#include <array>
#include <cstring>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_math_determinism_check(LiberaMathDeterminismReport* report)
{
    if (!report) return LIBERA_INVALID_ARGUMENT;
    const auto result = liberafx::math::checkMathDeterminism();
    report->functions = result.functions;
    report->operations = result.operations;
    report->expectedFunctions = result.expectedFunctions;
    report->expectedOperations = result.expectedOperations;
    report->contractionOff = result.contractionOff ? 1u : 0u;
    report->matches = result.matches ? 1u : 0u;
    return LIBERA_OK;
}

LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_vm_operation_count(void)
{
    return liberafx::vm::kLbVmOpCount;
}

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vm_operation_info(uint16_t op, LiberaVmOperationInfo* info)
{
    if (!info || op == 0 || op >= liberafx::vm::kLbVmOpCount) return LIBERA_INVALID_ARGUMENT;
    const auto& source = liberafx::vm::kLbVmOperations[op];
    *info = LiberaVmOperationInfo{};
    info->id = source.id;
    info->operation = source.operation;
    info->inputCount = source.inputCount;
    info->outputCount = source.outputCount;
    info->inputWords = source.inputWords;
    info->resultWords = source.resultWords;
    for (auto index = 0u; index < liberafx::vm::kLbVmMaxInputs; ++index)
        info->inputTypes[index] = static_cast<uint8_t>(source.inputs[index]);
    for (auto index = 0u; index < liberafx::vm::kLbVmMaxOutputs; ++index)
    {
        info->outputTypes[index] = static_cast<uint8_t>(source.outputs[index]);
        info->outputOffsets[index] = source.outputOffsets[index];
    }
    info->batch = source.batch ? 1u : 0u;
    return LIBERA_OK;
}

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vm_evaluate(uint16_t op, const float* inputs,
    uint32_t inputWords, float* result, uint32_t resultWords, uint32_t lanes, uint32_t* failedLane)
{
    using namespace liberafx::vm;
    if (op == 0 || op >= kLbVmOpCount || !result || (!inputs && inputWords != 0)) return LIBERA_INVALID_ARGUMENT;
    const auto& info = kLbVmOperations[op];
    if (inputWords != info.inputWords || resultWords != info.resultWords) return LIBERA_INVALID_ARGUMENT;
    auto status = LIBERA_OK;
    for (auto lane = 0u; lane < lanes; ++lane)
    {
        const float* operands[kLbVmMaxInputs]{};
        auto cursor = inputs + std::size_t{lane} * inputWords;
        for (auto index = 0u; index < info.inputCount; ++index)
        {
            operands[index] = cursor;
            cursor += kLbVmTypeWords[static_cast<std::size_t>(info.inputs[index])];
        }
        if (!evaluateReference(static_cast<LbVmOp>(op), operands, result + std::size_t{lane} * resultWords) &&
            status == LIBERA_OK)
        {
            status = LIBERA_ARITHMETIC_OVERFLOW;
            if (failedLane) *failedLane = lane;
        }
    }
    return status;
}

namespace liberafx::interop_curve_detail
{
constexpr double kLbDefaultTangentWeight = 1.0 / 3.0;

// The authored cubic segment between two keys at t in (0, 1), in double, statement for statement as the editor wrote
// it before #291 (FCurve.EvaluateCubic): Hermite for default weights, else a weighted Bezier solved for x by 8
// guarded Newton steps.
inline auto cubic(const LiberaCurveKey& left, const LiberaCurveKey& right, double span, double t) noexcept -> double
{
    if (std::abs(left.outWeight - kLbDefaultTangentWeight) < 1e-9 && std::abs(right.inWeight - kLbDefaultTangentWeight) < 1e-9)
    {
        return (2 * t * t * t - 3 * t * t + 1) * left.value +
               (t * t * t - 2 * t * t + t) * span * left.outSlope +
               (-2 * t * t * t + 3 * t * t) * right.value +
               (t * t * t - t * t) * span * right.inSlope;
    }
    const auto w0 = std::clamp(left.outWeight, 0.01, 0.99);
    const auto w1 = std::clamp(right.inWeight, 0.01, 0.99);
    const auto x1 = w0;
    const auto x2 = 1.0 - w1;
    auto lo = 0.0;
    auto hi = 1.0;
    auto u = t;
    for (auto iteration = 0; iteration < 8; ++iteration)
    {
        const auto inv = 1.0 - u;
        const auto x = 3 * inv * inv * u * x1 + 3 * inv * u * u * x2 + u * u * u;
        const auto error = x - t;
        if (std::abs(error) < 1e-9) break;
        if (error < 0) lo = u;
        else hi = u;
        const auto dx = 3 * inv * inv * x1 + 6 * inv * u * (x2 - x1) + 3 * u * u * (1.0 - x2);
        const auto next = dx > 1e-9 ? u - error / dx : (lo + hi) * 0.5;
        u = next > lo && next < hi ? next : (lo + hi) * 0.5;
    }
    const auto oneMinusU = 1.0 - u;
    const auto y0 = left.value;
    const auto y1 = left.value + w0 * span * left.outSlope;
    const auto y2 = right.value - w1 * span * right.inSlope;
    const auto y3 = right.value;
    return oneMinusU * oneMinusU * oneMinusU * y0 + 3 * oneMinusU * oneMinusU * u * y1 + 3 * oneMinusU * u * u * y2 +
           u * u * u * y3;
}

inline auto sample(const LiberaCurveKey* keys, std::size_t count, double time) noexcept -> double
{
    if (count == 0) return 0;
    if (time <= keys[0].time) return keys[0].value;
    if (time >= keys[count - 1].time) return keys[count - 1].value;
    auto low = std::size_t{};
    auto high = count - 1;
    while (high - low > 1)
    {
        const auto middle = low + (high - low) / 2;
        if (time <= keys[middle].time) high = middle;
        else low = middle;
    }
    const auto& left = keys[low];
    const auto& right = keys[high];
    const auto span = right.time - left.time;
    const auto t = (time - left.time) / span;
    switch (left.interpolation)
    {
    case 0: return time < right.time ? left.value : right.value;
    case 1: return left.value + (right.value - left.value) * t;
    default: return cubic(left, right, span, t);
    }
}
} // namespace liberafx::interop_curve_detail

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_curve_sample(const LiberaCurveKey* keys, uint32_t keyCount,
    const double* times, double* values, uint32_t count)
{
    if ((keyCount != 0 && !keys) || keyCount > 10000u || (count != 0 && (!times || !values))) return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < keyCount; ++index)
        if (keys[index].interpolation > 2u || !std::isfinite(keys[index].time) || (index > 0 && !(keys[index].time >= keys[index - 1].time)))
            return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < count; ++index)
        values[index] = liberafx::interop_curve_detail::sample(keys, keyCount, times[index]);
    return LIBERA_OK;
}

namespace liberafx::interop_curve_detail
{
constexpr std::uint32_t kLbWeightedSubsegments = 16u;

inline auto weightedSegment(const LiberaCurveKey& left, const LiberaCurveKey& right) noexcept -> bool
{
    return left.interpolation == 2u && (std::abs(left.outWeight - kLbDefaultTangentWeight) > 1e-9 ||
                                        std::abs(right.inWeight - kLbDefaultTangentWeight) > 1e-9);
}

// .NET's Math.Clamp and Math.Max, which pass NaN through (std::clamp and std::max do not).
inline auto clampLikeDotNet(double value, double low, double high) noexcept -> double
{
    return value < low ? low : (value > high ? high : value);
}

inline auto maxLikeDotNet(double a, double b) noexcept -> double
{
    return std::isnan(a) || std::isnan(b) ? std::numeric_limits<double>::quiet_NaN() : (a > b ? a : b);
}
} // namespace liberafx::interop_curve_detail

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_curve_expand_weighted(const LiberaCurveKey* keys,
    uint32_t keyCount, LiberaCurveKey* expanded, uint32_t* sourceKeys, uint32_t capacity, uint32_t* expandedCount)
{
    using namespace liberafx::interop_curve_detail;
    if ((keyCount != 0 && !keys) || keyCount > 10000u || !expandedCount) return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < keyCount; ++index)
        if (keys[index].interpolation > 2u) return LIBERA_INVALID_ARGUMENT;
    auto needed = keyCount;
    for (auto index = 0u; index + 1u < keyCount; ++index)
        if (weightedSegment(keys[index], keys[index + 1u])) needed += kLbWeightedSubsegments - 1u;
    *expandedCount = needed;
    if (needed > capacity) return capacity == 0u && !expanded ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
    if (needed != 0u && (!expanded || !sourceKeys)) return LIBERA_INVALID_ARGUMENT;
    auto written = 0u;
    for (auto index = 0u; index < keyCount; ++index)
    {
        const auto& current = keys[index];
        expanded[written] = current;
        sourceKeys[written++] = index;
        if (index + 1u == keyCount || !weightedSegment(current, keys[index + 1u])) continue;
        // Statement for statement as the editor wrote it before #291 (FCurve.ExpandWeightedCurves), so packages keep
        // their bits: 15 unweighted cubic keys on the weighted Bezier, at even steps of its parameter.
        const auto& next = keys[index + 1u];
        const auto span = next.time - current.time;
        const auto w0 = clampLikeDotNet(current.outWeight, 0.01, 0.99);
        const auto w1 = clampLikeDotNet(next.inWeight, 0.01, 0.99);
        const auto x1 = w0;
        const auto x2 = 1.0 - w1;
        const auto y0 = current.value;
        const auto y1 = current.value + w0 * span * current.outSlope;
        const auto y2 = next.value - w1 * span * next.inSlope;
        const auto y3 = next.value;
        for (auto step = 1u; step < kLbWeightedSubsegments; ++step)
        {
            const auto u = static_cast<double>(step) / static_cast<double>(kLbWeightedSubsegments);
            const auto inv = 1.0 - u;
            const auto x = 3 * inv * inv * u * x1 + 3 * inv * u * u * x2 + u * u * u;
            const auto y = inv * inv * inv * y0 + 3 * inv * inv * u * y1 + 3 * inv * u * u * y2 + u * u * u * y3;
            const auto dx = 3 * inv * inv * x1 + 6 * inv * u * (x2 - x1) + 3 * u * u * (1.0 - x2);
            const auto dy = 3 * inv * inv * (y1 - y0) + 6 * inv * u * (y2 - y1) + 3 * u * u * (y3 - y2);
            const auto slope = clampLikeDotNet(dy / (span * maxLikeDotNet(1e-9, dx)), -1000000.0, 1000000.0);
            expanded[written] = LiberaCurveKey{current.time + span * x, y, slope, slope, kLbDefaultTangentWeight,
                kLbDefaultTangentWeight, 2u, 0u};
            sourceKeys[written++] = UINT32_MAX;
        }
    }
    return LIBERA_OK;
}

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_builtin_node_evaluate(const uint8_t typeId[16],
    const float* inputs, uint32_t inputWords, float* outputs, uint32_t outputWords)
{
    using namespace liberafx;
    if (!typeId || !outputs || (!inputs && inputWords != 0)) return LIBERA_INVALID_ARGUMENT;
    auto count = std::size_t{};
    const auto* nodes = builtinNodes(count);
    const CustomNodeDescriptor* descriptor = nullptr;
    for (auto index = std::size_t{}; index < count; ++index)
        if (std::memcmp(nodes[index].typeId, typeId, 16) == 0) descriptor = &nodes[index];
    if (!descriptor || !descriptor->function || descriptor->stateBytes != 0 || descriptor->branchCount != 0 ||
        descriptor->execution != CustomExecution::Parameter)
        return LIBERA_NODE_NOT_FOUND;
    // Each port starts on a four-word boundary, as the VM lays them out.
    alignas(16) std::array<float, 4u * 16u * kLbCustomMaxInputs> in{};
    alignas(16) std::array<float, 4u * 16u * kLbCustomMaxOutputs> out{};
    std::array<CustomValueSlot, kLbCustomMaxInputs> inputSlots{};
    std::array<CustomValueSlot, kLbCustomMaxOutputs> outputSlots{};
    auto given = 0u, offset = 0u;
    for (auto index = 0u; index < descriptor->inputCount; ++index)
    {
        const auto words = static_cast<uint16_t>(vm::kLbVmTypeWords[descriptor->inputTypes[index] < vm::kLbVmTypeCount ? descriptor->inputTypes[index] : 0]);
        inputSlots[index] = {descriptor->inputTypes[index], descriptor->inputIsColor[index], words, offset};
        if (given + words > inputWords) return LIBERA_INVALID_ARGUMENT;
        for (auto word = 0u; word < words; ++word) in[offset + word] = inputs[given + word];
        given += words;
        offset += (words + 3u) / 4u * 4u;
    }
    if (given != inputWords) return LIBERA_INVALID_ARGUMENT;
    auto produced = 0u;
    offset = 0u;
    for (auto index = 0u; index < descriptor->outputCount; ++index)
    {
        const auto words = static_cast<uint16_t>(vm::kLbVmTypeWords[descriptor->outputTypes[index] < vm::kLbVmTypeCount ? descriptor->outputTypes[index] : 0]);
        outputSlots[index] = {descriptor->outputTypes[index], descriptor->outputIsColor[index], words, offset};
        produced += words;
        offset += (words + 3u) / 4u * 4u;
    }
    if (produced != outputWords) return LIBERA_INVALID_ARGUMENT;
    const HostQualitySnapshot quality{};
    CustomNodeInvocation call{};
    call.inputs = in.data();
    call.inputCount = descriptor->inputCount;
    call.inputSlots = inputSlots.data();
    call.outputs = out.data();
    call.outputCount = descriptor->outputCount;
    call.outputSlots = outputSlots.data();
    call.constants = in.data();
    call.constantCount = offset == 0u ? 0u : in.size();
    call.context = descriptor->context;
    call.quality = &quality;
    const auto result = descriptor->function(call);
    auto cursor = 0u;
    for (auto index = 0u; index < descriptor->outputCount; ++index)
        for (auto word = 0u; word < outputSlots[index].words; ++word) outputs[cursor++] = out[outputSlots[index].offset + word];
    // #581: the outputs hold the value that took the place of a wrong one.
    return liberafx::interop_detail::toLiberaResult(result == liberafx::Result::ValueReplaced ? liberafx::Result::Ok : result);
}

LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_word(uint32_t seed, uint32_t sampleIndex, uint32_t stream)
{
    return liberafx::math::randomWord(seed, sampleIndex, stream);
}

LIBERA_INTEROP_API double LIBERA_INTEROP_CALL libera_random_unit(uint32_t seed, uint32_t sampleIndex, uint32_t stream)
{
    return liberafx::math::randomUnit(seed, sampleIndex, stream);
}

LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_instance_system_seed(uint32_t systemSeed, uint32_t instanceSeed)
{
    return liberafx::math::instanceSystemSeed(systemSeed, instanceSeed);
}

LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_particle_seed(uint32_t systemSeed, uint64_t id)
{
    return liberafx::math::particleSeed(systemSeed, id);
}

LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_initial_game_seed(void)
{
    return liberafx::math::kLbInitialGameSeed;
}

LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_play_seed(uint32_t gameSeed, uint32_t counter)
{
    return liberafx::math::playSeed(gameSeed, counter);
}

LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_truly_random_seed(uint32_t start, uint32_t counter)
{
    return liberafx::math::randomWord(start, counter, liberafx::math::kLbTrulyRandomStream);
}
