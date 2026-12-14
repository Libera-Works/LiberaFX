#pragma once
// #144 Fast math nodes: FSin, FCos, FTan, FExp, FLog, FSqrt, FRsqrt, FAtan2, FPow ("F" for Fast: less accurate,
// deterministic, faster; liberafx/math/LbFastMath.h). Built-in type ids 0x3b..0x43 after Ease. Each node has a batch
// entry (the scalar function per particle, inlined), so stages using them stay on the batched path; batch and
// interpreter results are bit-identical. Error policy as the accurate math nodes: a nonfinite input or result is NonFinite.
#include "LbScalarNodeCommon.h"
#include "liberafx/math/LbFastMath.h"
#include <array>
#include <cstddef>

namespace liberafx::scalar_node_detail
{
constexpr auto kLbFastMathNodeCount = 9;

enum class FastOp
{
    Sin, Cos, Tan, Exp, Log, Sqrt, Rsqrt, Atan2, Pow
};

template <FastOp op> inline auto fastValue(float a, float b) noexcept -> float
{
    namespace fast = liberafx::math::fast;
    if constexpr (op == FastOp::Sin) return fast::sin(a);
    if constexpr (op == FastOp::Cos) return fast::cos(a);
    if constexpr (op == FastOp::Tan) return fast::tan(a);
    if constexpr (op == FastOp::Exp) return fast::exp(a);
    if constexpr (op == FastOp::Log) return fast::log(a);
    if constexpr (op == FastOp::Sqrt) return fast::sqrt(a);
    if constexpr (op == FastOp::Rsqrt) return fast::rsqrt(a);
    if constexpr (op == FastOp::Atan2) return fast::atan2(a, b);
    if constexpr (op == FastOp::Pow) return fast::pow(a, b);
}

template <FastOp op> constexpr auto fastInputs() noexcept -> unsigned
{
    return op == FastOp::Atan2 || op == FastOp::Pow ? 2u : 1u;
}

template <FastOp op> inline auto fastNode(CustomNodeInvocation& call) noexcept -> Result
{
    if (validate(call) != Result::Ok) return Result::NonFinite;
    const auto b = fastInputs<op>() == 2u ? call.inputs[4] : 0.0f;
    const auto value = fastValue<op>(call.inputs[0], b);
    if (!std::isfinite(value)) return Result::NonFinite;
    call.outputs[0] = value;
    return Result::Ok;
}

template <FastOp op>
inline auto fastNodeColumns(CustomNodeInvocation&, std::size_t count, const float* const* inputColumns,
    float* const* outputColumns) noexcept -> Result
{
    const auto* a = inputColumns[0];
    const auto* b = fastInputs<op>() == 2u ? inputColumns[1] : nullptr;
    auto* out = outputColumns[0];
    for (auto particle = std::size_t{}; particle < count; ++particle)
    {
        const auto x = a[particle];
        const auto y = b ? b[particle] : 0.0f;
        if (!std::isfinite(x) || !std::isfinite(y)) return Result::NonFinite;
        const auto value = fastValue<op>(x, y);
        if (!std::isfinite(value)) return Result::NonFinite;
        out[particle] = value;
    }
    return Result::Ok;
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
        fastDescriptor<FastOp::Exp>(0x3e), fastDescriptor<FastOp::Log>(0x3f), fastDescriptor<FastOp::Sqrt>(0x40),
        fastDescriptor<FastOp::Rsqrt>(0x41), fastDescriptor<FastOp::Atan2>(0x42), fastDescriptor<FastOp::Pow>(0x43)};
}
}
