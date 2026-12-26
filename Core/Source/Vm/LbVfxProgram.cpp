// Program loading and validation for the typed program format (#144, docs/design/bytecode.md).
#include "LbVfxRuntimeInternal.h"
#include "../Math/LbCurveLut.h"
#include "../Particles/LbPointSetNodes.h"

#include <array>
#include <vector>

namespace liberafx::vfx_program_detail
{
using namespace vfx_runtime_detail;
// #276: Program::decoded_. The node map and code were validated before this runs; Alias and Custom Signal nodes are
// never executed by the node loop and keep no operands. Null when the buffer cannot be allocated.
// #297: after the operands, the nodes an evaluation runs while the instance's constants are unchanged, in node order
// (steadyNodes below): `steadyAt` is where they start, `steadyCount` how many.
inline auto steadyNodes(const std::uint8_t* data, std::size_t nodeMapOffset, std::size_t codeOffset,
                        std::size_t valuesOffset, std::uint32_t valueWords, std::uint32_t count)
    -> std::vector<std::uint32_t>;

inline auto decodeNodes(const std::uint8_t* data, std::size_t nodeMapOffset, std::size_t codeOffset,
                        std::size_t valuesOffset, std::uint32_t valueWords, std::uint32_t count,
                        std::size_t& steadyAt, std::uint32_t& steadyCount) noexcept
    -> std::shared_ptr<const std::uint32_t[]>
{
    auto steady = std::vector<std::uint32_t>{};
    auto words = std::size_t{count} * kLbDecodedNodeWords;
    for (auto index = 0u; index < count; ++index)
    {
        const auto node = readNode(data, nodeMapOffset, index);
        if (node.kind != NodeKind::Alias && node.kind != NodeKind::CustomSignal && node.code != kLbNoInput)
            words += readInstruction(data + codeOffset + node.code).operandCount;
    }
    std::shared_ptr<std::uint32_t[]> table;
    try
    {
        steady = steadyNodes(data, nodeMapOffset, codeOffset, valuesOffset, valueWords, count);
        table = std::shared_ptr<std::uint32_t[]>(new std::uint32_t[words + steady.size()]);
    }
    catch (...)
    {
        return {};
    }
    auto cursor = std::size_t{count} * kLbDecodedNodeWords;
    for (auto index = 0u; index < count; ++index)
    {
        const auto node = readNode(data, nodeMapOffset, index);
        auto header = InstructionHeader{};
        if (node.kind != NodeKind::Alias && node.kind != NodeKind::CustomSignal && node.code != kLbNoInput)
            header = readInstruction(data + codeOffset + node.code);
        auto record = table.get() + std::size_t{index} * kLbDecodedNodeWords;
        record[0] = node.code;
        record[1] = node.guard;
        record[2] = static_cast<std::uint32_t>(node.kind) | ((header.flags & kLbInstructionForSelect) != 0 ? 0x80u : 0u) |
                    (std::uint32_t{header.operandCount} << 8) |
                    (std::uint32_t{header.op} << 16);
        record[3] = static_cast<std::uint32_t>(cursor);
        // Little-endian hosts only (every supported target); operands are 4-byte words.
        if (header.operandCount != 0)
            std::memcpy(table.get() + cursor, data + codeOffset + node.code + 4,
                        std::size_t{header.operandCount} * 4);
        cursor += header.operandCount;
    }
    std::copy(steady.begin(), steady.end(), table.get() + cursor);
    steadyAt = cursor;
    steadyCount = static_cast<std::uint32_t>(steady.size());
    return table;
}

// #297: leaves out the nodes whose result cannot change while no parameter is written: an unguarded table operation
// that reads only constant words (PMAP) or the results of such nodes. Most nodes of a small Effect Graph are moves of
// unwired inputs into value words. Their values stay in the instance, so everything that reads a value (Signals, the
// host, a pure refresh) is as if they ran; a parameter write makes the next evaluation run every node, so the new
// value appears exactly when it did before. A word two nodes write (recycled value words) is never left out.
// Alias and Custom Signal nodes without a guard do nothing in the loop and are left out too.
inline auto steadyNodes(const std::uint8_t* data, std::size_t nodeMapOffset, std::size_t codeOffset,
                        std::size_t valuesOffset, std::uint32_t valueWords, std::uint32_t count)
    -> std::vector<std::uint32_t>
{
    const auto isOperation = [](NodeKind kind) { return kind == NodeKind::Operation || kind == NodeKind::EnumValue; };
    const auto word = [&](std::uint32_t code, std::uint32_t operand) {
        return read32(data + codeOffset + code + 4 + std::size_t{operand} * 4);
    };
    auto writers = std::vector<std::uint8_t>(valueWords);
    const auto written = [&](std::uint32_t at, std::uint32_t words) {
        for (auto index = std::size_t{at}; index < std::size_t{at} + words && index < writers.size(); ++index)
            if (writers[index] < 2) ++writers[index];
    };
    for (auto index = 0u; index < count; ++index)
    {
        const auto node = readNode(data, nodeMapOffset, index);
        if (node.kind == NodeKind::Alias || node.kind == NodeKind::CustomSignal) continue;
        if (isOperation(node.kind))
        {
            written(word(node.code, 0), vm::kLbVmOperations[readInstruction(data + codeOffset + node.code).op].resultWords);
            continue;
        }
        for (auto port = 0u; port < node.valueCount; ++port)
        {
            const auto value = readValue(data, valuesOffset, node.firstValue + port);
            if ((value.offset & kLbConstantBit) == 0) written(value.offset, vmTypeWords(value.type));
        }
    }
    auto constant = std::vector<bool>(valueWords);
    const auto allWords = [&](std::uint32_t at, std::uint32_t words, const auto& test) {
        if (std::size_t{at} + words > valueWords) return false;
        for (auto index = at; index < at + words; ++index)
            if (!test(index)) return false;
        return true;
    };
    auto steady = std::vector<std::uint32_t>{};
    steady.reserve(count);
    for (auto index = 0u; index < count; ++index)
    {
        const auto node = readNode(data, nodeMapOffset, index);
        if (node.guard == kLbNoInput)
        {
            if (node.kind == NodeKind::Alias || node.kind == NodeKind::CustomSignal) continue;
            if (isOperation(node.kind))
            {
                const auto& info = vm::kLbVmOperations[readInstruction(data + codeOffset + node.code).op];
                const auto target = word(node.code, 0);
                auto fixed = allWords(target, info.resultWords, [&](std::uint32_t at) { return writers[at] == 1; });
                for (auto input = 0u; fixed && input < info.inputCount; ++input)
                {
                    const auto source = word(node.code, 1 + input);
                    fixed = (source & kLbConstantBit) != 0 ||
                            allWords(source, vmTypeWords(static_cast<std::uint8_t>(info.inputs[input])),
                                     [&](std::uint32_t at) { return constant[at]; });
                }
                if (fixed)
                {
                    for (auto at = target; at < target + info.resultWords; ++at) constant[at] = true;
                    continue;
                }
            }
        }
        steady.push_back(index);
    }
    return steady;
}

using namespace vfx_runtime_detail;

struct Block final
{
    std::size_t offset = 0;
    std::size_t bytes = 0;
};

inline auto readBlock(const std::uint8_t* data, std::size_t size, std::size_t& cursor, const char* tag,
                      Block& out) noexcept -> bool
{
    if (cursor > size || size - cursor < 8 || std::memcmp(data + cursor, tag, 4) != 0) return false;
    auto bytes = std::size_t{read32(data + cursor + 4)};
    if (bytes % 4 != 0 || bytes > size - cursor - 8) return false;
    out = {cursor + 8, bytes};
    cursor += 8 + bytes;
    return true;
}

// #270 CLUT payload: empty, or u32 table count, u32 pool words, the 32-byte records, then the pool. Every table's
// samples lie inside the pool, its unit is a normal power of two and its largest value is finite.
inline auto validCurveLuts(const std::uint8_t* payload, std::size_t bytes, std::uint32_t& count) noexcept -> bool
{
    count = 0;
    if (bytes == 0) return true;
    if (bytes < 8) return false;
    const auto tables = read32(payload);
    const auto poolWords = read32(payload + 4);
    if (tables == 0 || tables > kLbCurveLutMaxTables || poolWords > kLbCurveLutMaxWords ||
        bytes != 8 + std::size_t{tables} * kLbCurveLutRecordSize + std::size_t{poolWords} * 4)
        return false;
    for (auto index = 0u; index < tables; ++index)
    {
        const auto* record = payload + 8 + std::size_t{index} * kLbCurveLutRecordSize;
        const auto unitBits = read32(record + 8);
        const auto samples = read32(record + 16);
        const auto bits = read32(record + 20);
        const auto first = read32(record + 24);
        const auto lut = readCurveLut(payload, index);
        if (samples < kLbCurveLutMinSamples || samples > kLbCurveLutMaxSamples || !curveLutBitsValid(bits) ||
            read32(record + 28) > 1 || first > poolWords || curveLutWordCount(samples, bits, read32(record + 28) == 1) > poolWords - first ||
            (unitBits & 0x807fffffu) != 0 || (unitBits >> 23u) == 0 || (unitBits >> 23u) == 255 ||
            !std::isfinite(lut.timeMin) || !std::isfinite(lut.stepsPerSecond) || !(lut.stepsPerSecond > 0.0f) ||
            !std::isfinite(lut.bias) ||
            !std::isfinite(lut.bias + curveLutRoundToFloat(((1u << bits) - 1u) * kLbCurveLutSubSteps) * lut.unit))
            return false;
    }
    count = tables;
    return true;
}

inline auto validDescriptor(const CustomNodeDescriptor& descriptor) noexcept -> bool
{
    if (descriptor.abiVersion == 0 || descriptor.function == nullptr ||
        descriptor.inputCount > kLbCustomMaxInputs || descriptor.outputCount > kLbCustomMaxOutputs ||
        descriptor.branchCount > kLbCustomMaxBranches || !validStateAlignment(descriptor.stateAlignment) ||
        descriptor.stateBytes > (std::numeric_limits<std::size_t>::max() - descriptor.stateAlignment + 1))
        return false;
    if (descriptor.execution == CustomExecution::Parameter)
    {
        if (descriptor.outputCount < 1 || descriptor.branchCount != 0) return false;
    }
    else if (descriptor.execution == CustomExecution::Signal)
    {
        if (descriptor.outputCount != 0) return false;
    }
    else
        return false;
    for (auto input = 0u; input < descriptor.inputCount; ++input)
    {
        if (vmTypeWords(descriptor.inputTypes[input]) == 0 || descriptor.inputIsColor[input] > 1 ||
            (descriptor.inputIsColor[input] != 0 && descriptor.inputTypes[input] != kLbTypeFloat4))
            return false;
    }
    for (auto output = 0u; output < descriptor.outputCount; ++output)
    {
        if (vmTypeWords(descriptor.outputTypes[output]) == 0 || descriptor.outputIsColor[output] > 1 ||
            (descriptor.outputIsColor[output] != 0 && descriptor.outputTypes[output] != kLbTypeFloat4))
            return false;
    }
    return true;
}

inline auto resolveDescriptor(const CustomNodeDescriptor* registry, std::size_t registryCount,
                              const std::uint8_t* typeId, std::uint32_t abiVersion, bool& registeredType) noexcept
    -> const CustomNodeDescriptor*
{
    registeredType = false;
    for (auto index = std::size_t{0}; index < registryCount; ++index)
    {
        if (std::memcmp(registry[index].typeId, typeId, 16) != 0) continue;
        registeredType = true;
        if (registry[index].abiVersion == abiVersion) return &registry[index];
    }
    if (registeredType) return nullptr;
    auto builtinCount = std::size_t{0};
    auto builtins = builtinNodes(builtinCount);
    for (auto index = std::size_t{0}; index < builtinCount; ++index)
    {
        if (std::memcmp(builtins[index].typeId, typeId, 16) != 0) continue;
        registeredType = true;
        if (builtins[index].abiVersion == abiVersion) return &builtins[index];
    }
    return nullptr;
}

// Matches a TYPE record of a custom node against its descriptor.
inline auto typeMatches(const TypeRecord& type, const CustomNodeDescriptor& descriptor) noexcept -> bool
{
    auto execution = type.kind == 2 ? CustomExecution::Parameter : CustomExecution::Signal;
    if (descriptor.execution != execution || descriptor.inputCount != type.inputCount ||
        descriptor.outputCount != type.outputCount || descriptor.branchCount != type.branchCount)
        return false;
    for (auto input = 0u; input < type.inputCount; ++input)
    {
        if (descriptor.inputTypes[input] != type.inputTypes[input] ||
            (descriptor.inputIsColor[input] != 0) != (((type.inputColors >> input) & 1u) != 0))
            return false;
    }
    for (auto output = 0u; output < type.outputCount; ++output)
    {
        if (descriptor.outputTypes[output] != type.outputTypes[output] ||
            (descriptor.outputIsColor[output] != 0) != (((type.outputColors >> output) & 1u) != 0))
            return false;
    }
    return true;
}

inline auto logicalTypeMatches(const TypeRecord& type, const LogicalNodeDescriptor& descriptor) noexcept -> bool
{
    if (type.inputCount != descriptor.inputCount || type.outputCount != 1 ||
        type.branchCount != descriptor.signalBranchCount || type.inputColors != 0 || type.outputColors != 0 ||
        type.outputTypes[0] != floatTypeForWidth(descriptor.outputWidth))
        return false;
    for (auto input = 0u; input < type.inputCount; ++input)
    {
        if (type.inputTypes[input] != floatTypeForWidth(descriptor.inputWidths[input])) return false;
    }
    return true;
}

struct Areas final
{
    std::uint32_t valueWords = 0;
    std::uint32_t constantWords = 0;
};

// A source operand: a work offset or a constant offset (bit 31), with room for `words`.
inline auto validSource(const Areas& areas, std::uint32_t operand, std::uint32_t words) noexcept -> bool
{
    if ((operand & kLbConstantBit) != 0)
    {
        auto offset = operand & ~kLbConstantBit;
        return offset <= areas.constantWords && words <= areas.constantWords - offset;
    }
    return operand <= areas.valueWords && words <= areas.valueWords - operand;
}

inline auto validTarget(const Areas& areas, std::uint32_t operand, std::uint32_t words) noexcept -> bool
{
    return (operand & kLbConstantBit) == 0 && validSource(areas, operand, words);
}
} // namespace liberafx::vfx_program_detail

