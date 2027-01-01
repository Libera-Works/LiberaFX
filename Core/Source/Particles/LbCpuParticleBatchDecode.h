#pragma once
// Decoding a typed VM program into batch columns (#144 stage 4), shared by the CPU particle batch plan
// (LbCpuParticleBatch.cpp) and the batched Render Graph evaluation (#151, RenderGraph/LbRenderGraphBatch.cpp).
#include "LbCpuParticleBatchPlan.h"
#include "../Vm/LbVfxProgramAccess.h"
#include "../Vm/LbVfxRuntimeValueInternal.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace liberafx::cpu_particle_batch_detail {
using namespace vfx_runtime_detail;

constexpr auto kLbNoColumn = std::uint32_t{0xffffffffu};

// Maps program value words to plan columns in program order (distribution builds reuse words: liveness).
struct ColumnMap final {
    const ProgramView& view;
    cpu_particle_detail::ParticleBatchPlan& plan;
    std::vector<std::uint32_t> words;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> constants;
    // Constant words [first, end) that bound stage inputs overwrite every step (System::refreshBatchInputs).
    std::vector<std::pair<std::uint32_t, std::uint32_t>> uniformWords;

    auto uniform(std::uint32_t offset, std::uint32_t count) const noexcept -> bool
    {
        for (const auto& range : uniformWords)
            if (offset < range.second && range.first < offset + count) return true;
        return false;
    }

    // The first column of a source of `count` words; false when it is not one contiguous defined value.
    auto source(std::uint32_t operand, std::uint32_t count, std::uint32_t& column) -> bool
    {
        if ((operand & kLbConstantBit) != 0)
        {
            const auto offset = operand & ~kLbConstantBit;
            if (offset > view.constantWords || count > view.constantWords - offset) return false;
            const auto key = (std::uint64_t{offset} << 8) | count;
            for (const auto& entry : constants)
            {
                if (entry.first == key)
                {
                    column = entry.second;
                    return true;
                }
            }
            float buffer[16]{};
            if (count > 16) return false;
            for (auto word = 0u; word < count; ++word) buffer[word] = view.constantWord(offset + word);
            if (!plan.constant(buffer, count, column)) return false;
            constants.emplace_back(key, column);
            // The whole column is refreshed: words outside the bound range keep their program value.
            if (uniform(offset, count))
                for (auto word = 0u; word < count; ++word) plan.uniforms.push_back({column + word, offset + word});
            return true;
        }
        if (operand > words.size() || count > words.size() - operand) return false;
        column = words[operand];
        if (column == kLbNoColumn) return false;
        for (auto word = 1u; word < count; ++word)
        {
            if (words[operand + word] != column + word) return false;
        }
        return true;
    }
    // Fresh columns for a result of `count` words written at program word `target`. A step therefore never writes what it reads.
    auto define(std::uint32_t target, std::uint32_t count, std::uint32_t& column) -> bool
    {
        if (target > words.size() || count > words.size() - target || !plan.allocate(count, column)) return false;
        for (auto word = 0u; word < count; ++word) words[target + word] = column + word;
        return true;
    }
};

inline auto operands(const ProgramView& view, const NodeRecord& node, std::uint32_t* out, std::uint8_t& count) noexcept -> std::uint16_t
{
    const auto* instruction = view.bytes + view.code + node.code;
    const auto header = readInstruction(instruction);
    count = header.operandCount;
    std::memcpy(out, instruction + 4, std::size_t{count} * 4);
    return header.op;
}

// #359: the bit kLbInstructionForSelect of the node's instruction.
inline auto readForSelect(const ProgramView& view, const NodeRecord& node) noexcept -> bool
{
    return node.code != kLbNoInput && (readInstruction(view.bytes + view.code + node.code).flags & kLbInstructionForSelect) != 0;
}

// The packed defaults of a custom call, as Instance::gatherInputs builds them.
inline void callConstants(const ProgramView& view, std::uint32_t node, const CustomNodeDescriptor& descriptor,
    const std::uint32_t* sources, std::vector<float>& out)
{
    auto offset = std::uint32_t{0};
    auto packed = std::vector<float>(std::size_t{descriptor.inputCount} * 16, 0.0f);
    for (auto input = 0u; input < descriptor.inputCount; ++input)
    {
        const auto words = vmTypeWords(descriptor.inputTypes[input]);
        auto parameter = ParameterRecord{};
        if (view.findParameter(node, static_cast<std::uint8_t>(input), parameter))
        {
            const auto count = std::min(words, vmTypeWords(parameter.type));
            for (auto word = 0u; word < count; ++word) packed[offset + word] = view.constantWord(parameter.offset + word);
        }
        else if ((sources[input] & kLbConstantBit) != 0)
        {
            for (auto word = 0u; word < words; ++word) packed[offset + word] = view.constantWord((sources[input] & ~kLbConstantBit) + word);
        }
        offset += packedWords(words);
    }
    packed.resize(std::max<std::size_t>(offset, 1));
    out.insert(out.end(), packed.begin(), packed.end());
}

inline auto outputWords(const CustomNodeDescriptor& descriptor) noexcept -> std::uint32_t
{
    auto words = std::uint32_t{0};
    for (auto output = 0u; output < descriptor.outputCount; ++output) words += packedWords(vmTypeWords(descriptor.outputTypes[output]));
    return words;
}
} // namespace liberafx::cpu_particle_batch_detail
