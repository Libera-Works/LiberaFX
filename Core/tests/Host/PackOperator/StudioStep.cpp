// The C++ version of the shader function StudioStep (Tests/NodePackCpuTests.cs, WriteFixtures), as a project's node pack
// has it in cpu/ and the game's build compiles it: the pack's operator names this node type in "cpu" (#328).
#include "liberafx/engine/Host/LbProjectNodes.h"

#include <algorithm>

namespace studio {

static auto step(liberafx::CustomNodeInvocation& call) noexcept -> liberafx::Result
{
    // The node's ports in the order of its definition file: a the value, b and c the edges.
    const auto value = call.inputs[call.inputSlots[0].offset];
    const auto edge0 = call.inputs[call.inputSlots[1].offset];
    const auto edge1 = call.inputs[call.inputSlots[2].offset];
    const auto t = edge0 == edge1 ? 0.0f : std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    call.outputs[0] = t * t * (3.0f - 2.0f * t);
    return liberafx::Result::Ok;
}

static auto describe() noexcept -> liberafx::CustomNodeDescriptor
{
    auto node = liberafx::CustomNodeDescriptor{};
    // 5d1c2a40-93b7-4c0e-8f11-328000000001, the "typeId" of Step.json.
    constexpr std::uint8_t id[16] = {0x5d, 0x1c, 0x2a, 0x40, 0x93, 0xb7, 0x4c, 0x0e, 0x8f, 0x11, 0x32, 0x80, 0, 0, 0, 0x01};
    std::copy(std::begin(id), std::end(id), node.typeId);
    node.abiVersion = 1;
    node.execution = liberafx::CustomExecution::Parameter;
    node.inputCount = 3;
    node.inputTypes[0] = node.inputTypes[1] = node.inputTypes[2] = 1; // Float
    node.outputCount = 1;
    node.outputTypes[0] = 1;
    node.function = step;
    return node;
}

} // namespace studio

auto liberafx::host::projectNodes() noexcept -> ProjectNodeRegistry
{
    static const auto node = studio::describe();
    return {&node, 1};
}
