// #384: the inputs of a program that every instance has for itself, and the constants that all of them read together.
// Program::giveInputs names the first; their words lie at the end of each instance's work. The decoded operands
// (Program::decoded_) point there, so the node loop reads them as it reads any value. The bytes of the program stay as they
// are: who reads those (Signals, the debugger, the report of a failure) goes through Instance::constantWords.
#include "LbVfxProgramInputsInternal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>

namespace liberafx::vfx_program_inputs_detail
{
using namespace vfx_runtime_detail;

inline auto end(const OwnInputs::Run& run) noexcept -> std::uint32_t { return run.at + run.words; }

// Visits each operand of a node that names words to read, with their number: visit(operand's place, words).
template <typename Visit>
void eachSource(const Program& program, const DecodedNode& node, const Visit& visit) noexcept
{
    if (node.kind == NodeKind::Operation || node.kind == NodeKind::EnumValue)
    {
        const auto& info = vm::kLbVmOperations[node.op];
        for (auto input = 0u; input < info.inputCount; ++input)
            visit(1 + input, vmTypeWords(static_cast<std::uint8_t>(info.inputs[input])));
    }
    else if (node.kind == NodeKind::Curve)
    {
        if (node.operands[1] != kLbNoInput) visit(1u, 1u);
    }
    else if (node.kind == NodeKind::CustomParameter || node.kind == NodeKind::Logical)
    {
        const auto type = ProgramAccess::typeOf(program, node.code);
        for (auto input = 0u; input < type.inputCount; ++input) visit(3 + input, vmTypeWords(type.inputTypes[input]));
    }
}

// Whether words read together are all an instance's own, or none of them is.
inline auto whole(const std::vector<OwnInputs::Run>& runs, std::uint32_t at, std::uint32_t words) noexcept -> bool
{
    return std::all_of(runs.begin(), runs.end(), [&](const auto& run) {
        return at + words <= run.at || at >= end(run) || (at >= run.at && at + words <= end(run));
    });
}
} // namespace liberafx::vfx_program_inputs_detail

