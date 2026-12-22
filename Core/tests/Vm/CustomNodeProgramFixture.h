#pragma once

// Tests only: builds a typed-layout program (docs/design/bytecode.md) holding one Parameter custom node of any shape
// (up to kLbCustomMaxInputs inputs and kLbCustomMaxOutputs outputs, any value type), every input unconnected and fed
// from its default constant. Unlike the 256-byte legacy record fixture (four inputs, one output), it covers every
// built-in node, the Collide nodes included. ProgramLayoutPatch names the bytes tests corrupt on purpose.

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Vm/LbVmOperations.generated.h"

#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace runtime_test_fixture {
namespace custom_node_program_detail {
inline auto typeWords(std::uint8_t type) -> std::uint32_t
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
    default: throw std::runtime_error("Custom node program: unknown value type.");
    }
}

inline void put32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    for (auto byte = 0u; byte < 4; ++byte) out.push_back(static_cast<std::uint8_t>(value >> (byte * 8)));
}

inline void block(std::vector<std::uint8_t>& out, const char* tag, const std::vector<std::uint8_t>& payload)
{
    out.insert(out.end(), tag, tag + 4);
    put32(out, static_cast<std::uint32_t>(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
}
} // namespace custom_node_program_detail

// Byte offsets of the records a test may corrupt.
struct ProgramLayoutPatch final
{
    std::size_t nodeRecord = 0;  // SMAP record (code, firstValue, valueCount, kind, flags, branchCount, guard).
    std::size_t instruction = 0; // CODE: header word, then node index, type index, destination, inputs.
    std::size_t typeRecord = 0;  // TYPE record (typeId, abi, kind, inputCount, outputCount, branchCount, types...).
    std::size_t firstValue = 0;  // VALS: 12 bytes per output.
    std::size_t firstParameter = 0; // PMAP: 12 bytes per input.
};

// `defaults(input, word)` gives each constant word (Int32 inputs take its integer value).
template <typename Defaults>
auto customNodeProgram(const liberafx::CustomNodeDescriptor& descriptor, Defaults defaults,
                       ProgramLayoutPatch* patch = nullptr) -> std::vector<std::uint8_t>
{
    using namespace custom_node_program_detail;
    if (descriptor.execution != liberafx::CustomExecution::Parameter)
        throw std::runtime_error("Custom node program: only Parameter nodes.");
    // Constants: one per input, aligned like the compiler (3+ words on 4, 2 words on 2).
    auto constants = std::vector<std::uint32_t>{};
    auto constantOffsets = std::vector<std::uint32_t>{};
    for (auto input = 0u; input < descriptor.inputCount; ++input)
    {
        auto type = descriptor.inputTypes[input];
        auto words = typeWords(type);
        auto step = words >= 3 ? 4u : words == 2 ? 2u : 1u;
        auto offset = static_cast<std::uint32_t>((constants.size() + step - 1) / step * step);
        constants.resize(offset + words, 0);
        for (auto word = 0u; word < words; ++word)
        {
            auto value = defaults(input, word);
            auto bits = std::uint32_t{};
            if (type == 5)
            {
                auto integer = static_cast<std::int32_t>(value);
                std::memcpy(&bits, &integer, 4);
            }
            else
            {
                auto single = static_cast<float>(value);
                std::memcpy(&bits, &single, 4);
            }
            constants[offset + word] = bits;
        }
        constantOffsets.push_back(offset);
    }
    // Outputs: packed on 4-word boundaries from value word 0.
    auto outputOffsets = std::vector<std::uint32_t>{};
    auto valueWords = 0u;
    for (auto output = 0u; output < descriptor.outputCount; ++output)
    {
        outputOffsets.push_back(valueWords);
        valueWords += (typeWords(descriptor.outputTypes[output]) + 3) / 4 * 4;
    }

    auto out = std::vector<std::uint8_t>{'L', 'F', 'X', 'B', 1, 0, 32, 0};
    put32(out, 1);
    put32(out, valueWords);
    put32(out, static_cast<std::uint32_t>(constants.size()));
    out.resize(out.size() + 12, 0);

    auto ids = std::vector<std::uint8_t>(16, 0);
    ids[0] = 0xc7;
    ids[15] = 1;
    auto map = std::vector<std::uint8_t>{};
    put32(map, 0);
    put32(map, descriptor.outputCount == 0 ? 0xffffffffu : 0u);
    map.insert(map.end(), {descriptor.outputCount, 2, static_cast<std::uint8_t>(descriptor.outputIsColor[0] ? 1 : 0), 0,
                           0xff, 0xff, 0, 0});
    auto code = std::vector<std::uint8_t>{};
    put32(code, static_cast<std::uint32_t>(liberafx::vm::LbVmOp::CallParameter) |
                    (static_cast<std::uint32_t>(3 + descriptor.inputCount) << 24));
    put32(code, 0);
    put32(code, 0);
    put32(code, 0);
    for (auto input = 0u; input < descriptor.inputCount; ++input) put32(code, constantOffsets[input] | 0x80000000u);
    auto constantBytes = std::vector<std::uint8_t>{};
    for (auto word : constants) put32(constantBytes, word);
    auto values = std::vector<std::uint8_t>{};
    for (auto output = 0u; output < descriptor.outputCount; ++output)
    {
        put32(values, 0);
        values.insert(values.end(), {static_cast<std::uint8_t>(output), descriptor.outputTypes[output],
                                     static_cast<std::uint8_t>(descriptor.outputIsColor[output] ? 1 : 0), 0});
        put32(values, outputOffsets[output]);
    }
    auto parameters = std::vector<std::uint8_t>{};
    for (auto input = 0u; input < descriptor.inputCount; ++input)
    {
        put32(parameters, 0);
        parameters.insert(parameters.end(), {static_cast<std::uint8_t>(input), descriptor.inputTypes[input],
                                             static_cast<std::uint8_t>(descriptor.inputIsColor[input] ? 1 : 0), 0});
        put32(parameters, constantOffsets[input]);
    }
    auto type = std::vector<std::uint8_t>(56, 0);
    std::memcpy(type.data(), descriptor.typeId, 16);
    std::memcpy(type.data() + 16, &descriptor.abiVersion, 4);
    type[20] = 2;
    type[21] = descriptor.inputCount;
    type[22] = descriptor.outputCount;
    type[23] = 0;
    auto inputColors = 0u;
    for (auto input = 0u; input < descriptor.inputCount; ++input)
    {
        type[24 + input] = descriptor.inputTypes[input];
        inputColors |= (descriptor.inputIsColor[input] ? 1u : 0u) << input;
    }
    for (auto output = 0u; output < descriptor.outputCount; ++output)
    {
        type[40 + output] = descriptor.outputTypes[output];
        type[50] = static_cast<std::uint8_t>(type[50] | ((descriptor.outputIsColor[output] ? 1u : 0u) << output));
    }
    type[48] = static_cast<std::uint8_t>(inputColors);
    type[49] = static_cast<std::uint8_t>(inputColors >> 8);

    block(out, "NODE", ids);
    if (patch != nullptr) patch->nodeRecord = out.size() + 8;
    block(out, "SMAP", map);
    if (patch != nullptr) patch->instruction = out.size() + 8;
    block(out, "CODE", code);
    block(out, "CNST", constantBytes);
    if (patch != nullptr) patch->firstValue = out.size() + 8;
    block(out, "VALS", values);
    if (patch != nullptr) patch->firstParameter = out.size() + 8;
    block(out, "PMAP", parameters);
    if (patch != nullptr) patch->typeRecord = out.size() + 8;
    block(out, "TYPE", type);
    block(out, "CURV", {});
    block(out, "CLUT", {});
    // Enum branch metadata (empty) and logical events (none).
    out.insert(out.end(), {'L', 'F', 'E', 'B', 1, 0, 0, 0, 0, 0, 0, 0, 16, 0, 0, 0});
    out.insert(out.end(), {'L', 'F', 'L', 'E', 1, 0, 0, 0, 0, 0, 0, 0, 16, 0, 0, 0});
    return out;
}

inline auto customNodeProgram(const liberafx::CustomNodeDescriptor& descriptor, ProgramLayoutPatch* patch = nullptr)
    -> std::vector<std::uint8_t>
{
    return customNodeProgram(descriptor, [](unsigned, unsigned) { return 1.0; }, patch);
}
} // namespace runtime_test_fixture
