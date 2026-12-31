// Maths nodes that no formula of Core/Shared/Vm/Formulas.lsl can express: Pi and 2 Pi have no input, Compose Vector 4 makes a vector of floats.
#include "LbBuiltinNodesInternal.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <algorithm>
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
        call.outputs[lane] = call.inputs[lane * 4];
    return Result::Ok;
}

auto composeColumns(CustomNodeInvocation&, std::size_t count, const float* const* inputColumns, float* const* outputColumns) noexcept -> Result
{
    for (auto lane = 0u; lane < 4; ++lane)
        std::copy_n(inputColumns[lane], count, outputColumns[lane]);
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
} // namespace liberafx::builtin_math_detail

namespace liberafx::builtin_node_detail
{
auto plainNodeDescriptors() noexcept -> PlainNodeDescriptors
{
    using namespace builtin_math_detail;
    return {constantDescriptor(23, piNode<1>, piColumns<1>), constantDescriptor(24, piNode<2>, piColumns<2>), composeDescriptor(47)};
}
} // namespace liberafx::builtin_node_detail