namespace liberafx
{
using namespace vfx_runtime_detail;
using namespace vfx_program_inputs_detail;

auto Program::giveInputs(const std::uint8_t (*nodes)[16], std::size_t count) noexcept -> Result
{
    if (bytes_ == nullptr || (nodes == nullptr && count != 0)) return Result::InvalidArgument;
    if (ownInputs_ != nullptr) return Result::Busy;
    // Without the decoded table or with constants that lie crooked, every instance keeps a copy of all of them.
    if (decoded_ == nullptr || constantsInWork_) return Result::Ok;
    try
    {
        auto own = std::make_shared<OwnInputs>();
        for (auto record = std::uint32_t{}; record < parameterCount_; ++record)
        {
            const auto parameter = readParameter(bytes_, parametersOffset_, record);
            const auto* id = bytes_ + nodeIdsOffset_ + std::size_t{parameter.node} * 16;
            if (parameter.slot == 0 && (parameter.flags & kLbParameterFlagConnected) == 0 &&
                std::any_of(nodes, nodes + count, [&](const auto& node) { return std::memcmp(node, id, 16) == 0; }))
                own->runs.push_back({parameter.offset, vmTypeWords(parameter.type), 0});
        }
        auto& runs = own->runs;
        std::sort(runs.begin(), runs.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
        runs.erase(std::unique(runs.begin(), runs.end(), [](const auto& a, const auto& b) { return a.at == b.at && a.words == b.words; }),
                   runs.end());
        for (auto next = std::size_t{1}; next < runs.size(); ++next)
            if (runs[next].at < end(runs[next - 1])) return Result::Ok; // never made by the converter
        for (auto record = std::uint32_t{}; record < parameterCount_; ++record)
        {
            const auto parameter = readParameter(bytes_, parametersOffset_, record);
            if (!whole(runs, parameter.offset, vmTypeWords(parameter.type))) return Result::Ok;
        }
        for (auto record = std::uint32_t{}; record < valueRecordCount_; ++record)
        {
            const auto value = readValue(bytes_, valuesOffset_, record);
            if ((value.offset & kLbConstantBit) != 0 && !whole(runs, value.offset & ~kLbConstantBit, vmTypeWords(value.type)))
                return Result::Ok;
        }

        const auto first = (workBytes_ + sizeof(float) - 1) / sizeof(float);
        if (first + constantWords_ >= kLbConstantBit) return Result::Ok;
        own->first = static_cast<std::uint32_t>(first);
        for (auto& run : runs)
        {
            run.value = own->first + own->words;
            own->words += run.words;
        }

        const auto tableWords = steadyNodesAt_ + steadyNodeCount_;
        auto table = std::shared_ptr<std::uint32_t[]>(new std::uint32_t[tableWords]);
        std::copy_n(decoded_.get(), tableWords, table.get());
        auto fits = true;
        for (auto index = std::uint32_t{}; index < nodeCount_; ++index)
        {
            const auto node = decodedNode(decoded_.get(), index);
            if (node.operandCount == 0) continue;
            auto* operands = table.get() + (node.operands - decoded_.get());
            eachSource(*this, node, [&](std::uint32_t operand, std::uint32_t words) {
                const auto source = operands[operand];
                if ((source & kLbConstantBit) == 0) return;
                const auto at = source & ~kLbConstantBit;
                fits = fits && whole(runs, at, words);
                if (const auto value = own->valueOf(at); value != kLbNoInput) operands[operand] = value;
            });
        }
        if (!fits) return Result::Ok;
        workBytes_ = (first + own->words) * sizeof(float);
        decoded_ = std::move(table);
        ownInputs_ = std::move(own);
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

auto Program::sharedConstants() const noexcept -> const float*
{
    return groupConstants_ != nullptr ? groupConstants_.get() : reinterpret_cast<const float*>(bytes_ + constantsOffset_);
}

auto Program::makeConstants(const ProgramInputValue* inputs, std::size_t count, std::shared_ptr<float[]>& out) const noexcept -> Result
{
    if (bytes_ == nullptr || (inputs == nullptr && count != 0)) return Result::InvalidArgument;
    auto made = std::shared_ptr<float[]>{};
    if (count == 0)
    {
        out.swap(made);
        return Result::Ok;
    }
    try
    {
        made = std::shared_ptr<float[]>(new float[std::max<std::size_t>(1, constantWords_)]);
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
    std::memcpy(made.get(), bytes_ + constantsOffset_, std::size_t{constantWords_} * sizeof(float));
    for (auto input = std::size_t{}; input < count; ++input)
    {
        const auto& item = inputs[input];
        const auto slot = static_cast<std::uint8_t>(item.inputSlot), component = static_cast<std::uint8_t>(item.component);
        if (item.inputSlot > 255 || item.component > 255) return Result::InvalidArgument;
        const auto valid = Instance::validateParameter(*this, item.nodeId.data(), slot, component, item.isInt32, item.intValue, item.floatValue);
        if (valid != Result::Ok) return valid;
        for (auto record = std::uint32_t{}; record < parameterCount_; ++record)
        {
            const auto parameter = readParameter(bytes_, parametersOffset_, record);
            if (parameter.slot != slot || std::memcmp(bytes_ + nodeIdsOffset_ + std::size_t{parameter.node} * 16, item.nodeId.data(), 16) != 0)
                continue;
            const auto number = item.isInt32 ? static_cast<double>(item.intValue) : item.floatValue;
            made[parameter.offset + component] = parameter.type == kLbTypeInt32 ? intToWord(static_cast<std::int32_t>(number))
                                                                                : static_cast<float>(number);
            break;
        }
    }
    out.swap(made);
    return Result::Ok;
}

auto Instance::constantWords(std::uint32_t offset) const noexcept -> const float*
{
    const auto* own = program_->ownInputs_.get();
    const auto value = own != nullptr ? own->valueOf(offset) : kLbNoInput;
    return value != kLbNoInput ? values() + value : constantBase() + offset;
}

// The place a parameter is written to. An input that the program does not give to its instances: this instance gets a copy of
// all constants, once, and keeps it until it ends or starts again. Null: no memory for it.
auto Instance::parameterWords(std::uint32_t offset) noexcept -> float*
{
    const auto* own = program_->ownInputs_.get();
    if (own == nullptr || work_ == nullptr) return reinterpret_cast<float*>(defaults_) + offset; // no work: a probe
    if (const auto value = own->valueOf(offset); value != kLbNoInput) return values() + value;
    if (defaults_ == nullptr)
    {
        auto* extra = makeExtras();
        if (extra == nullptr) return nullptr;
        extra->constants.reset(new (std::nothrow) double[program_->parameterValueCount()]);
        if (extra->constants == nullptr) return nullptr;
        std::memcpy(extra->constants.get(), program_->sharedConstants(), std::size_t{program_->constantWords_} * sizeof(float));
        defaults_ = extra->constants.get();
    }
    return reinterpret_cast<float*>(defaults_) + offset;
}

auto Instance::followInput(const ParameterHandle& handle, double value) noexcept -> Result
{
    if (program_ == nullptr || !program_->sharesConstants()) return setParameter(handle, value);
    if (dispatching_ || phase_.load(std::memory_order_acquire) == Phase::Running) return Result::Busy;
    auto record = std::uint32_t{};
    if (handle.programIdentity != program_ || handle.generation != generation_ || handle.programGeneration != program_->generation_ ||
        findParameter(handle.nodeIndex, handle.inputSlot, record) != Result::Ok)
        return Result::InvalidHandle;
    const auto parameter = readParameter(program_->bytes_, program_->parametersOffset_, record);
    if (defaults_ != nullptr || program_->ownInputs_->valueOf(parameter.offset) != kLbNoInput) return setParameter(handle, value);
    constantsChanged_ = true;
    return Result::Ok;
}
} // namespace liberafx
