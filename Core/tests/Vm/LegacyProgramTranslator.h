#pragma once

// Tests only. Many native tests describe their programs in the earlier fixed 256-byte record layout (one record per
// node: opcode, widths, two inline inputs or four custom inputs, inline double defaults). The runtime reads only the
// typed layout (docs/design/bytecode.md), so this helper rewrites such a description into it, node for node: node indices,
// LFEB, LFIO and LFLE stay as they are. Every value gets its own words (no liveness sharing).

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Vm/LbVmOperations.generated.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace runtime_test_fixture {
namespace legacy_program_detail {
using liberafx::vm::LbVmOp;

constexpr auto kLbNone = std::uint32_t{0xffffffffu};
constexpr auto kLbConstant = std::uint32_t{0x80000000u};
constexpr auto kLbRecordBytes = std::size_t{256};

inline auto get32(const std::uint8_t* bytes) noexcept -> std::uint32_t
{
    return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
}

inline auto getDouble(const std::uint8_t* bytes) noexcept -> double
{
    auto value = 0.0;
    std::memcpy(&value, bytes, 8);
    return value;
}

inline void append32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    for (auto byte = 0u; byte < 4; ++byte) out.push_back(static_cast<std::uint8_t>(value >> (byte * 8)));
}

inline auto words(std::uint8_t type) noexcept -> std::uint32_t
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

inline auto align(std::uint32_t cursor, std::uint8_t type) noexcept -> std::uint32_t
{
    auto step = words(type) >= 3 ? 4u : words(type) == 2 ? 2u : 1u;
    return (cursor + step - 1) / step * step;
}

struct Value final
{
    std::uint8_t type = 0;
    std::uint8_t flags = 0; // 1 Color, 2 Enum
    std::uint32_t offset = 0;
};

struct Parameter final
{
    std::uint8_t slot = 0;
    std::uint8_t type = 0;
    std::uint8_t flags = 0;
    std::uint32_t offset = 0;
};

struct Node final
{
    std::uint8_t kind = 0;
    std::uint16_t guard = 0xffff;
    std::uint8_t branchCount = 0;
    std::vector<Value> values;
    std::vector<Parameter> parameters;
    std::vector<std::uint32_t> code; // word 0 = header
};

struct Writer final
{
    std::vector<std::uint32_t> constants;
    std::uint32_t valueWords = 0;

    auto value(std::uint8_t type) -> std::uint32_t
    {
        valueWords = align(valueWords, type);
        auto offset = valueWords;
        valueWords += words(type);
        return offset;
    }

    auto values(std::uint32_t count) -> std::uint32_t
    {
        valueWords = (valueWords + 3) / 4 * 4;
        auto offset = valueWords;
        valueWords += count;
        return offset;
    }

    // A constant of `type` from up to four legacy doubles; Int32 stores its integer bits.
    auto constant(std::uint8_t type, const double* lanes) -> std::uint32_t
    {
        auto offset = align(static_cast<std::uint32_t>(constants.size()), type);
        constants.resize(offset + words(type), 0);
        for (auto lane = 0u; lane < words(type) && lane < 4; ++lane)
        {
            auto word = std::uint32_t{};
            if (type == 5)
            {
                auto integer = static_cast<std::int32_t>(lanes[lane]);
                std::memcpy(&word, &integer, 4);
            }
            else
            {
                auto single = static_cast<float>(lanes[lane]);
                std::memcpy(&word, &single, 4);
            }
            constants[offset + lane] = word;
        }
        return offset;
    }
};

inline auto header(LbVmOp op, std::size_t operandCount) -> std::uint32_t
{
    return static_cast<std::uint32_t>(op) | (static_cast<std::uint32_t>(operandCount) << 24);
}

inline auto floatType(std::uint32_t width) -> std::uint8_t
{
    if (width < 1 || width > 4) throw std::runtime_error("Legacy program: bad width.");
    return static_cast<std::uint8_t>(width);
}

// Legacy LFTY ids: 1 Float, 2 Int32, 3 Vector2, 4 Vector3, 5 Vector4, 6 Color, 7 Enum.
inline auto fromLegacyType(std::uint8_t legacy, std::uint8_t& flags) -> std::uint8_t
{
    flags = 0;
    switch (legacy)
    {
    case 1: return 1;
    case 2: return 5;
    case 3: return 2;
    case 4: return 3;
    case 5: return 4;
    case 6: flags = 1; return 4;
    case 7: flags = 2; return 5;
    default: throw std::runtime_error("Legacy program: unknown value type.");
    }
}

inline auto moveFor(std::uint8_t type) -> LbVmOp
{
    switch (type)
    {
    case 1: return LbVmOp::MoveF1;
    case 2: return LbVmOp::MoveF2;
    case 3: return LbVmOp::MoveF3;
    case 4: return LbVmOp::MoveF4;
    case 5: return LbVmOp::MoveI32;
    default: throw std::runtime_error("Legacy program: no move for type.");
    }
}

inline auto arithmeticFor(unsigned operation, std::uint8_t type) -> LbVmOp
{
    static constexpr LbVmOp table[4][5] = {
        {LbVmOp::AddF1, LbVmOp::AddF2, LbVmOp::AddF3, LbVmOp::AddF4, LbVmOp::AddI32},
        {LbVmOp::SubtractF1, LbVmOp::SubtractF2, LbVmOp::SubtractF3, LbVmOp::SubtractF4, LbVmOp::SubtractI32},
        {LbVmOp::MultiplyF1, LbVmOp::MultiplyF2, LbVmOp::MultiplyF3, LbVmOp::MultiplyF4, LbVmOp::MultiplyI32},
        {LbVmOp::DivideF1, LbVmOp::DivideF2, LbVmOp::DivideF3, LbVmOp::DivideF4, LbVmOp::DivideI32}};
    return table[operation][type - 1];
}

inline auto findDescriptor(const std::uint8_t* typeId, std::uint32_t abi, const liberafx::CustomNodeDescriptor* registry,
                           std::size_t registryCount) -> const liberafx::CustomNodeDescriptor*
{
    for (auto index = std::size_t{}; index < registryCount; ++index)
        if (std::memcmp(registry[index].typeId, typeId, 16) == 0) return &registry[index];
    auto count = std::size_t{};
    auto builtins = liberafx::builtinNodes(count);
    for (auto index = std::size_t{}; index < count; ++index)
        if (std::memcmp(builtins[index].typeId, typeId, 16) == 0 && builtins[index].abiVersion == abi)
            return &builtins[index];
    for (auto index = std::size_t{}; index < count; ++index)
        if (std::memcmp(builtins[index].typeId, typeId, 16) == 0) return &builtins[index];
    return nullptr;
}

inline auto findLogical(const std::uint8_t* typeId) -> const liberafx::LogicalNodeDescriptor*
{
    auto count = std::size_t{};
    auto logical = liberafx::logicalNodes(count);
    for (auto index = std::size_t{}; index < count; ++index)
        if (std::memcmp(logical[index].typeId, typeId, 16) == 0) return &logical[index];
    return nullptr;
}
} // namespace legacy_program_detail

