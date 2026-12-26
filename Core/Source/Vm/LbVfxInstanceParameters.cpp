// Instance values and parameters: binding, validation, reads and writes (PMAP, #144).
#include "LbVfxRuntimeInternal.h"
#include "LbValueRules.h"

#include <new>
#include <vector>

namespace liberafx::vfx_parameters_detail
{
using namespace vfx_runtime_detail;

inline auto findNodeIndex(const std::uint8_t* bytes, std::size_t idsOffset, std::uint32_t count,
                          const std::uint8_t* nodeId, std::uint32_t& out) noexcept -> bool
{
    for (auto index = 0u; index < count; ++index)
    {
        if (std::memcmp(bytes + idsOffset + std::size_t{index} * 16, nodeId, 16) == 0)
        {
            out = index;
            return true;
        }
    }
    return false;
}
} // namespace liberafx::vfx_parameters_detail

namespace liberafx
{
using namespace vfx_runtime_detail;
using namespace vfx_parameters_detail;

auto Instance::bindValue(const std::uint8_t nodeId[16], ValueHandle& out) const noexcept -> Result
{
    auto profileScope = ProfileScope(extras().profiling, ProfileEvent::Bind, kLbNoProfileNode, extras().profiling.accessors);
    if (program_ == nullptr || nodeId == nullptr) return Result::InvalidArgument;
    auto index = std::uint32_t{};
    if (!findNodeIndex(program_->bytes_, program_->nodeIdsOffset_, program_->nodeCount_, nodeId, index))
        return Result::NodeNotFound;
    auto node = readNode(program_->bytes_, program_->nodeMapOffset_, index);
    if (node.kind == NodeKind::CustomSignal || node.valueCount == 0) return Result::InvalidValueType;
    auto words = vmTypeWords(readValue(program_->bytes_, program_->valuesOffset_, node.firstValue).type);
    if (words > 4) return Result::InvalidValueType;
    out = {program_, generation_, program_->generation_, index, static_cast<std::uint8_t>(words)};
    return Result::Ok;
}

auto Instance::bindParameter(const std::uint8_t nodeId[16], std::uint8_t inputSlot, std::uint8_t component,
                             ParameterHandle& out) const noexcept -> Result
{
    auto profileScope = ProfileScope(extras().profiling, ProfileEvent::Bind, kLbNoProfileNode, extras().profiling.accessors);
    if (program_ == nullptr || nodeId == nullptr) return Result::InvalidArgument;
    auto index = std::uint32_t{};
    if (!findNodeIndex(program_->bytes_, program_->nodeIdsOffset_, program_->nodeCount_, nodeId, index))
        return Result::NodeNotFound;
    auto record = std::uint32_t{};
    if (findParameter(index, inputSlot, record) != Result::Ok) return Result::InvalidValueType;
    auto parameter = readParameter(program_->bytes_, program_->parametersOffset_, record);
    if (component >= vmTypeWords(parameter.type)) return Result::InvalidValueType;
    out = {program_, generation_, program_->generation_, index, inputSlot, component};
    return Result::Ok;
}

auto Instance::validateParameter(const Program& program, const std::uint8_t nodeId[16], std::uint8_t inputSlot,
                                 std::uint8_t component, bool isInt32, std::int32_t intValue,
                                 double floatValue) noexcept -> Result
{
    if (program.bytes_ == nullptr || nodeId == nullptr) return Result::InvalidArgument;
    try
    {
        auto defaults = std::vector<double>(std::max<std::size_t>(1, program.parameterValueCount()));
        auto probe = Instance{};
        probe.program_ = &program;
        probe.defaults_ = defaults.data();
        probe.generation_ = 1;
        auto handle = ParameterHandle{};
        auto result = probe.bindParameter(nodeId, inputSlot, component, handle);
        if (result != Result::Ok) return result;
        return isInt32 ? probe.setParameterInt32(handle, intValue) : probe.setParameter(handle, floatValue);
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

auto Instance::defaultParameter(const Program& program, const std::uint8_t nodeId[16], std::uint8_t inputSlot,
                                std::uint8_t component, double& out) noexcept -> Result
{
    if (program.bytes_ == nullptr || nodeId == nullptr) return Result::InvalidArgument;
    auto probe = Instance{};
    probe.program_ = &program;
    probe.generation_ = 1;
    auto handle = ParameterHandle{};
    auto result = probe.bindParameter(nodeId, inputSlot, component, handle);
    return result == Result::Ok ? probe.parameter(handle, out) : result;
}

auto Instance::bindSignal(const std::uint8_t nodeId[16], SignalHandle& out) const noexcept -> Result
{
    auto profileScope = ProfileScope(extras().profiling, ProfileEvent::Bind, kLbNoProfileNode, extras().profiling.accessors);
    if (program_ == nullptr || nodeId == nullptr) return Result::InvalidArgument;
    auto index = std::uint32_t{};
    if (!findNodeIndex(program_->bytes_, program_->nodeIdsOffset_, program_->nodeCount_, nodeId, index))
        return Result::NodeNotFound;
    if (readNode(program_->bytes_, program_->nodeMapOffset_, index).kind != NodeKind::CustomSignal)
        return Result::InvalidValueType;
    out = {program_, generation_, program_->generation_, index};
    return Result::Ok;
}

auto Instance::value(const ValueHandle& handle, double out[4]) const noexcept -> Result
{
    auto profileScope = ProfileScope(extras().profiling, ProfileEvent::ReadValue, handle.nodeIndex, extras().profiling.accessors);
    if (out == nullptr) return Result::InvalidArgument;
    if (program_ == nullptr || handle.programIdentity != program_ || handle.generation != generation_ ||
        handle.programGeneration != program_->generation_ || handle.nodeIndex >= program_->nodeCount_ ||
        handle.componentCount == 0 || handle.componentCount > 4)
        return Result::InvalidHandle;
    auto node = readNode(program_->bytes_, program_->nodeMapOffset_, handle.nodeIndex);
    if (node.kind == NodeKind::CustomSignal || node.valueCount == 0) return Result::InvalidHandle;
    auto record = readValue(program_->bytes_, program_->valuesOffset_, node.firstValue);
    if (handle.componentCount != vmTypeWords(record.type)) return Result::InvalidHandle;
    auto status = result();
    if (status != Result::Ok) return status;
    auto words = operandPointer(record.offset);
    for (auto lane = 0u; lane < 4; ++lane)
        out[lane] = lane < handle.componentCount ? wordToDouble(words[lane], record.type) : 0.0;
    if (wrongValues_)
        for (auto lane = 0u; lane < 4; ++lane) out[lane] = std::isfinite(out[lane]) ? out[lane] : 0.0;
    return Result::Ok;
}

auto Program::followsInCall(const std::uint8_t (*sources)[16], std::size_t count, const std::uint8_t node[16],
                            bool& out) const -> Result
{
    out = false;
    auto index = std::uint32_t{};
    if (node && !findNodeIndex(bytes_, nodeIdsOffset_, nodeCount_, node, index)) return Result::NodeNotFound;
    if (node && readNode(bytes_, nodeMapOffset_, index).kind == NodeKind::Alias)
    {
        // An alias has the words of the node it stands for.
        const auto words = readValue(bytes_, valuesOffset_, readNode(bytes_, nodeMapOffset_, index).firstValue).offset;
        for (auto owner = std::uint32_t{}; owner < nodeCount_; ++owner)
        {
            const auto candidate = readNode(bytes_, nodeMapOffset_, owner);
            if (candidate.kind != NodeKind::Alias && candidate.valueCount != 0 && (words & kLbConstantBit) == 0 &&
                readValue(bytes_, valuesOffset_, candidate.firstValue).offset == words)
            {
                index = owner;
                break;
            }
        }
    }
    auto marks = std::array<bool, kLbMaxNodes>{};
    for (auto source = std::size_t{}; source < count; ++source)
    {
        auto at = std::uint32_t{};
        if (!findNodeIndex(bytes_, nodeIdsOffset_, nodeCount_, sources[source], at)) return Result::NodeNotFound;
        marks[at] = true;
    }
    const auto result = markPureDependents(marks.data(), nullptr);
    out = node && marks[index];
    return result;
}

auto Instance::overrideValue(const ValueHandle& handle, const double* in) noexcept -> Result
{
    if (const auto written = writeValue(handle, in); written != Result::Ok) return written;
    // Pure nodes that read it (Value x 2 into a Spawn Input) see this value too, as after a Capture Signal Value.
    (reinterpret_cast<std::uint8_t*>(work_) + program_->logicalDirtyOffset_)[handle.nodeIndex] = 1;
    return refreshDirtyPure();
}

auto Instance::following(const ValueHandle* handles, std::size_t count, bool* out) const noexcept -> Result
{
    static_assert(kLbFollowing == kLbMaxNodes);
    if (program_ == nullptr || handles == nullptr || out == nullptr) return Result::InvalidArgument;
    std::fill_n(out, program_->nodeCount_, false);
    for (auto index = std::size_t{}; index < count; ++index)
    {
        if (handles[index].programIdentity != program_ || handles[index].programGeneration != program_->generation_ ||
            handles[index].nodeIndex >= program_->nodeCount_)
            return Result::InvalidHandle;
        out[handles[index].nodeIndex] = true;
    }
    if (const auto marked = program_->markPureDependents(out, nullptr, true); marked != Result::Ok) return marked;
    if ((program_->flags_ & 1u) == 0) return Result::Ok;
    // Recycled words: every pure value again, in order (refreshDirtyPure). evaluate leaves closed branches alone.
    for (auto index = 0u; index < program_->nodeCount_; ++index)
    {
        const auto kind = readNode(program_->bytes_, program_->nodeMapOffset_, index).kind;
        out[index] = out[index] || kind == NodeKind::Operation || kind == NodeKind::EnumValue || kind == NodeKind::Curve;
    }
    return Result::Ok;
}

auto Instance::refreshFollowing(const bool* following) noexcept -> Result
{
    if (following == nullptr || program_ == nullptr) return Result::InvalidArgument;
    if (dispatching_ || phase_.load(std::memory_order_acquire) == Phase::Running) return Result::Busy;
    return evaluate(true, following);
}

auto Instance::writeValue(const ValueHandle& handle, const double* in) noexcept -> Result
{
    if (in == nullptr) return Result::InvalidArgument;
    if (dispatching_ || phase_.load(std::memory_order_acquire) == Phase::Running) return Result::Busy;
    if (program_ == nullptr || handle.programIdentity != program_ || handle.generation != generation_ ||
        handle.programGeneration != program_->generation_ || handle.nodeIndex >= program_->nodeCount_ ||
        handle.componentCount == 0 || handle.componentCount > 4)
        return Result::InvalidHandle;
    auto node = readNode(program_->bytes_, program_->nodeMapOffset_, handle.nodeIndex);
    if (node.kind == NodeKind::CustomSignal || node.valueCount == 0) return Result::InvalidHandle;
    auto record = readValue(program_->bytes_, program_->valuesOffset_, node.firstValue);
    if (handle.componentCount != vmTypeWords(record.type) || record.type == kLbTypeInt32 ||
        (record.offset & kLbConstantBit) != 0)
        return Result::InvalidHandle;
    auto words = values() + record.offset;
    constantsChanged_ = true; // #297: the words may be a constant node's; the next evaluation writes them again
    for (auto lane = 0u; lane < handle.componentCount; ++lane)
    {
        const auto word = static_cast<float>(in[lane]);
        if (!std::isfinite(word)) return Result::NonFinite;
        words[lane] = word;
    }
    return Result::Ok;
}

auto Instance::valueInt32(const ValueHandle& handle, std::int32_t& out) const noexcept -> Result
{
    auto values = std::array<double, 4>{};
    auto status = value(handle, values.data());
    if (status != Result::Ok) return status;
    auto type = ValueType::None;
    status = program_->valueType(handle.nodeIndex, type);
    if (status != Result::Ok) return status;
    if ((type != ValueType::Int32 && type != ValueType::Enum) || handle.componentCount != 1)
        return Result::InvalidValueType;
    return int32FromDouble(values[0], out);
}

auto Instance::parameter(const ParameterHandle& handle, double& out) const noexcept -> Result
{
    auto profileScope = ProfileScope(extras().profiling, ProfileEvent::ReadParameter, handle.nodeIndex, extras().profiling.accessors);
    if (phase_.load(std::memory_order_acquire) == Phase::Running) return Result::Busy;
    if (program_ == nullptr || handle.programIdentity != program_ || handle.generation != generation_ ||
        handle.programGeneration != program_->generation_ || handle.nodeIndex >= program_->nodeCount_)
        return Result::InvalidHandle;
    auto record = std::uint32_t{};
    if (findParameter(handle.nodeIndex, handle.inputSlot, record) != Result::Ok) return Result::InvalidHandle;
    auto parameter = readParameter(program_->bytes_, program_->parametersOffset_, record);
    if (handle.component >= vmTypeWords(parameter.type)) return Result::InvalidHandle;
    const auto offset = parameter.offset + handle.component;
    // Without work it is the probe of defaultParameter: the value in the program, whatever the instances read.
    auto word = work_ != nullptr ? *constantWords(offset)
                                 : loadFloat(program_->bytes_ + program_->constantsOffset_ + std::size_t{offset} * 4);
    out = wordToDouble(word, parameter.type);
    return Result::Ok;
}

auto Instance::setParameter(const ParameterHandle& handle, double value) noexcept -> Result
{
    auto profileScope = ProfileScope(extras().profiling, ProfileEvent::WriteParameter, handle.nodeIndex, extras().profiling.accessors);
    if (dispatching_ || phase_.load(std::memory_order_acquire) == Phase::Running) return Result::Busy;
    if (program_ == nullptr || (defaults_ == nullptr && !program_->sharesConstants()) || handle.programIdentity != program_ ||
        handle.generation != generation_ || handle.programGeneration != program_->generation_ ||
        handle.nodeIndex >= program_->nodeCount_)
        return Result::InvalidHandle;
    if (!std::isfinite(value)) return Result::NonFinite;
    auto record = std::uint32_t{};
    if (findParameter(handle.nodeIndex, handle.inputSlot, record) != Result::Ok) return Result::InvalidHandle;
    auto parameter = readParameter(program_->bytes_, program_->parametersOffset_, record);
    if (handle.component >= vmTypeWords(parameter.type)) return Result::InvalidHandle;
    const auto write = [&](float word) noexcept -> Result {
        auto* target = parameterWords(parameter.offset + handle.component);
        if (target == nullptr) return Result::InsufficientWork;
        *target = word;
        constantsChanged_ = true;
        return Result::Ok;
    };
    if (parameter.type == kLbTypeInt32)
    {
        if (!validInt32(value)) return Result::InvalidValueType;
        return write(intToWord(static_cast<std::int32_t>(value)));
    }
    // Only custom node colour inputs are range checked (as before #144): a Color node, such as a Render Graph's
    // particle colour input, takes any finite (HDR) value.
    const auto customColor = (parameter.flags & kLbParameterFlagColor) != 0 &&
        isCustomNode(readNode(program_->bytes_, program_->nodeMapOffset_, handle.nodeIndex).kind);
    if ((customColor && (value < 0 || (handle.component == 3 && value > 1))) ||
        ((parameter.flags & kLbParameterFlagChannel) != 0 &&
         (value < 0 || value >= 4 || std::floor(value) != value)))
        return Result::InvalidValueType;
    auto word = static_cast<float>(value);
    if (!std::isfinite(word)) return Result::NonFinite;
    return write(word);
}

auto Instance::setParameterInt32(const ParameterHandle& handle, std::int32_t value) noexcept -> Result
{
    auto currentValue = 0.0;
    auto status = parameter(handle, currentValue);
    if (status != Result::Ok) return status;
    auto record = std::uint32_t{};
    if (findParameter(handle.nodeIndex, handle.inputSlot, record) != Result::Ok) return Result::InvalidValueType;
    if (readParameter(program_->bytes_, program_->parametersOffset_, record).type != kLbTypeInt32)
        return Result::InvalidValueType;
    return setParameter(handle, static_cast<double>(value));
}

auto Instance::setParameter(const std::uint8_t nodeId[16], std::uint8_t inputSlot, std::uint8_t component,
                            double value) noexcept -> Result
{
    auto profileScope = ProfileScope(extras().profiling, ProfileEvent::WriteParameter, kLbNoProfileNode, extras().profiling.accessors);
    if (dispatching_ || phase_.load(std::memory_order_acquire) == Phase::Running) return Result::Busy;
    if (program_ == nullptr || (defaults_ == nullptr && !program_->sharesConstants()) || nodeId == nullptr || inputSlot >= kLbCustomMaxInputs)
        return Result::InvalidArgument;
    if (!std::isfinite(value)) return Result::NonFinite;
    auto handle = ParameterHandle{};
    auto status = bindParameter(nodeId, inputSlot, component, handle);
    if (status != Result::Ok) return status;
    status = setParameter(handle, value);
    return status == Result::InvalidHandle ? Result::InvalidValueType : status;
}

auto Instance::value(const std::uint8_t nodeId[16], double& out) const noexcept -> Result
{
    auto components = std::array<double, 4>{};
    auto count = std::uint8_t{};
    auto status = valueComponents(nodeId, components.data(), count);
    if (status == Result::Ok)
    {
        if (count != 1) return Result::InvalidValueType;
        out = components[0];
    }
    return status;
}

auto Instance::valueComponents(const std::uint8_t nodeId[16], double out[4], std::uint8_t& componentCount,
                               std::uint8_t port) const noexcept -> Result
{
    auto source = ValueSource{};
    return valueComponents(nodeId, port, source, out, componentCount);
}

auto Instance::valueComponents(const std::uint8_t nodeId[16], std::uint8_t port, ValueSource& source, double out[4],
                               std::uint8_t& componentCount) const noexcept -> Result
{
    auto profileScope = ProfileScope(extras().profiling, ProfileEvent::ReadValue, kLbNoProfileNode, extras().profiling.accessors);
    if (nodeId == nullptr) return Result::InvalidArgument;
    if (const auto status = result(); status != Result::Ok) return status;
    if (source.programGeneration != program_->generation_)
        if (const auto status = findValue(nodeId, port, source); status != Result::Ok) return status;
    if (source.words > 4) return Result::InvalidValueType;
    const auto* words = operandPointer(source.operand);
    for (auto lane = 0u; lane < 4; ++lane) out[lane] = lane < source.words ? wordToDouble(words[lane], source.type) : 0.0;
    if (wrongValues_)
        for (auto lane = 0u; lane < 4; ++lane) out[lane] = std::isfinite(out[lane]) ? out[lane] : 0.0;
    componentCount = source.words;
    return Result::Ok;
}

auto Instance::findValue(const std::uint8_t nodeId[16], std::uint8_t port, ValueSource& out) const noexcept -> Result
{
    auto index = std::uint32_t{};
    if (!findNodeIndex(program_->bytes_, program_->nodeIdsOffset_, program_->nodeCount_, nodeId, index))
        return Result::NodeNotFound;
    const auto node = readNode(program_->bytes_, program_->nodeMapOffset_, index);
    if (node.kind == NodeKind::CustomSignal || port >= node.valueCount) return Result::InvalidValueType;
    const auto record = readValue(program_->bytes_, program_->valuesOffset_, node.firstValue + port);
    out = {program_->generation_, record.offset, record.type, static_cast<std::uint8_t>(vmTypeWords(record.type))};
    return Result::Ok;
}

auto Instance::valueWords(const std::uint8_t nodeId[16], std::uint8_t port, std::uint8_t& vmType, float out[16],
                          std::uint8_t& wordCount) const noexcept -> Result
{
    auto profileScope = ProfileScope(extras().profiling, ProfileEvent::ReadValue, kLbNoProfileNode, extras().profiling.accessors);
    if (nodeId == nullptr || out == nullptr) return Result::InvalidArgument;
    auto status = result();
    if (status != Result::Ok) return status;
    auto source = ValueSource{};
    status = findValue(nodeId, port, source);
    if (status != Result::Ok) return status;
    vmType = source.type;
    wordCount = source.words;
    std::memcpy(out, operandPointer(source.operand), std::size_t{wordCount} * sizeof(float));
    if (wrongValues_ && vmType != kLbTypeInt32) value_rules::leave(out, wordCount);
    return Result::Ok;
}

auto Instance::bindUnconnectedParameter(const std::uint8_t nodeId[16], std::uint8_t inputSlot,
                                        std::uint8_t component, ParameterHandle& out) const noexcept -> Result
{
    if (program_ == nullptr || inputSlot >= kLbCustomMaxInputs) return Result::InvalidArgument;
    auto status = bindParameter(nodeId, inputSlot, component, out);
    if (status != Result::Ok) return status;
    auto record = std::uint32_t{};
    if (findParameter(out.nodeIndex, inputSlot, record) != Result::Ok) return Result::InvalidValueType;
    if ((readParameter(program_->bytes_, program_->parametersOffset_, record).flags & kLbParameterFlagConnected) != 0)
        return Result::InvalidValueType;
    return Result::Ok;
}

auto Instance::setUnconnectedParameter(const std::uint8_t nodeId[16], std::uint8_t inputSlot, std::uint8_t component,
                                       double value) noexcept -> Result
{
    if (program_ == nullptr || inputSlot >= kLbCustomMaxInputs) return Result::InvalidArgument;
    auto handle = ParameterHandle{};
    auto status = bindParameter(nodeId, inputSlot, component, handle);
    if (status != Result::Ok) return status;
    auto record = std::uint32_t{};
    if (findParameter(handle.nodeIndex, inputSlot, record) != Result::Ok) return Result::InvalidValueType;
    if ((readParameter(program_->bytes_, program_->parametersOffset_, record).flags & kLbParameterFlagConnected) != 0)
        return Result::InvalidValueType;
    return setParameter(handle, value);
}
} // namespace liberafx
