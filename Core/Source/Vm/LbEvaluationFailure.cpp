// #445: which node gave an error. An instance notes the node on the way out of an error (Instance::failed), and the nodes
// around it are looked up when somebody asks, so an effect without an error pays nothing.
#include "LbVfxRuntimeInternal.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace liberafx::evaluation_failure_detail
{
using namespace vfx_runtime_detail;

// The most ids one answer has.
inline constexpr std::size_t kLbMostNodes = 64;

struct Found final
{
    std::array<std::uint32_t, kLbMostNodes> nodes{};
    std::size_t count = 0, most = 0;

    void add(std::uint32_t node) noexcept
    {
        const auto end = nodes.begin() + static_cast<std::ptrdiff_t>(count);
        if (count < most && std::find(nodes.begin(), end, node) == end) nodes[count++] = node;
    }
};
} // namespace liberafx::evaluation_failure_detail

namespace liberafx
{
using namespace vfx_runtime_detail;

auto Instance::failed(std::uint32_t nodeIndex, Result error) noexcept -> Result
{
    failedNode_ = nodeIndex;
    failedResult_ = error;
    return error;
}

auto Program::nodesAround(std::uint32_t nodeIndex, std::uint8_t (*out)[16], std::size_t capacity) const noexcept -> std::size_t
{
    if (bytes_ == nullptr || out == nullptr || nodeIndex >= nodeCount_) return 0;
    auto found = evaluation_failure_detail::Found{};
    found.most = std::min(capacity, evaluation_failure_detail::kLbMostNodes);
    // Who made the value that `reader` finds at the operand: values may take the same words in turn, so the last one before
    // the reader counts.
    const auto producer = [&](std::uint32_t operand, std::uint32_t reader) noexcept {
        auto owner = kLbNoInput;
        if ((operand & kLbConstantBit) != 0) return owner;
        for (auto record = 0u; record < valueRecordCount_; ++record)
        {
            const auto value = readValue(bytes_, valuesOffset_, record);
            if ((value.offset & kLbConstantBit) == 0 && operand >= value.offset &&
                operand < value.offset + vmTypeWords(value.type) && value.node < reader &&
                (owner == kLbNoInput || value.node > owner) &&
                readNode(bytes_, nodeMapOffset_, value.node).kind != NodeKind::Alias)
                owner = value.node;
        }
        return owner;
    };
    const auto eachSource = [&](std::uint32_t node, auto&& visit) noexcept {
        const auto record = readNode(bytes_, nodeMapOffset_, node);
        if (record.kind == NodeKind::Alias)
        {
            if (record.valueCount != 0) visit(producer(readValue(bytes_, valuesOffset_, record.firstValue).offset, node));
            return;
        }
        if (record.kind == NodeKind::EnumSelect)
        {
            for (auto index = 0u; index < enumSelectCount_; ++index)
            {
                const auto* select = bytes_ + enumSelectRecordsOffset_ + std::size_t{index} * kLbEnumSelectRecordSize;
                if (read32(select) != node) continue;
                visit(read32(select + 4));
                visit(read32(select + 8));
                const auto* cases = bytes_ + enumBranchMetadataOffset_ + read32(select + 32);
                for (auto item = 0u; item < select[29]; ++item)
                    visit(read32(cases + std::size_t{item} * kLbEnumCaseRecordSize + 4));
            }
            return;
        }
        const auto calls = record.kind == NodeKind::CustomParameter || record.kind == NodeKind::CustomSignal ||
                           record.kind == NodeKind::Logical;
        const auto computes = record.kind == NodeKind::Operation || record.kind == NodeKind::EnumValue;
        if (!calls && !computes && record.kind != NodeKind::Curve) return;
        const auto* instruction = bytes_ + codeOffset_ + record.code;
        const auto operands = record.kind == NodeKind::Curve ? 2u : std::uint32_t{readInstruction(instruction).operandCount};
        // A Signal node has no output word before its inputs (Instance::callCustom).
        for (auto at = record.kind == NodeKind::CustomSignal ? 2u : calls ? 3u : 1u; at < operands; ++at)
            visit(producer(read32(instruction + 4 + std::size_t{at} * 4), node));
    };

    found.add(nodeIndex);
    for (auto index = std::size_t{}; index < found.count; ++index)
    {
        // What stands for the same value first: the author's node may have become one with this one.
        for (const auto aliases : {true, false})
            for (auto node = found.nodes[index] + 1; node < nodeCount_; ++node)
            {
                if ((readNode(bytes_, nodeMapOffset_, node).kind == NodeKind::Alias) != aliases) continue;
                eachSource(node, [&](std::uint32_t source) noexcept { if (source == found.nodes[index]) found.add(node); });
            }
    }
    for (auto index = std::size_t{}; index < found.count; ++index)
        eachSource(found.nodes[index], [&](std::uint32_t source) noexcept { if (source < nodeCount_) found.add(source); });
    for (auto index = std::size_t{}; index < found.count; ++index)
        std::memcpy(out[index], bytes_ + nodeIdsOffset_ + std::size_t{found.nodes[index]} * 16, 16);
    return found.count;
}
} // namespace liberafx
