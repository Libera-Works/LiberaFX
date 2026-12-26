#pragma once
// #144 Fast math nodes: FSin, FCos, FTan, FExp, FLog, FAtan2, FPow ("F" for Fast: less accurate,
// deterministic, faster; Core/Source/Math/LbFastMath.h). Built-in type ids 0x3b..0x41 after Ease. Each node has a batch
// entry (the scalar function per particle, inlined), so stages using them stay on the batched path; batch and
// interpreter results are bit-identical. A nonfinite input or result gives 0, as with the accurate math nodes (#581).
#include "LbScalarNodeCommon.h"
#include "../LbFastMath.h"
#include "../../Vm/LbValueNoteTexts.h"
#include <array>
#include <cstddef>

namespace liberafx::scalar_node_detail
{
constexpr auto kLbFastMathNodeCount = 7;

enum class FastOp
{
    Sin, Cos, Tan, Exp, Log, Atan2, Pow
};

template <FastOp op> inline auto fastValue(float a, float b) noexcept -> float
{
    namespace fast = liberafx::math::fast;
    if constexpr (op == FastOp::Sin) return fast::sin(a);
    if constexpr (op == FastOp::Cos) return fast::cos(a);
    if constexpr (op == FastOp::Tan) return fast::tan(a);
    if constexpr (op == FastOp::Exp) return fast::exp(a);
    if constexpr (op == FastOp::Log) return fast::log(a);
    if constexpr (op == FastOp::Atan2) return fast::atan2(a, b);
    if constexpr (op == FastOp::Pow) return fast::pow(a, b);
}

template <FastOp op> constexpr auto fastInputs() noexcept -> unsigned
{
    return op == FastOp::Atan2 || op == FastOp::Pow ? 2u : 1u;
}

template <FastOp op> inline auto fastNode(CustomNodeInvocation& call) noexcept -> Result
{
    const auto b = fastInputs<op>() == 2u ? call.inputs[4] : 0.0f;
    const auto finite = std::isfinite(call.inputs[0]) && std::isfinite(b);
    const auto value = finite ? fastValue<op>(call.inputs[0], b) : 0.0f;
    if (finite && std::isfinite(value))
    {
        call.outputs[0] = value;
        return Result::Ok;
    }
    call.outputs[0] = 0.0f;
    call.note = !finite ? nullptr : op == FastOp::Log ? &value_notes::kLbNotAllowed : &value_notes::kLbNotFinite;
    return Result::ValueReplaced;
}

template <FastOp op>
inline auto fastNodeColumns(CustomNodeInvocation& call, std::size_t count, const float* const* inputColumns,
    float* const* outputColumns) noexcept -> Result
{
    const auto* a = inputColumns[0];
    const auto* b = fastInputs<op>() == 2u ? inputColumns[1] : nullptr;
    auto* out = outputColumns[0];
    auto status = Result::Ok;
    for (auto particle = std::size_t{}; particle < count; ++particle)
    {
        const auto x = a[particle];
        const auto y = b ? b[particle] : 0.0f;
        const auto finite = std::isfinite(x) && std::isfinite(y);
        const auto value = finite ? fastValue<op>(x, y) : 0.0f;
        if (finite && std::isfinite(value))
        {
            out[particle] = value;
            continue;
        }
        out[particle] = 0.0f;
        if (status == Result::Ok || call.note == nullptr)
            call.note = !finite ? nullptr : op == FastOp::Log ? &value_notes::kLbNotAllowed : &value_notes::kLbNotFinite;
        status = Result::ValueReplaced;
    }
    return status;
}

template <FastOp op> inline auto fastDescriptor(std::uint8_t id) noexcept -> CustomNodeDescriptor
{
    auto result = descriptor(id, static_cast<std::uint8_t>(fastInputs<op>()), fastNode<op>);
    result.functionBatch = fastNodeColumns<op>;
    return result;
}

inline auto fastMathNodeDescriptors() noexcept -> std::array<CustomNodeDescriptor, kLbFastMathNodeCount>
{
    return {fastDescriptor<FastOp::Sin>(0x3b), fastDescriptor<FastOp::Cos>(0x3c), fastDescriptor<FastOp::Tan>(0x3d),
        fastDescriptor<FastOp::Exp>(0x3e), fastDescriptor<FastOp::Log>(0x3f), fastDescriptor<FastOp::Atan2>(0x40),
        fastDescriptor<FastOp::Pow>(0x41)};
}
}