namespace liberafx
{
using namespace vfx_runtime_detail;
using namespace vfx_program_detail;

auto Program::load(const void* bytes, std::size_t size, Program& out, const ProfilingHooks& profiling) noexcept
    -> Result
{
    return load(bytes, size, nullptr, 0, nullptr, 0, out, profiling);
}

auto Program::load(const void* bytes, std::size_t size, const CustomNodeDescriptor* registry,
                   std::size_t registryCount, CustomNodeBinding* bindings, std::size_t bindingCount, Program& target,
                   const ProfilingHooks& profiling) noexcept -> Result
{
    if (!profiling.valid() || bytes == nullptr || size < kLbHeaderSize) return Result::InvalidArgument;
    auto data = static_cast<const std::uint8_t*>(bytes);
    if (std::memcmp(data, "LFXB", 4) != 0) return Result::InvalidBinary;
    auto version = read16(data + 4);
    if (version != formatVersions::kLbVfxProgram) return Result::UnsupportedBinary;
    auto profileScope = ProfileScope(profiling, ProfileEvent::Load);
    // Built aside: a failed load leaves `target` (and any instance using it) untouched.
    auto out = Program{};
    auto count = read32(data + 8);
    auto areas = Areas{read32(data + 12), read32(data + 16)};
    auto flags = read32(data + 20);
    if (read16(data + 6) != kLbHeaderSize || count > kLbMaxNodes ||
        areas.valueWords > kLbMaxWords || areas.constantWords > kLbMaxWords || (flags & ~1u) != 0 ||
        read32(data + 24) != 0 || read32(data + 28) != 0)
        return Result::InvalidBinary;

    auto cursor = kLbHeaderSize;
    auto nodes = Block{}, map = Block{}, code = Block{}, constants = Block{}, values = Block{},
         parameters = Block{}, types = Block{}, curves = Block{}, curveLuts = Block{};
    if (!readBlock(data, size, cursor, "NODE", nodes) || !readBlock(data, size, cursor, "SMAP", map) ||
        !readBlock(data, size, cursor, "CODE", code) || !readBlock(data, size, cursor, "CNST", constants) ||
        !readBlock(data, size, cursor, "VALS", values) || !readBlock(data, size, cursor, "PMAP", parameters) ||
        !readBlock(data, size, cursor, "TYPE", types) || !readBlock(data, size, cursor, "CURV", curves) ||
        !readBlock(data, size, cursor, "CLUT", curveLuts) ||
        nodes.bytes != std::size_t{count} * 16 || map.bytes != std::size_t{count} * kLbNodeRecordSize ||
        constants.bytes != std::size_t{areas.constantWords} * 4 || values.bytes % kLbValueRecordSize != 0 ||
        parameters.bytes % kLbParameterRecordSize != 0 || types.bytes % kLbTypeRecordSize != 0 ||
        curves.bytes % kLbCurveKeySize != 0 || curves.bytes / kLbCurveKeySize > kLbMaxCurveKeysTotal)
        return Result::InvalidBinary;
    auto layout = ProgramLayout{data, count, nodes.offset, map.offset, values.offset,
                                static_cast<std::uint32_t>(values.bytes / kLbValueRecordSize)};
    auto parameterCount = static_cast<std::uint32_t>(parameters.bytes / kLbParameterRecordSize);
    auto typeCount = static_cast<std::uint32_t>(types.bytes / kLbTypeRecordSize);
    auto curveKeyCount = static_cast<std::uint32_t>(curves.bytes / kLbCurveKeySize);
    auto curveLutCount = std::uint32_t{};
    if (!validCurveLuts(data + curveLuts.offset, curveLuts.bytes, curveLutCount)) return Result::InvalidBinary;

    // Node ids: nonzero and unique.
    for (auto index = 0u; index < count; ++index)
    {
        auto id = layoutNodeId(layout, index);
        auto empty = true;
        for (auto byte = 0u; byte < 16; ++byte) empty = empty && id[byte] == 0;
        if (empty) return Result::InvalidBinary;
        for (auto other = 0u; other < index; ++other)
        {
            if (std::memcmp(id, layoutNodeId(layout, other), 16) == 0) return Result::InvalidBinary;
        }
    }

    // Registry descriptors.
    auto hasCustomNodes = false;
    for (auto index = 0u; index < count; ++index)
    {
        auto kind = layoutNode(layout, index).kind;
        hasCustomNodes = hasCustomNodes || kind == NodeKind::CustomParameter || kind == NodeKind::CustomSignal ||
                         kind == NodeKind::Logical;
    }
    if ((hasCustomNodes &&
         (bindings == nullptr || bindingCount < count || !isAligned(bindings, alignof(CustomNodeBinding)))) ||
        (registryCount != 0 && (registry == nullptr || !isAligned(registry, alignof(CustomNodeDescriptor)))))
        return Result::InvalidArgument;
    for (auto index = std::size_t{0}; index < registryCount; ++index)
    {
        if (!validDescriptor(registry[index])) return Result::InvalidArgument;
        for (auto other = std::size_t{0}; other < index; ++other)
        {
            if (std::memcmp(registry[index].typeId, registry[other].typeId, 16) == 0 &&
                registry[index].abiVersion == registry[other].abiVersion)
                return Result::InvalidArgument;
        }
    }
    auto logicalDescriptorCount = std::size_t{0};
    auto logicalDescriptors = logicalNodes(logicalDescriptorCount);
    for (auto index = std::size_t{0}; index < logicalDescriptorCount; ++index)
    {
        if (!validLogicalDescriptor(logicalDescriptors[index])) return Result::InvalidArgument;
    }

    // Value records: ordered by node, in bounds.
    for (auto index = 0u; index < layout.valueRecordCount; ++index)
    {
        auto value = readValue(data, values.offset, index);
        auto words = vmTypeWords(value.type);
        auto raw = data + values.offset + std::size_t{index} * kLbValueRecordSize;
        if (value.node >= count || words == 0 || (value.flags & ~3u) != 0 || raw[7] != 0 ||
            ((value.flags & kLbValueFlagColor) != 0 && value.type != kLbTypeFloat4) ||
            ((value.flags & kLbValueFlagEnum) != 0 && value.type != kLbTypeInt32) ||
            !validSource(areas, value.offset, words))
            return Result::InvalidBinary;
        if (index != 0)
        {
            auto previous = readValue(data, values.offset, index - 1);
            if (previous.node > value.node || (previous.node == value.node && previous.port >= value.port))
                return Result::InvalidBinary;
        }
    }
    // Parameter records: sorted by (node, slot), constants in bounds and valid.
    for (auto index = 0u; index < parameterCount; ++index)
    {
        auto parameter = readParameter(data, parameters.offset, index);
        auto words = vmTypeWords(parameter.type);
        auto raw = data + parameters.offset + std::size_t{index} * kLbParameterRecordSize;
        if (parameter.node >= count || words == 0 || (parameter.flags & ~15u) != 0 || raw[7] != 0 ||
            parameter.offset > areas.constantWords || words > areas.constantWords - parameter.offset)
            return Result::InvalidBinary;
        if (index != 0)
        {
            auto previous = readParameter(data, parameters.offset, index - 1);
            if (previous.node > parameter.node || (previous.node == parameter.node && previous.slot >= parameter.slot))
                return Result::InvalidBinary;
        }
        // Only custom node colour inputs are range checked; a Color node holds any finite (HDR) value.
        const auto customColor = (parameter.flags & kLbParameterFlagColor) != 0 &&
            isCustomNode(readNode(data, map.offset, parameter.node).kind);
        for (auto word = 0u; word < words; ++word)
        {
            auto value = loadFloat(data + constants.offset + std::size_t{parameter.offset + word} * 4);
            if (parameter.type == kLbTypeInt32) continue;
            if (!std::isfinite(value) || (customColor && (value < 0 || (word == 3 && value > 1))) ||
                ((parameter.flags & kLbParameterFlagChannel) != 0 &&
                 !(value == 0.0f || value == 1.0f || value == 2.0f || value == 3.0f)))
                return Result::InvalidBinary;
        }
    }
    // Curve keys.
    for (auto key = 0u; key < curveKeyCount; ++key)
    {
        if (!validCurveKey(data + curves.offset + std::size_t{key} * kLbCurveKeySize)) return Result::InvalidBinary;
    }

    // Nodes and their instructions.
    auto codeCursor = std::uint32_t{0};
    auto valueCursor = std::uint32_t{0};
    auto needsSignalPayloads = false;
    for (auto index = 0u; index < count; ++index)
    {
        auto raw = data + map.offset + std::size_t{index} * kLbNodeRecordSize;
        auto node = layoutNode(layout, index);
        if (static_cast<std::uint8_t>(node.kind) >= kLbNodeKindCount || (node.flags & ~1u) != 0 ||
            read16(raw + 14) != 0)
            return Result::InvalidBinary;
        if (node.valueCount != 0)
        {
            if (node.firstValue != valueCursor || node.valueCount > layout.valueRecordCount - valueCursor)
                return Result::InvalidBinary;
            for (auto port = 0u; port < node.valueCount; ++port)
            {
                auto value = readValue(data, values.offset, valueCursor + port);
                if (value.node != index || value.port != port) return Result::InvalidBinary;
            }
            valueCursor += node.valueCount;
        }
        else if (node.firstValue != kLbNoInput)
            return Result::InvalidBinary;
        auto value0 = layoutFirstValue(layout, index);
        auto isSignal = node.kind == NodeKind::CustomSignal || node.kind == NodeKind::Logical;
        if ((!isSignal && node.branchCount != 0) || node.branchCount > kLbCustomMaxBranches ||
            ((node.flags & 1u) != 0) != (node.valueCount != 0 && (value0.flags & kLbValueFlagColor) != 0))
            return Result::InvalidBinary;
        if (node.kind == NodeKind::Alias)
        {
            if (node.code != kLbNoInput || node.valueCount == 0) return Result::InvalidBinary;
            continue;
        }
        if (node.code != codeCursor || code.bytes - codeCursor < 4) return Result::InvalidBinary;
        auto instructionBytes = data + code.offset + codeCursor;
        auto header = readInstruction(instructionBytes);
        const auto mayWait = node.kind == NodeKind::Operation || node.kind == NodeKind::CustomParameter || node.kind == NodeKind::Curve;
        if ((header.flags & ~(mayWait ? kLbInstructionForSelect : std::uint8_t{0})) != 0 || std::size_t{header.operandCount} * 4 > code.bytes - codeCursor - 4)
            return Result::InvalidBinary;
        auto operands = instructionBytes + 4;
        auto operand = [&](std::uint32_t at) noexcept { return read32(operands + std::size_t{at} * 4); };
        codeCursor += 4 + std::uint32_t{header.operandCount} * 4;
        // The node's own values must be the instruction's result (except aliases and constant-folded values).
        auto valueAt = [&](std::uint32_t port) noexcept { return readValue(data, values.offset, node.firstValue + port); };
        auto expectSystem = [&](vm::LbVmOp op, std::uint8_t operandCount, std::uint8_t type) noexcept {
            return header.op == opId(op) && header.operandCount == operandCount && node.valueCount == 1 &&
                   value0.type == type && value0.offset == operand(0) && validTarget(areas, operand(0), vmTypeWords(type));
        };
        switch (node.kind)
        {
        case NodeKind::Operation:
        case NodeKind::EnumValue:
        {
            if (header.op == 0 || header.op >= vm::kLbVmOpCount) return Result::InvalidBinary;
            const auto& info = vm::kLbVmOperations[header.op];
            if (header.operandCount != 1 + info.inputCount ||
                (node.kind == NodeKind::EnumValue && header.op != opId(vm::LbVmOp::MoveI32)))
                return Result::InvalidBinary;
            auto dst = operand(0);
            if (!validTarget(areas, dst, info.resultWords) || (info.resultWords >= 3 && dst % 4 != 0))
                return Result::InvalidBinary;
            for (auto input = 0u; input < info.inputCount; ++input)
            {
                if (!validSource(areas, operand(1 + input), vmTypeWords(static_cast<std::uint8_t>(info.inputs[input]))))
                    return Result::InvalidBinary;
            }
            for (auto port = 0u; port < node.valueCount; ++port)
            {
                auto value = valueAt(port);
                // An output that the operation does not have is a constant: Valid of a To Matrix 3x4 that cannot fail.
                if (port >= info.outputCount && (value.offset & kLbConstantBit) != 0 && vmTypeWords(value.type) != 0 &&
                    validSource(areas, value.offset, vmTypeWords(value.type)))
                    continue;
                if (port >= info.outputCount || value.type != static_cast<std::uint8_t>(info.outputs[port]) ||
                    value.offset != dst + info.outputOffsets[port])
                    return Result::InvalidBinary;
            }
            break;
        }
        case NodeKind::Time:
            if (!expectSystem(vm::LbVmOp::Time, 1, kLbTypeFloat)) return Result::InvalidBinary;
            break;
        case NodeKind::PhaseTime:
            if (!expectSystem(vm::LbVmOp::PhaseTime, 1, kLbTypeFloat)) return Result::InvalidBinary;
            break;
        case NodeKind::CurrentPhase:
            if (!expectSystem(vm::LbVmOp::CurrentPhase, 1, kLbTypeInt32)) return Result::InvalidBinary;
            break;
        case NodeKind::BranchTime:
            if (!expectSystem(vm::LbVmOp::BranchTime, 2, kLbTypeFloat) || node.guard == kLbNoInput ||
                operand(1) != node.guard)
                return Result::InvalidBinary;
            break;
        case NodeKind::Curve:
        {
            auto time = operand(1);
            auto firstKey = operand(3);
            auto keyCount = operand(4);
            // #270 operand 5: a CLUT table (then no keys), or kLbNoCurveLut to evaluate the keys.
            auto table = operand(5);
            if (!expectSystem(vm::LbVmOp::Curve, 6, kLbTypeFloat) || operand(2) != index ||
                (time != kLbNoInput && !validSource(areas, time, 1)) || keyCount > kLbMaxCurveKeysPerInstruction ||
                firstKey > curveKeyCount || keyCount > curveKeyCount - firstKey ||
                (table != kLbNoCurveLut && (table >= curveLutCount || keyCount != 0)))
                return Result::InvalidBinary;
            auto previousTime = -std::numeric_limits<double>::infinity();
            for (auto key = 0u; key < keyCount; ++key)
            {
                auto keyTime = readDouble(data + curves.offset + std::size_t{firstKey + key} * kLbCurveKeySize);
                if (keyTime <= previousTime) return Result::InvalidBinary;
                previousTime = keyTime;
            }
            break;
        }
        case NodeKind::EnumSelect:
            if (header.op != opId(vm::LbVmOp::EnumSelect) || header.operandCount != 2 || node.valueCount != 1 ||
                value0.offset != operand(0) || vmTypeWords(value0.type) > 4 ||
                !validTarget(areas, operand(0), vmTypeWords(value0.type)) || operand(1) != index)
                return Result::InvalidBinary;
            break;
        case NodeKind::CustomParameter:
        case NodeKind::CustomSignal:
        case NodeKind::Logical:
        {
            auto signal = node.kind == NodeKind::CustomSignal;
            auto op = node.kind == NodeKind::CustomParameter ? vm::LbVmOp::CallParameter
                      : signal                               ? vm::LbVmOp::CallSignal
                                                             : vm::LbVmOp::Logical;
            if (header.op != opId(op) || header.operandCount < 2 || operand(0) != index || operand(1) >= typeCount)
                return Result::InvalidBinary;
            auto type = readType(data, types.offset, operand(1));
            auto expectedKind = static_cast<std::uint8_t>(node.kind == NodeKind::CustomParameter ? 2 : signal ? 3 : 4);
            auto firstInput = signal ? 2u : 3u;
            if (type.kind != expectedKind || type.inputCount > kLbCustomMaxInputs ||
                type.outputCount > kLbCustomMaxOutputs || type.branchCount != node.branchCount ||
                header.operandCount != firstInput + type.inputCount || node.valueCount != type.outputCount ||
                read32(data + types.offset + std::size_t{operand(1)} * kLbTypeRecordSize + 52) != 0 ||
                data[types.offset + std::size_t{operand(1)} * kLbTypeRecordSize + 51] != 0)
                return Result::InvalidBinary;
            for (auto input = 0u; input < type.inputCount; ++input)
            {
                if (!validSource(areas, operand(firstInput + input), vmTypeWords(type.inputTypes[input])))
                    return Result::InvalidBinary;
            }
            auto outputWords = std::uint32_t{0};
            for (auto output = 0u; output < type.outputCount; ++output)
            {
                auto words = vmTypeWords(type.outputTypes[output]);
                if (words == 0) return Result::InvalidBinary;
                auto value = valueAt(output);
                if (value.type != type.outputTypes[output] || value.offset != operand(2) + outputWords ||
                    ((value.flags & kLbValueFlagColor) != 0) != (((type.outputColors >> output) & 1u) != 0))
                    return Result::InvalidBinary;
                outputWords += packedWords(words);
            }
            if (!signal && (!validTarget(areas, operand(2), outputWords) || operand(2) % 4 != 0))
                return Result::InvalidBinary;
            auto registeredType = false;
            if (node.kind == NodeKind::Logical)
            {
                auto descriptor = findLogicalDescriptor(type.typeId, type.abiVersion, registeredType);
                if (descriptor == nullptr) return registeredType ? Result::UnsupportedBinary : Result::UnknownCustomNode;
                if (!logicalTypeMatches(type, *descriptor)) return Result::UnsupportedBinary;
                needsSignalPayloads = needsSignalPayloads ||
                    std::memcmp(type.typeId, kLbLogicalSignalCaptureTypeId.data(), 16) == 0;
            }
            else
            {
                auto descriptor =
                    resolveDescriptor(registry, registryCount, type.typeId, type.abiVersion, registeredType);
                if (descriptor == nullptr) return registeredType ? Result::UnsupportedBinary : Result::UnknownCustomNode;
                if (!typeMatches(type, *descriptor)) return Result::UnsupportedBinary;
            }
            break;
        }
        default:
            return Result::InvalidBinary;
        }
    }
    if (codeCursor != code.bytes || valueCursor != layout.valueRecordCount) return Result::InvalidBinary;
    // Values of an alias point inside the value area or the constant pool; nothing more to check.

    // Enum branches, Game I/O, logical events.
    auto enumMetadataEnd = std::size_t{0};
    if (!validEnumBranchMetadata(layout, size, cursor, enumMetadataEnd, out.enumSelectRecordsOffset_,
                                 out.enumGuardRecordsOffset_, out.enumGuardValuesOffset_, out.enumValueCount_,
                                 out.enumSelectCount_, out.branchGuardCount_))
        return Result::InvalidBinary;
    out.enumBranchMetadataOffset_ = cursor;
    cursor = enumMetadataEnd;
    for (auto index = 0u; index < count; ++index)
    {
        auto node = layoutNode(layout, index);
        if (node.kind == NodeKind::BranchTime && node.guard >= out.branchGuardCount_) return Result::InvalidBinary;
    }
    for (auto index = 0u; index < out.enumSelectCount_; ++index)
    {
        auto record = data + out.enumSelectRecordsOffset_ + std::size_t{index} * kLbEnumSelectRecordSize;
        if (read32(record + 4) >= count || layoutFirstValue(layout, read32(record + 4)).type != kLbTypeInt32)
            return Result::InvalidBinary;
    }
    if (cursor < size && size - cursor >= 4 && std::memcmp(data + cursor, "LFIO", 4) == 0)
    {
        auto gameIoEnd = std::size_t{0};
        if (!validGameIoMetadata(layout, size, cursor, gameIoEnd)) return Result::InvalidBinary;
        out.gameIoMetadataOffset_ = cursor;
        out.gameIoPortCount_ = read16(data + cursor + 4);
        cursor = gameIoEnd;
    }
    auto logicalEnd = std::size_t{0};
    if (!validLogicalEventMetadata(layout, size, cursor, logicalEnd, out.logicalInstructionRecordsOffset_,
                                   out.logicalSignalRoutesOffset_, out.logicalInstructionCount_,
                                   out.logicalSignalRouteCount_, out.logicalQueueCapacity_) ||
        logicalEnd != size)
        return Result::InvalidBinary;
    out.logicalEventMetadataOffset_ = cursor;
    // Logical nodes: LFLE records agree with the TYPE records.
    for (auto index = 0u; index < out.logicalInstructionCount_; ++index)
    {
        auto record = data + out.logicalInstructionRecordsOffset_ + std::size_t{index} * kLbLogicalInstructionRecordSize;
        auto nodeIndex = read32(record);
        auto node = layoutNode(layout, nodeIndex);
        auto type = readType(data, types.offset, read32(data + code.offset + node.code + 8));
        if (std::memcmp(type.typeId, record + 4, 16) != 0 || type.abiVersion != read32(record + 20) ||
            type.inputCount != record[28])
            return Result::InvalidBinary;
        if (std::memcmp(type.typeId, kLbLogicalVariableSetTypeId.data(), 16) != 0) continue;
        // #359 a Set writes into the state of a variable's value, and of nothing else.
        const auto valueNode = read32(record + 24);
        if (valueNode >= count || layoutNode(layout, valueNode).kind != NodeKind::Logical ||
            std::memcmp(readType(data, types.offset, read32(data + code.offset + layoutNode(layout, valueNode).code + 8)).typeId,
                        kLbLogicalVariableValueTypeId.data(), 16) != 0)
            return Result::InvalidBinary;
    }

    // Work layout: values | constant copy | states | logical queue | payloads | branch clocks | event masks | dirty.
    // #384: one event mask per logical instruction, in the order of their records; the other nodes give no Signal.
    auto total = std::size_t{0};
    if (!alignUp(std::size_t{areas.valueWords} * 4, kLbCustomWorkAlignment, total)) return Result::InvalidBinary;
    out.valueBytes_ = total;
    out.constantsInWork_ = areas.constantWords != 0 && !isAligned(data + constants.offset, alignof(float));
    if (out.constantsInWork_)
    {
        out.constantCopyOffset_ = total;
        if (!alignUp(total + std::size_t{areas.constantWords} * 4, kLbCustomWorkAlignment, total))
            return Result::InvalidBinary;
    }
    auto statesStart = total;
    for (auto index = 0u; index < count; ++index)
    {
        auto node = layoutNode(layout, index);
        auto descriptor = static_cast<const CustomNodeDescriptor*>(nullptr);
        auto logicalDescriptor = static_cast<const LogicalNodeDescriptor*>(nullptr);
        if (node.kind == NodeKind::CustomParameter || node.kind == NodeKind::CustomSignal ||
            node.kind == NodeKind::Logical)
        {
            auto type = readType(data, types.offset, read32(data + code.offset + node.code + 8));
            auto registeredType = false;
            if (node.kind == NodeKind::Logical)
                logicalDescriptor = findLogicalDescriptor(type.typeId, type.abiVersion, registeredType);
            else
                descriptor = resolveDescriptor(registry, registryCount, type.typeId, type.abiVersion, registeredType);
        }
        auto alignment = descriptor ? descriptor->stateAlignment : logicalDescriptor ? logicalDescriptor->stateAlignment : 0;
        auto stateSize = descriptor ? descriptor->stateBytes : logicalDescriptor ? logicalDescriptor->stateBytes : 0;
        if (alignment != 0 && !alignUp(total, alignment, total)) return Result::InvalidBinary;
        if (stateSize > std::numeric_limits<std::size_t>::max() - total) return Result::InvalidBinary;
        if (bindings != nullptr && index < bindingCount)
            bindings[index] = {descriptor, total, logicalDescriptor};
        total += stateSize;
    }
    auto stackOffset = std::size_t{0};
    if (out.logicalQueueCapacity_ > std::numeric_limits<std::size_t>::max() / sizeof(LogicalQueuedSignal) ||
        !alignUp(total, alignof(LogicalQueuedSignal), stackOffset) ||
        out.logicalQueueCapacity_ * sizeof(LogicalQueuedSignal) > std::numeric_limits<std::size_t>::max() - stackOffset)
        return Result::InvalidBinary;
    total = stackOffset + out.logicalQueueCapacity_ * sizeof(LogicalQueuedSignal);
    if (needsSignalPayloads)
    {
        auto payloadOffset = std::size_t{};
        if (!alignUp(total, alignof(SignalPayload), payloadOffset) ||
            out.logicalQueueCapacity_ > (std::numeric_limits<std::size_t>::max() - payloadOffset) / sizeof(SignalPayload))
            return Result::InvalidBinary;
        out.signalPayloadQueueOffset_ = payloadOffset;
        total = payloadOffset + out.logicalQueueCapacity_ * sizeof(SignalPayload);
    }
    if (out.branchGuardCount_ != 0)
    {
        if (!alignUp(total, alignof(double), out.branchClockOffset_)) return Result::InvalidBinary;
        total = out.branchClockOffset_ + std::size_t{out.branchGuardCount_} * 24;
    }
    if (!alignUp(total, alignof(std::uint64_t), out.logicalEventMaskOffset_)) return Result::InvalidBinary;
    total = out.logicalEventMaskOffset_ + std::size_t{out.logicalInstructionCount_} * sizeof(std::uint64_t);
    out.logicalDirtyOffset_ = total;
    total += count;

    out.bytes_ = data;
    out.size_ = size;
    out.nodeCount_ = count;
    out.version_ = version;
    out.flags_ = flags;
    out.bindings_ = hasCustomNodes ? bindings : nullptr;
    out.readsPointSets_ = hasCustomNodes && std::any_of(bindings, bindings + count, [](const CustomNodeBinding& binding)
        { return cpu_particle_detail::isHostPointSetNode(binding.descriptor); });
    out.nodeIdsOffset_ = nodes.offset;
    out.nodeMapOffset_ = map.offset;
    out.codeOffset_ = code.offset;
    out.codeBytes_ = code.bytes;
    out.constantsOffset_ = constants.offset;
    out.valuesOffset_ = values.offset;
    out.parametersOffset_ = parameters.offset;
    out.typesOffset_ = types.offset;
    out.curvesOffset_ = curves.offset;
    out.curveLutsOffset_ = curveLuts.offset;
    out.curveLutCount_ = curveLutCount;
    out.valueWords_ = areas.valueWords;
    out.constantWords_ = areas.constantWords;
    out.valueRecordCount_ = layout.valueRecordCount;
    out.parameterCount_ = parameterCount;
    out.typeCount_ = typeCount;
    out.curveKeyCount_ = curveKeyCount;
    out.stateBytes_ = total - statesStart;
    out.workBytes_ = total;
    out.signalStackOffset_ = stackOffset;
    out.signalStackCapacity_ = out.logicalQueueCapacity_;
    out.logicalQueueOffset_ = stackOffset;
    out.generation_ = nextProgramGeneration.fetch_add(1, std::memory_order_relaxed);
    out.decoded_ = vfx_program_detail::decodeNodes(data, out.nodeMapOffset_, out.codeOffset_, out.valuesOffset_,
                                                     out.valueWords_, count, out.steadyNodesAt_, out.steadyNodeCount_);
    target = out;
    return Result::Ok;
}

auto Program::readGameIo(const void* bytes, std::size_t size, Program& target) noexcept -> Result
{
    if (bytes == nullptr || size < kLbHeaderSize) return Result::InvalidArgument;
    auto data = static_cast<const std::uint8_t*>(bytes);
    if (std::memcmp(data, "LFXB", 4) != 0) return Result::InvalidBinary;
    if (read16(data + 4) != formatVersions::kLbVfxProgram) return Result::UnsupportedBinary;
    const auto count = read32(data + 8);
    const auto constantWords = read32(data + 16);
    if (count > kLbMaxNodes || constantWords > kLbMaxWords) return Result::InvalidBinary;
    constexpr const char* tags[] = {"NODE", "SMAP", "CODE", "CNST", "VALS", "PMAP", "TYPE", "CURV", "CLUT"};
    auto blocks = std::array<Block, 9>{};
    auto cursor = kLbHeaderSize;
    for (auto block = 0u; block < blocks.size(); ++block)
        if (!readBlock(data, size, cursor, tags[block], blocks[block])) return Result::InvalidBinary;
    if (blocks[0].bytes != std::size_t{count} * 16 || blocks[1].bytes != std::size_t{count} * kLbNodeRecordSize ||
        blocks[3].bytes != std::size_t{constantWords} * 4 || blocks[4].bytes % kLbValueRecordSize != 0 ||
        blocks[5].bytes % kLbParameterRecordSize != 0)
        return Result::InvalidBinary;
    const auto layout = ProgramLayout{data, count, blocks[0].offset, blocks[1].offset, blocks[4].offset,
                                      static_cast<std::uint32_t>(blocks[4].bytes / kLbValueRecordSize)};
    auto out = Program{};
    auto end = std::size_t{0};
    if (!validEnumBranchMetadata(layout, size, cursor, end, out.enumSelectRecordsOffset_, out.enumGuardRecordsOffset_,
                                 out.enumGuardValuesOffset_, out.enumValueCount_, out.enumSelectCount_, out.branchGuardCount_))
        return Result::InvalidBinary;
    cursor = end;
    if (cursor < size && size - cursor >= 4 && std::memcmp(data + cursor, "LFIO", 4) == 0)
    {
        if (!validGameIoMetadata(layout, size, cursor, end)) return Result::InvalidBinary;
        out.gameIoMetadataOffset_ = cursor;
        out.gameIoPortCount_ = read16(data + cursor + 4);
    }
    out.bytes_ = data;
    out.size_ = size;
    out.nodeCount_ = count;
    out.nodeIdsOffset_ = blocks[0].offset;
    out.nodeMapOffset_ = blocks[1].offset;
    out.constantsOffset_ = blocks[3].offset;
    out.constantWords_ = constantWords;
    out.parametersOffset_ = blocks[5].offset;
    out.parameterCount_ = static_cast<std::uint32_t>(blocks[5].bytes / kLbParameterRecordSize);
    target = out;
    return Result::Ok;
}

auto Program::gameIoPort(std::size_t index, ProgramGameIoPort& out) const noexcept -> bool
{
    out = {};
    if (index >= gameIoPortCount_ || gameIoMetadataOffset_ == 0) return false;
    auto cursor = gameIoMetadataOffset_ + 8;
    constexpr auto recordSize = std::size_t{72};
    for (auto current = std::size_t{}; current < index; ++current)
        cursor += recordSize + read16(bytes_ + cursor + 68) + 1;
    auto record = bytes_ + cursor;
    auto nameLength = read16(record + 68);
    out.name = reinterpret_cast<const char*>(record + recordSize);
    std::memcpy(out.nodeId, record, 16);
    out.kind = record[64];
    out.width = record[65];
    out.isColor = record[66] & 1u;
    out.isWorld = (record[66] >> 1) & 1u;
    out.signalValue = (record[66] >> 2) & 1u;
    out.signalPosition = (record[66] >> 3) & 3u;
    out.isBool = (record[66] >> 5) & 1u;
    if (out.signalPosition == 3) out.signalPosition = 2;
    out.nodeCount = record[67];
    for (auto row = 1u; row < out.nodeCount; ++row) std::memcpy(out.additionalNodeIds[row - 1], record + row * 16, 16);
    return nameLength != 0;
}

auto Program::isPureRestartable() const noexcept -> bool
{
    if (!bytes_ || version_ != formatVersions::kLbVfxProgram || gameIoPortCount_ || enumValueCount_ ||
        enumSelectCount_ || branchGuardCount_ || logicalInstructionCount_ || logicalSignalRouteCount_)
        return false;
    for (auto index = std::uint32_t{}; index < nodeCount_; ++index)
    {
        auto node = readNode(bytes_, nodeMapOffset_, index);
        if (node.kind != NodeKind::Operation && node.kind != NodeKind::Alias && node.kind != NodeKind::Time)
            return false;
        if (node.kind == NodeKind::Operation)
        {
            auto op = readInstruction(bytes_ + codeOffset_ + node.code).op;
            const auto& info = vm::kLbVmOperations[op];
            for (auto input = 0u; input < info.inputCount; ++input)
                if (info.inputs[input] == vm::LbVmType::Int32) return false;
            for (auto output = 0u; output < info.outputCount; ++output)
                if (info.outputs[output] == vm::LbVmType::Int32) return false;
        }
    }
    return true;
}

auto Program::workBytes() const noexcept -> std::size_t { return workBytes_; }

auto Program::workAlignment() const noexcept -> std::size_t
{
    auto alignment = kLbCustomWorkAlignment;
    if (bindings_ != nullptr)
    {
        for (auto index = std::size_t{0}; index < nodeCount_; ++index)
        {
            if (bindings_[index].descriptor != nullptr)
                alignment = std::max(alignment, bindings_[index].descriptor->stateAlignment);
            if (bindings_[index].logicalDescriptor != nullptr)
                alignment = std::max(alignment, bindings_[index].logicalDescriptor->stateAlignment);
        }
    }
    return alignment;
}

// The defaults buffer holds the constant pool as float words, counted in doubles.
auto Program::parameterValueCount() const noexcept -> std::size_t { return (std::size_t{constantWords_} + 1) / 2; }

namespace vfx_program_detail
{
auto publicType(std::uint8_t vmType, bool color, bool enumValue, ValueType& out) noexcept -> Result
{
    switch (static_cast<vm::LbVmType>(vmType))
    {
    case vm::LbVmType::None: out = ValueType::None; break;
    case vm::LbVmType::Float: out = ValueType::Float; break;
    case vm::LbVmType::Float2: out = ValueType::Vector2; break;
    case vm::LbVmType::Float3: out = ValueType::Vector3; break;
    case vm::LbVmType::Float4: out = color ? ValueType::Color : ValueType::Vector4; break;
    case vm::LbVmType::Int32: out = enumValue ? ValueType::Enum : ValueType::Int32; break;
    case vm::LbVmType::Matrix3x3: out = ValueType::Matrix3x3; break;
    case vm::LbVmType::Matrix3x4: out = ValueType::Matrix3x4; break;
    case vm::LbVmType::Matrix4x4: out = ValueType::Matrix4x4; break;
    default: return Result::InvalidBinary;
    }
    return Result::Ok;
}
} // namespace vfx_program_detail

auto Program::parameterType(std::size_t nodeIndex, std::uint8_t slot, ValueType& out) const noexcept -> Result
{
    if (bytes_ == nullptr || nodeIndex >= nodeCount_) return Result::InvalidArgument;
    auto low = 0u, high = parameterCount_;
    while (low < high)
    {
        auto middle = low + (high - low) / 2;
        auto record = readParameter(bytes_, parametersOffset_, middle);
        if (record.node < nodeIndex || (record.node == nodeIndex && record.slot < slot)) low = middle + 1;
        else high = middle;
    }
    if (low == parameterCount_) return Result::InvalidArgument;
    auto record = readParameter(bytes_, parametersOffset_, low);
    if (record.node != nodeIndex || record.slot != slot) return Result::InvalidArgument;
    return vfx_program_detail::publicType(record.type, (record.flags & kLbParameterFlagColor) != 0,
                                          (record.flags & kLbParameterFlagEnum) != 0, out);
}

auto Program::valueType(std::size_t nodeIndex, ValueType& out) const noexcept -> Result
{
    if (bytes_ == nullptr || nodeIndex >= nodeCount_) return Result::InvalidArgument;
    auto layout = ProgramLayout{bytes_, nodeCount_, nodeIdsOffset_, nodeMapOffset_, valuesOffset_, valueRecordCount_};
    auto value = layoutFirstValue(layout, static_cast<std::uint32_t>(nodeIndex));
    return vfx_program_detail::publicType(value.type, (value.flags & kLbValueFlagColor) != 0,
                                          (value.flags & kLbValueFlagEnum) != 0, out);
}

auto Program::valueSlotType(std::size_t nodeIndex, std::uint8_t port, std::uint8_t& vmType) const noexcept -> Result
{
    if (bytes_ == nullptr || nodeIndex >= nodeCount_) return Result::InvalidArgument;
    auto node = readNode(bytes_, nodeMapOffset_, static_cast<std::uint32_t>(nodeIndex));
    if (port >= node.valueCount) return Result::InvalidArgument;
    vmType = readValue(bytes_, valuesOffset_, node.firstValue + port).type;
    return Result::Ok;
}

auto Program::defaultsAlignment() const noexcept -> std::size_t { return alignof(double); }

} // namespace liberafx
