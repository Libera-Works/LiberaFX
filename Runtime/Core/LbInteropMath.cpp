#include "LbInteropInternal.h"
#include "liberafx/LbInteropMath.h"
#include "liberafx/math/LbMathDeterminism.h"
#include "liberafx/LbVmReference.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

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
        if (keys[index].interpolation > 2u || !std::isfinite(keys[index].time) || (index > 0 && !(keys[index].time > keys[index - 1].time)))
            return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < count; ++index)
        values[index] = liberafx::interop_curve_detail::sample(keys, keyCount, times[index]);
    return LIBERA_OK;
}