// `legacy` is a complete legacy description: 16-byte header ("LFXB", version, count at 8), count × 256-byte records,
// curve keys, extra Signal routes, LFEB, optional LFIO, LFLE, LFTY.
inline auto translateLegacyProgram(const std::vector<std::uint8_t>& legacy,
                                   const liberafx::CustomNodeDescriptor* registry = nullptr,
                                   std::size_t registryCount = 0) -> std::vector<std::uint8_t>
{
    using namespace legacy_program_detail;
    if (legacy.size() < 16 || std::memcmp(legacy.data(), "LFXB", 4) != 0)
        throw std::runtime_error("Legacy program: bad header.");
    const auto count = get32(legacy.data() + 8);
    const auto recordsEnd = 16 + std::size_t{count} * kLbRecordBytes;
    const auto typeTableBytes = 8 + std::size_t{count} * 8;
    if (legacy.size() < recordsEnd + typeTableBytes ||
        std::memcmp(legacy.data() + legacy.size() - typeTableBytes, "LFTY", 4) != 0)
        throw std::runtime_error("Legacy program: missing LFTY.");
    const auto* typeTable = legacy.data() + legacy.size() - typeTableBytes + 8;
    auto record = [&](std::uint32_t index) { return legacy.data() + 16 + std::size_t{index} * kLbRecordBytes; };

    auto curveBytes = std::size_t{};
    auto routeBytes = std::size_t{};
    for (auto index = 0u; index < count; ++index)
    {
        auto current = record(index);
        if (current[16] == 42) curveBytes += std::size_t{get32(current + 228)} * 40;
        if (current[16] == 41 || current[16] == 47)
            for (auto branch = 0u; branch < 4; ++branch) routeBytes += std::size_t{get32(current + 228 + branch * 8)} * 4;
    }
    const auto curvesOffset = recordsEnd;
    const auto metadataOffset = recordsEnd + curveBytes + routeBytes;
    const auto metadataEnd = legacy.size() - typeTableBytes;
    if (metadataOffset > metadataEnd) throw std::runtime_error("Legacy program: truncated.");

    auto writer = Writer{};
    auto nodes = std::vector<Node>(count);
    struct TypeKey final
    {
        std::array<std::uint8_t, 56> bytes{};
    };
    auto types = std::vector<TypeKey>{};
    auto addType = [&](const TypeKey& type) -> std::uint32_t {
        for (auto index = std::size_t{}; index < types.size(); ++index)
            if (types[index].bytes == type.bytes) return static_cast<std::uint32_t>(index);
        types.push_back(type);
        return static_cast<std::uint32_t>(types.size() - 1);
    };
    // A legacy source (node, selected lane) as an operand. A Break node's lanes are its values.
    auto source = [&](std::uint32_t node, std::uint8_t lane) -> std::uint32_t {
        if (node >= count || nodes[node].values.empty()) throw std::runtime_error("Legacy program: bad source.");
        auto opcode = record(node)[16];
        if (opcode >= 26 && opcode <= 28) return nodes[node].values.at(lane).offset;
        return nodes[node].values.front().offset;
    };
    // An input: the source when connected, otherwise a constant registered in PMAP under `slot`.
    auto input = [&](Node& node, std::uint32_t sourceNode, std::uint8_t lane, std::uint8_t slot, std::uint8_t type,
                     std::uint8_t flags, const std::uint8_t* defaults, bool parameter = true) -> std::uint32_t {
        double lanes[4];
        for (auto component = 0u; component < 4; ++component) lanes[component] = getDouble(defaults + component * 8);
        auto constant = writer.constant(type, lanes);
        if (parameter)
            node.parameters.push_back(
                {slot, type, static_cast<std::uint8_t>(flags | (sourceNode != kLbNone ? 2 : 0)), constant});
        return sourceNode != kLbNone ? source(sourceNode, lane) : (constant | kLbConstant);
    };

    for (auto index = 0u; index < count; ++index)
    {
        auto current = record(index);
        auto& node = nodes[index];
        const auto opcode = current[16];
        const auto width = current[17];
        auto valueFlags = std::uint8_t{};
        auto legacyType = typeTable[std::size_t{index} * 8];
        auto outputType = legacyType == 0 ? std::uint8_t{0} : fromLegacyType(legacyType, valueFlags);
        auto custom = opcode == 40 || opcode == 41 || opcode == 47;
        auto guard = get32(current + (custom ? 44 : 112));
        node.guard = guard == kLbNone ? std::uint16_t{0xffff} : static_cast<std::uint16_t>(guard);
        auto a = get32(current + 24), b = get32(current + 28);
        auto colorFlag = [&](unsigned bit) { return static_cast<std::uint8_t>((current[20] >> bit) & 1); };
        auto single = [&](LbVmOp op, std::uint8_t type, std::uint8_t flags) {
            node.kind = 0;
            auto dst = writer.value(type);
            node.values.push_back({type, flags, dst});
            node.code.insert(node.code.begin(), {header(op, 0), dst});
            return dst;
        };
        auto finish = [&]() {
            if (node.code.empty()) return;
            node.code[0] = header(static_cast<LbVmOp>(node.code[0] & 0xffff), node.code.size() - 1);
        };
        if (opcode == 1 || (opcode >= 7 && opcode <= 10) || opcode == 38 || opcode == 39 || opcode == 48)
        {
            auto inputType = opcode == 48 ? std::uint8_t{5} : outputType;
            auto inputFlags = colorFlag(1);
            single(moveFor(outputType), outputType, valueFlags);
            node.code.push_back(input(node, a, current[21], 0, inputType, inputFlags, current + 32));
        }
        else if (opcode == 2)
        {
            single(LbVmOp::Time, 1, 0);
            node.kind = 11;
        }
        else if ((opcode >= 3 && opcode <= 22) || (opcode >= 49 && opcode <= 52))
        {
            auto operation = opcode >= 49 ? opcode - 49u : (opcode - 3u) % 4u;
            single(arithmeticFor(operation, outputType), outputType, valueFlags);
            node.code.push_back(input(node, a, current[21], 0, outputType, colorFlag(1), current + 32));
            node.code.push_back(input(node, b, current[22], 1, outputType, colorFlag(2), current + 64));
        }
        else if (opcode >= 23 && opcode <= 25)
        {
            single(outputType == 2 ? LbVmOp::BroadcastF2 : outputType == 3 ? LbVmOp::BroadcastF3 : LbVmOp::BroadcastF4,
                   outputType, valueFlags);
            node.code.push_back(input(node, a, current[21], 0, 1, 0, current + 32));
        }
        else if (opcode >= 26 && opcode <= 28)
        {
            // Break: an alias whose ports are the lanes of its input.
            node.kind = 1;
            auto base = input(node, a, current[21], 0, floatType(width), 0, current + 32);
            for (auto lane = 0u; lane < width; ++lane) node.values.push_back({1, 0, base + lane});
        }
        else if (opcode >= 29 && opcode <= 34)
        {
            static constexpr std::uint8_t from[] = {2, 2, 3, 3, 4, 4};
            static constexpr LbVmOp ops[] = {LbVmOp::ExtendF2F3,   LbVmOp::ExtendF2F4,   LbVmOp::TruncateF3F2,
                                             LbVmOp::ExtendF3F4,   LbVmOp::TruncateF4F2, LbVmOp::TruncateF4F3};
            auto op = ops[opcode - 29];
            auto extend = op == LbVmOp::ExtendF2F3 || op == LbVmOp::ExtendF2F4 || op == LbVmOp::ExtendF3F4;
            single(op, outputType, valueFlags);
            node.code.push_back(input(node, a, current[21], 0, from[opcode - 29], 0, current + 32, !extend));
            if (extend)
            {
                double fill[4] = {getDouble(current + 32), 0, 0, 0};
                auto constant = writer.constant(1, fill);
                node.parameters.push_back({0, 1, 0, constant});
                node.code.push_back(constant | kLbConstant);
            }
        }
        else if (opcode >= 35 && opcode <= 37)
        {
            static constexpr LbVmOp ops[] = {LbVmOp::MaskF2, LbVmOp::MaskF3, LbVmOp::MaskF4};
            single(ops[opcode - 35], outputType, valueFlags);
            node.code.push_back(input(node, a, current[21], 0, 4, 0, current + 32, false));
            double channels[4];
            for (auto lane = 0u; lane < 4; ++lane) channels[lane] = getDouble(current + 32 + lane * 8);
            auto constant = writer.constant(outputType, channels);
            node.parameters.push_back({0, outputType, 8, constant});
            node.code.push_back(constant | kLbConstant);
        }
        else if (opcode == 53 || opcode == 54)
        {
            single(opcode == 53 ? LbVmOp::FloatToInt32 : LbVmOp::Int32ToFloat, outputType, valueFlags);
            node.code.push_back(input(node, a, current[21], 0, opcode == 53 ? 1 : 5, 0, current + 32));
        }
        else if (opcode == 43)
        {
            single(LbVmOp::MoveI32, 5, 2);
            node.kind = 6;
            node.code.push_back(input(node, a, current[21], 0, 5, 4, current + 32));
        }
        else if (opcode == 44)
        {
            single(LbVmOp::EnumSelect, outputType, valueFlags);
            node.kind = 7;
            node.code.push_back(index);
        }
        else if (opcode == 45)
        {
            single(LbVmOp::BranchTime, 1, 0);
            node.kind = 8;
            node.code.push_back(get32(current + 112));
        }
        else if (opcode == 55)
        {
            single(LbVmOp::CurrentPhase, 5, 2);
            node.kind = 9;
        }
        else if (opcode == 56)
        {
            single(LbVmOp::PhaseTime, 1, 0);
            node.kind = 10;
        }
        else if (opcode == 42)
        {
            single(LbVmOp::Curve, 1, 0);
            node.kind = 5;
            node.code.push_back(a == kLbNone ? kLbNone : source(a, current[21]));
            node.code.push_back(index);
            node.code.push_back(get32(current + 224) / 40);
            node.code.push_back(get32(current + 228));
            node.code.push_back(0xffffffffu); // #270: no curve table; the keys
        }
        else if (custom)
        {
            auto type = TypeKey{};
            std::memcpy(type.bytes.data(), current + 24, 20);
            const auto inputCount = current[18];
            // The record holds four inputs (connections at 48, defaults at 80); see CustomNodeProgramFixture.h.
            if (inputCount > 4) throw std::runtime_error("Legacy program: more than four custom inputs.");
            auto inputTypes = std::array<std::uint8_t, 4>{};
            auto inputColors = std::array<std::uint8_t, 4>{};
            if (opcode == 47)
            {
                auto descriptor = findLogical(current + 24);
                if (!descriptor) throw std::runtime_error("Legacy program: unknown logical node.");
                node.kind = 4;
                type.bytes[20] = 4;
                type.bytes[22] = 1;
                type.bytes[40] = floatType(descriptor->outputWidth);
                for (auto slot = 0u; slot < inputCount; ++slot) inputTypes[slot] = floatType(descriptor->inputWidths[slot]);
            }
            else
            {
                auto descriptor = findDescriptor(current + 24, get32(current + 40), registry, registryCount);
                node.kind = opcode == 40 ? 2 : 3;
                type.bytes[20] = opcode == 40 ? 2 : 3;
                if (descriptor)
                {
                    type.bytes[22] = opcode == 40 ? descriptor->outputCount : 0;
                    for (auto output = 0u; output < type.bytes[22]; ++output)
                    {
                        type.bytes[40 + output] = descriptor->outputTypes[output];
                        type.bytes[50] |=
                            static_cast<std::uint8_t>((descriptor->outputIsColor[output] ? 1u : 0u) << output);
                    }
                    for (auto slot = 0u; slot < inputCount; ++slot)
                    {
                        inputTypes[slot] = descriptor->inputTypes[slot];
                        inputColors[slot] = descriptor->inputIsColor[slot];
                    }
                }
                else
                {
                    // No descriptor at hand: the legacy LFTY record gives one output and the input types.
                    type.bytes[22] = opcode == 40 ? 1 : 0;
                    if (opcode == 40)
                    {
                        type.bytes[40] = outputType;
                        type.bytes[50] = static_cast<std::uint8_t>(valueFlags & 1u);
                    }
                    for (auto slot = 0u; slot < inputCount; ++slot)
                    {
                        auto flags = std::uint8_t{};
                        inputTypes[slot] = fromLegacyType(typeTable[std::size_t{index} * 8 + 2 + slot], flags);
                        inputColors[slot] = static_cast<std::uint8_t>(flags & 1u);
                    }
                }
            }
            type.bytes[21] = inputCount;
            type.bytes[23] = current[19];
            node.branchCount = current[19];
            auto colorMask = 0u;
            for (auto slot = 0u; slot < inputCount; ++slot)
            {
                type.bytes[24 + slot] = inputTypes[slot];
                colorMask |= (inputColors[slot] ? 1u : 0u) << slot;
            }
            type.bytes[48] = static_cast<std::uint8_t>(colorMask);
            auto typeIndex = addType(type);
            auto op = opcode == 40 ? LbVmOp::CallParameter : opcode == 41 ? LbVmOp::CallSignal : LbVmOp::Logical;
            node.code = {header(op, 0), index, typeIndex};
            if (opcode != 41)
            {
                auto outputWords = 0u;
                for (auto output = 0u; output < type.bytes[22]; ++output)
                    outputWords += (words(type.bytes[40 + output]) + 3) / 4 * 4;
                auto dst = writer.values(outputWords);
                node.code.push_back(dst);
                auto cursor = dst;
                for (auto output = 0u; output < type.bytes[22]; ++output)
                {
                    auto color = static_cast<std::uint8_t>((type.bytes[50] >> output) & 1u);
                    node.values.push_back({type.bytes[40 + output], color, cursor});
                    cursor += (words(type.bytes[40 + output]) + 3) / 4 * 4;
                }
            }
            for (auto slot = 0u; slot < inputCount; ++slot)
            {
                auto in = current + 48 + slot * 8;
                node.code.push_back(input(node, get32(in), in[5], static_cast<std::uint8_t>(slot), inputTypes[slot],
                                          inputColors[slot], current + 80 + slot * 32));
            }
        }
        else
        {
            throw std::runtime_error("Legacy program: unsupported opcode.");
        }
        finish();
    }

    // Emit.
    auto out = std::vector<std::uint8_t>{};
    out.insert(out.end(), {'L', 'F', 'X', 'B', 1, 0, 32, 0});
    append32(out, count);
    append32(out, writer.valueWords);
    append32(out, static_cast<std::uint32_t>(writer.constants.size()));
    out.resize(out.size() + 12, 0);
    auto block = [&](const char* tag, const std::vector<std::uint8_t>& payload) {
        out.insert(out.end(), tag, tag + 4);
        append32(out, static_cast<std::uint32_t>(payload.size()));
        out.insert(out.end(), payload.begin(), payload.end());
    };
    auto ids = std::vector<std::uint8_t>{};
    auto map = std::vector<std::uint8_t>{};
    auto code = std::vector<std::uint8_t>{};
    auto values = std::vector<std::uint8_t>{};
    auto parameters = std::vector<std::uint8_t>{};
    auto valueCount = 0u;
    for (auto index = 0u; index < count; ++index)
    {
        const auto& node = nodes[index];
        ids.insert(ids.end(), record(index), record(index) + 16);
        append32(map, node.kind == 1 ? kLbNone : static_cast<std::uint32_t>(code.size()));
        append32(map, node.values.empty() ? kLbNone : valueCount);
        map.push_back(static_cast<std::uint8_t>(node.values.size()));
        map.push_back(node.kind);
        map.push_back(!node.values.empty() && (node.values.front().flags & 1) != 0 ? 1 : 0);
        map.push_back(node.branchCount);
        map.push_back(static_cast<std::uint8_t>(node.guard));
        map.push_back(static_cast<std::uint8_t>(node.guard >> 8));
        map.push_back(0);
        map.push_back(0);
        if (node.kind != 1)
            for (auto word : node.code) append32(code, word);
        for (auto port = 0u; port < node.values.size(); ++port)
        {
            append32(values, index);
            values.insert(values.end(), {static_cast<std::uint8_t>(port), node.values[port].type, node.values[port].flags, 0});
            append32(values, node.values[port].offset);
        }
        valueCount += static_cast<std::uint32_t>(node.values.size());
        auto sorted = node.parameters;
        for (auto i = 0u; i < sorted.size(); ++i)
            for (auto j = i + 1; j < sorted.size(); ++j)
                if (sorted[j].slot < sorted[i].slot) std::swap(sorted[i], sorted[j]);
        for (const auto& parameter : sorted)
        {
            append32(parameters, index);
            parameters.insert(parameters.end(), {parameter.slot, parameter.type, parameter.flags, 0});
            append32(parameters, parameter.offset);
        }
    }
    auto constants = std::vector<std::uint8_t>{};
    for (auto word : writer.constants) append32(constants, word);
    auto typeBytes = std::vector<std::uint8_t>{};
    for (const auto& type : types) typeBytes.insert(typeBytes.end(), type.bytes.begin(), type.bytes.end());
    block("NODE", ids);
    block("SMAP", map);
    block("CODE", code);
    block("CNST", constants);
    block("VALS", values);
    block("PMAP", parameters);
    block("TYPE", typeBytes);
    block("CURV", std::vector<std::uint8_t>(legacy.begin() + static_cast<std::ptrdiff_t>(curvesOffset),
                                            legacy.begin() + static_cast<std::ptrdiff_t>(curvesOffset + curveBytes)));
    block("CLUT", {});
    out.insert(out.end(), legacy.begin() + static_cast<std::ptrdiff_t>(metadataOffset),
               legacy.begin() + static_cast<std::ptrdiff_t>(metadataEnd));
    return out;
}
} // namespace runtime_test_fixture
