// Include inside namespace liberafx, after the instruction decoding helpers.
// These methods capture operands already selected by the evaluator. They must
// never follow graph links recursively or call into descriptors themselves.

// The node that produced the value at a work offset (0xffffffff for a constant or an unknown source).
auto Instance::sourceNodeOf(std::uint32_t operand) const noexcept -> std::uint32_t
{
    if ((operand & kLbConstantBit) != 0) return kLbNoInput;
    for (auto record = 0u; record < program_->valueRecordCount_; ++record)
    {
        auto value = readValue(program_->bytes_, program_->valuesOffset_, record);
        if ((value.offset & kLbConstantBit) != 0 || operand < value.offset ||
            operand >= value.offset + vmTypeWords(value.type))
            continue;
        if (readNode(program_->bytes_, program_->nodeMapOffset_, value.node).kind != NodeKind::Alias)
            return value.node;
    }
    return kLbNoInput;
}

inline void captureDebugValue(DebugInputValue& value, const float* words, std::uint8_t type, std::uint8_t flags) noexcept
{
    value.width = static_cast<std::uint8_t>(vmTypeWords(type));
    value.kind = type == kLbTypeInt32 ? DebugValueKind::Int32
                 : (flags & kLbValueFlagColor) != 0 && type == kLbTypeFloat4 ? DebugValueKind::Color
                                                                          : DebugValueKind::Numeric;
    for (auto word = 0u; word < value.width; ++word)
        value.components[word] = type == kLbTypeInt32 ? static_cast<double>(wordToInt(words[word]))
                                                      : static_cast<double>(words[word]);
}

auto Instance::debugOperands(std::uint32_t index, const std::uint32_t* sources, const std::uint8_t* types,
    const std::uint8_t* flags, std::size_t count, const std::uint8_t* signalSource) noexcept -> Result
{
    if (!extras().debugging.beforeNode) return Result::Ok;
    auto inputs = std::array<DebugInputValue, kLbCustomMaxInputs>{};
    count = std::min(count, inputs.size());
    for (auto slot = std::size_t{}; slot < count; ++slot)
    {
        auto& value = inputs[slot];
        value.slot = static_cast<std::uint8_t>(slot);
        captureDebugValue(value, operandPointer(sources[slot]), types[slot], flags ? flags[slot] : 0);
        // #384: an input of the instance's own lies among its values and is still not connected.
        const auto operand = program_->ownInputs_ != nullptr ? program_->ownInputs_->written(sources[slot]) : sources[slot];
        auto source = sourceNodeOf(operand);
        value.connected = (operand & kLbConstantBit) == 0;
        if (source != kLbNoInput) std::memcpy(value.sourceNodeId, program_->bytes_ + program_->nodeIdsOffset_ + std::size_t{source} * 16, 16);
    }
    auto nodeId = program_->bytes_ + program_->nodeIdsOffset_ + std::size_t{index} * 16;
    return extras().debugging.beforeNode(extras().debugging.context, {nodeId, inputs.data(), count, time_, signalSource});
}

auto Instance::beforeDebugNode(std::uint32_t index) noexcept -> Result
{
    if (extras().debugging.beforeNode == nullptr) return Result::Ok;
    auto node = readNode(program_->bytes_, program_->nodeMapOffset_, index);
    auto instruction = program_->bytes_ + program_->codeOffset_ + node.code;
    auto header = readInstruction(instruction);
    std::uint32_t sources[vm::kLbVmMaxInputs]{};
    std::uint8_t types[vm::kLbVmMaxInputs]{};
    auto count = std::size_t{};
    if (node.kind == NodeKind::Operation || node.kind == NodeKind::EnumValue)
    {
        const auto& info = vm::kLbVmOperations[header.op];
        count = info.inputCount;
        for (auto input = 0u; input < count; ++input)
        {
            sources[input] = read32(instruction + 8 + input * 4);
            types[input] = static_cast<std::uint8_t>(info.inputs[input]);
        }
    }
    else if (node.kind == NodeKind::Curve && read32(instruction + 8) != kLbNoInput)
    {
        count = 1;
        sources[0] = read32(instruction + 8);
        types[0] = kLbTypeFloat;
    }
    return debugOperands(index, sources, types, nullptr, count);
}

auto Instance::debugEnumSelect(std::uint32_t index, std::uint32_t selector, std::uint32_t selectedSource,
    const float* selected, std::uint8_t type, std::uint8_t flags) noexcept -> Result
{
    if (!extras().debugging.beforeNode) return Result::Ok;
    auto nodeIds = program_->bytes_ + program_->nodeIdsOffset_;
    auto values = std::array<DebugInputValue, 2>{};
    values[0].width = 1;
    values[0].kind = DebugValueKind::Int32;
    values[0].connected = true;
    values[0].components[0] = selectorValue(selector);
    std::memcpy(values[0].sourceNodeId, nodeIds + std::size_t{selector} * 16, 16);
    values[1].slot = 1; // Only the selected case; no inactive branch is read.
    captureDebugValue(values[1], selected, type, flags);
    values[1].connected = selectedSource != kLbNoInput;
    if (values[1].connected) std::memcpy(values[1].sourceNodeId, nodeIds + std::size_t{selectedSource} * 16, 16);
    return extras().debugging.beforeNode(extras().debugging.context, {nodeIds + std::size_t{index} * 16, values.data(), values.size(), time_});
}
