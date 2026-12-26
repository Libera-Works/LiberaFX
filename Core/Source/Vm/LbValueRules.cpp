#include "LbValueRules.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>

namespace liberafx::value_rules
{
using vm::LbVmOp;

auto noteOf(Result error) noexcept -> const ValueNoteText*
{
    switch (error)
    {
    case Result::DivideByZero: return &value_notes::kLbDivide;
    case Result::NonFinite: return &value_notes::kLbNotFinite;
    case Result::ArithmeticOverflow: return &value_notes::kLbWhole;
    case Result::InvalidArgument: return &value_notes::kLbNotAllowed;
    default: return nullptr;
    }
}

inline auto nearest(std::int64_t value) noexcept -> float
{
    return vm::int32ToWord(static_cast<std::int32_t>(std::clamp<std::int64_t>(
        value, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max())));
}

inline auto finite(const float* values, std::size_t count) noexcept -> bool
{
    return std::all_of(values, values + count, [](float value) { return std::isfinite(value); });
}

auto evaluate(LbVmOp op, const float* const* in, float* out) noexcept -> Result
{
    const auto index = static_cast<std::uint16_t>(op);
    if (index == 0 || index >= vm::kLbVmOpCount) return Result::UnsupportedBinary;
    const auto& info = vm::kLbVmOperations[index];
    const auto words = [](vm::LbVmType type) { return std::size_t{vm::kLbVmTypeWords[static_cast<std::uint8_t>(type)]}; };
    auto status = Result::Ok;
    if (op >= LbVmOp::DivideF1 && op <= LbVmOp::DivideF4F1)
    {
        const auto divisors = words(info.inputs[1]);
        for (auto lane = std::size_t{}; lane < info.resultWords; ++lane)
        {
            const auto divisor = in[1][divisors == 1 ? 0 : lane];
            out[lane] = divisor == 0 ? 0.0f : in[0][lane] / divisor;
            if (divisor == 0) status = Result::DivideByZero;
        }
    }
    else if (!vm::evaluateReference(op, in, out))
    {
        std::fill_n(out, info.resultWords, 0.0f);
        const auto number = [&](unsigned input) { return std::int64_t{vm::wordToInt32(in[input][0])}; };
        switch (op)
        {
        case LbVmOp::AddI32: out[0] = nearest(number(0) + number(1)); return Result::ArithmeticOverflow;
        case LbVmOp::SubtractI32: out[0] = nearest(number(0) - number(1)); return Result::ArithmeticOverflow;
        case LbVmOp::MultiplyI32: out[0] = nearest(number(0) * number(1)); return Result::ArithmeticOverflow;
        case LbVmOp::DivideI32:
            if (number(1) == 0) return Result::DivideByZero;
            out[0] = nearest(number(0) / number(1));
            return Result::ArithmeticOverflow;
        case LbVmOp::FloatToInt32:
            if (std::isnan(in[0][0])) return Result::NonFinite;
            out[0] = nearest(in[0][0] > 0 ? std::numeric_limits<std::int64_t>::max() : std::numeric_limits<std::int64_t>::min());
            return Result::ArithmeticOverflow;
        default: return Result::InvalidArgument; // a channel of a Mask
        }
    }
    const auto formula = (op >= LbVmOp::Sin && op <= LbVmOp::Hypot) || (op >= LbVmOp::FSin && op <= LbVmOp::FPow);
    if (formula)
        for (auto input = 0u; input < info.inputCount; ++input)
            if (!finite(in[input], words(info.inputs[input]))) status = Result::NonFinite;
    for (auto output = 0u; output < info.outputCount; ++output)
        if (info.outputs[output] != vm::LbVmType::Int32 && !finite(out + info.outputOffsets[output], words(info.outputs[output])))
            status = status == Result::Ok ? Result::NonFinite : status;
    if (formula && status != Result::Ok) std::fill_n(out, info.resultWords, 0.0f);
    return status;
}
} // namespace liberafx::value_rules
