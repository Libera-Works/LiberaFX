#include "liberafx/engine/Host/LbProjectNodes.h"

namespace project_example {

auto scale(liberafx::CustomNodeInvocation& invocation) noexcept -> liberafx::Result
{
    // Values are float; input i starts at inputSlots[i].offset (a multiple of 4 words).
    invocation.outputs[0] = invocation.inputs[0] * invocation.inputs[4];
    return liberafx::Result::Ok;
}

auto customScaleDescriptor() noexcept -> const liberafx::CustomNodeDescriptor&
{
    static const auto descriptor = [] {
        auto value = liberafx::CustomNodeDescriptor{};
        constexpr std::uint8_t typeId[16] = {
            0xc3, 0xde, 0x33, 0x77, 0x59, 0xae, 0x4a, 0x2d,
            0x89, 0x91, 0x7f, 0x38, 0xe5, 0xd8, 0x21, 0x11};
        for (auto index = 0u; index < 16; ++index)
        {
            value.typeId[index] = typeId[index];
        }
        value.abiVersion = 1;
        value.execution = liberafx::CustomExecution::Parameter;
        value.inputCount = 2;
        // Port types are LbVmType ids: 1 Float, 2-4 Float2-4, 5 Int32, 6-8 Matrix3x3/3x4/4x4.
        value.inputTypes[0] = 1;
        value.inputTypes[1] = 1;
        value.outputCount = 1;
        value.outputTypes[0] = 1;
        value.function = scale;
        return value;
    }();
    return descriptor;
}

}

#ifdef LIBERAFX_HAS_PROJECT_NODES
namespace liberafx::host {

auto projectNodes() noexcept -> ProjectNodeRegistry
{
    return {&project_example::customScaleDescriptor(), 1};
}

}
#endif
