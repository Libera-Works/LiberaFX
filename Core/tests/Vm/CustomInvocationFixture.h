#pragma once

// Tests only: calls a custom node descriptor directly with the ABI v2 invocation (float values, typed slots). Inputs
// are given four lanes per input (input i at [i * 4]); results come back as the first output's lanes.

#include "liberafx/engine/Vm/LbVfxRuntime.h"

#include <array>
#include <cstddef>

namespace runtime_test_fixture {
inline auto customTypeWords(std::uint8_t type) noexcept -> std::uint16_t
{
    switch (type)
    {
    case 1: case 5: return 1;
    case 2: return 2;
    case 3: return 3;
    case 4: return 4;
    case 6: return 9;
    case 7: return 12;
    case 8: return 16;
    default: return 0;
    }
}

template <typename Inputs, typename Outputs>
auto invokeCustom(const liberafx::CustomNodeDescriptor& descriptor, const Inputs& inputs, Outputs& outputs,
                  liberafx::CustomNodeInvocation* prototype = nullptr) -> liberafx::Result
{
    alignas(16) std::array<float, 64> in{};
    alignas(16) std::array<float, 64> out{};
    std::array<liberafx::CustomValueSlot, liberafx::kLbCustomMaxInputs> inputSlots{};
    std::array<liberafx::CustomValueSlot, liberafx::kLbCustomMaxOutputs> outputSlots{};
    for (auto lane = std::size_t{}; lane < in.size() && lane < inputs.size(); ++lane)
        in[lane] = static_cast<float>(inputs[lane]);
    for (auto input = 0u; input < descriptor.inputCount; ++input)
        inputSlots[input] = {descriptor.inputTypes[input], descriptor.inputIsColor[input],
                             customTypeWords(descriptor.inputTypes[input]), input * 4};
    auto cursor = 0u;
    for (auto output = 0u; output < descriptor.outputCount; ++output)
    {
        auto words = customTypeWords(descriptor.outputTypes[output]);
        outputSlots[output] = {descriptor.outputTypes[output], descriptor.outputIsColor[output], words, cursor};
        cursor += (words + 3u) / 4u * 4u;
    }
    auto invocation = prototype != nullptr ? *prototype : liberafx::CustomNodeInvocation{};
    invocation.inputs = in.data();
    invocation.inputCount = descriptor.inputCount;
    invocation.inputSlots = inputSlots.data();
    invocation.outputs = out.data();
    invocation.outputCount = descriptor.outputCount;
    invocation.outputSlots = outputSlots.data();
    for (auto lane = std::size_t{}; lane < outputs.size() && lane < out.size(); ++lane)
        out[lane] = static_cast<float>(outputs[lane]);
    auto result = descriptor.function(invocation);
    for (auto lane = std::size_t{}; lane < outputs.size() && lane < out.size(); ++lane)
        outputs[lane] = out[lane];
    if (prototype != nullptr) *prototype = invocation;
    return result;
}
} // namespace runtime_test_fixture
