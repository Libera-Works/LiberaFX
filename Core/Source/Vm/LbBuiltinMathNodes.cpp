#include "LbBuiltinNodesInternal.h"
#include "LbVmFormulaNode.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace liberafx::builtin_math_detail
{
constexpr auto pi = 3.14159265358979323846f;

auto constantDescriptor(std::uint8_t id, CustomNodeFunction function, CustomNodeBatchFunction batch) noexcept -> CustomNodeDescriptor
{
    auto descriptor = CustomNodeDescriptor{};
    const std::uint8_t prefix[] = {0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44};
    std::copy_n(prefix, sizeof prefix, descriptor.typeId);
    descriptor.typeId[15] = id;
    descriptor.abiVersion = 1;
    descriptor.reads = CustomNodeReads::Inputs;
    descriptor.outputCount = 1;
    descriptor.outputTypes[0] = 1;
    descriptor.function = function;
    descriptor.functionBatch = batch;
    return descriptor;
}

template <int turns> auto piNode(CustomNodeInvocation& call) noexcept -> Result
{
    call.outputs[0] = turns * pi;
    return Result::Ok;
}

template <int turns>
auto piColumns(CustomNodeInvocation&, std::size_t count, const float* const*, float* const* outputColumns) noexcept -> Result
{
    std::fill_n(outputColumns[0], count, turns * pi);
    return Result::Ok;
}

auto composeNode(CustomNodeInvocation& call) noexcept -> Result
{
    for (auto lane = 0u; lane < 4; ++lane)
    {
        if (!vm_formula::LiberaFinite(call.inputs[lane * 4])) return Result::NonFinite;
        call.outputs[lane] = call.inputs[lane * 4];
    }
    return Result::Ok;
}

auto composeColumns(CustomNodeInvocation& call, std::size_t count, const float* const* inputColumns, float* const* outputColumns) noexcept -> Result
{
    for (auto lane = 0u; lane < 4; ++lane)
    {
        // The batch plan may know that the inputs are finite (#270).
        if (!call.inputsFinite && !vm_formula::finiteColumn(count, inputColumns[lane])) return Result::NonFinite;
        std::copy_n(inputColumns[lane], count, outputColumns[lane]);
    }
    return Result::Ok;
}

auto composeDescriptor(std::uint8_t id) noexcept -> CustomNodeDescriptor
{
    auto descriptor = constantDescriptor(id, composeNode, composeColumns);
    descriptor.inputCount = 4;
    std::fill_n(descriptor.inputTypes, 4, std::uint8_t{1});
    descriptor.outputTypes[0] = 4;
    return descriptor;
}

auto arithmeticNodeDescriptors() noexcept -> const builtin_node_detail::ArithmeticNodeDescriptors&
{
    static const auto descriptors = builtin_node_detail::ArithmeticNodeDescriptors{

        vm_formula::descriptor<vm_formula::Abs, 1>(1),           vm_formula::descriptor<vm_formula::Floor, 1>(2),
        vm_formula::descriptor<vm_formula::Round, 1>(3),         vm_formula::descriptor<vm_formula::Sign, 1>(4),
        vm_formula::descriptor<vm_formula::Sqrt, 1>(5),          vm_formula::descriptor<vm_formula::Pow, 1>(6),
        vm_formula::descriptor<vm_formula::Log, 1>(7),           vm_formula::descriptor<vm_formula::Log10, 1>(8),
        vm_formula::descriptor<vm_formula::Sin, 1>(9),           vm_formula::descriptor<vm_formula::Cos, 1>(10),
        vm_formula::descriptor<vm_formula::Tan, 1>(11),          vm_formula::descriptor<vm_formula::ATan, 1>(12),
        vm_formula::descriptor<vm_formula::ATan2, 1>(13),        vm_formula::descriptor<vm_formula::DegToRad, 1>(14),
        vm_formula::descriptor<vm_formula::RadToDeg, 1>(15),     vm_formula::descriptor<vm_formula::NormalizeRad, 1>(16),
        vm_formula::descriptor<vm_formula::NormalizeDeg, 1>(17), vm_formula::descriptor<vm_formula::Min, 1>(18),
        vm_formula::descriptor<vm_formula::Max, 1>(19),          vm_formula::descriptor<vm_formula::Clamp, 1>(20),
        vm_formula::descriptor<vm_formula::Lerp, 1>(21),   vm_formula::descriptor<vm_formula::Mad, 1>(22),
        constantDescriptor(23, piNode<1>, piColumns<1>),           constantDescriptor(24, piNode<2>, piColumns<2>),
        vm_formula::descriptor<vm_formula::Length, 2>(25),       vm_formula::descriptor<vm_formula::Dot, 2>(26),
        vm_formula::descriptor<vm_formula::Normalize, 2>(27),    vm_formula::descriptor<vm_formula::Length, 3>(28),
        vm_formula::descriptor<vm_formula::Dot, 3>(29),          vm_formula::descriptor<vm_formula::Normalize, 3>(30),
        vm_formula::descriptor<vm_formula::Length, 4>(31),       vm_formula::descriptor<vm_formula::Dot, 4>(32),
        vm_formula::descriptor<vm_formula::Normalize, 4>(33),    vm_formula::descriptor<vm_formula::Cross, 3>(34),
        vm_formula::descriptor<vm_formula::Abs, 2>(35),          vm_formula::descriptor<vm_formula::Min, 2>(36),
        vm_formula::descriptor<vm_formula::Max, 2>(37),          vm_formula::descriptor<vm_formula::Lerp, 2>(38),
        vm_formula::descriptor<vm_formula::Abs, 3>(39),          vm_formula::descriptor<vm_formula::Min, 3>(40),
        vm_formula::descriptor<vm_formula::Max, 3>(41),          vm_formula::descriptor<vm_formula::Lerp, 3>(42),
        vm_formula::descriptor<vm_formula::Abs, 4>(43),          vm_formula::descriptor<vm_formula::Min, 4>(44),
        vm_formula::descriptor<vm_formula::Max, 4>(45),          vm_formula::descriptor<vm_formula::Lerp, 4>(46),
        composeDescriptor(47)};
    return descriptors;
}
} // namespace liberafx::builtin_math_detail

namespace liberafx::builtin_node_detail
{
auto arithmeticNodeDescriptors() noexcept -> const ArithmeticNodeDescriptors&
{
    return builtin_math_detail::arithmeticNodeDescriptors();
}
} // namespace liberafx::builtin_node_detail
