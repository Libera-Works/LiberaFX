// Include inside namespace liberafx: custom node (ABI v2) and logical node calls for the interpreter.

auto Instance::findParameter(std::uint32_t nodeIndex, std::uint8_t slot, std::uint32_t& record) const noexcept -> Result
{
    auto first = std::uint32_t{0};
    auto last = program_->parameterCount_;
    while (first < last)
    {
        auto middle = first + (last - first) / 2;
        auto candidate = readParameter(program_->bytes_, program_->parametersOffset_, middle);
        if (candidate.node < nodeIndex || (candidate.node == nodeIndex && candidate.slot < slot))
            first = middle + 1;
        else
            last = middle;
    }
    if (first == program_->parameterCount_) return Result::NodeNotFound;
    auto found = readParameter(program_->bytes_, program_->parametersOffset_, first);
    if (found.node != nodeIndex || found.slot != slot) return Result::NodeNotFound;
    record = first;
    return Result::Ok;
}

// Packs the inputs (each on a 4-word boundary) and their defaults for a custom call.
auto Instance::gatherInputs(std::uint32_t index, const std::uint32_t* sources, std::size_t count,
    const std::uint8_t* types, float* inputs, float* constants, CustomValueSlot* slots) const noexcept -> Result
{
    auto offset = std::uint32_t{0};
    for (auto input = std::size_t{0}; input < count; ++input)
    {
        auto words = vmTypeWords(types[input]);
        slots[input] = {types[input], 0, static_cast<std::uint16_t>(words), offset};
        std::memcpy(inputs + offset, operandPointer(sources[input]), words * sizeof(float));
        auto record = std::uint32_t{};
        if (findParameter(index, static_cast<std::uint8_t>(input), record) == Result::Ok)
        {
            auto parameter = readParameter(program_->bytes_, program_->parametersOffset_, record);
            std::memcpy(constants + offset, constantWords(parameter.offset),
                        std::min(words, vmTypeWords(parameter.type)) * sizeof(float));
        }
        else if ((sources[input] & kLbConstantBit) != 0)
            std::memcpy(constants + offset, inputs + offset, words * sizeof(float));
        offset += packedWords(words);
    }
    return Result::Ok;
}

auto Instance::callCustom(std::uint32_t index, const std::uint32_t* operands, const SignalPayload* payload,
    const std::uint8_t* signalSource, CustomNodeInvocation* invocationOut) noexcept -> Result
{
    auto descriptor = program_->bindings_[index].descriptor;
    if (descriptor == nullptr) return Result::UnknownCustomNode;
    const auto signal = descriptor->execution == CustomExecution::Signal;
    const auto sources = operands + (signal ? 2 : 3);
    alignas(16) float inputs[kLbCustomMaxInputs * 16];
    alignas(16) float constants[kLbCustomMaxInputs * 16];
    CustomValueSlot inputSlots[kLbCustomMaxInputs];
    CustomValueSlot outputSlots[kLbCustomMaxOutputs];
    std::memset(constants, 0, sizeof(constants));
    gatherInputs(index, sources, descriptor->inputCount, descriptor->inputTypes, inputs, constants, inputSlots);
    auto inputWords = std::uint32_t{0};
    for (auto input = 0u; input < descriptor->inputCount; ++input)
    {
        inputSlots[input].isColor = descriptor->inputIsColor[input];
        inputWords = inputSlots[input].offset + packedWords(inputSlots[input].words);
    }
    auto outputWords = std::uint32_t{0};
    for (auto output = 0u; output < descriptor->outputCount; ++output)
    {
        auto words = vmTypeWords(descriptor->outputTypes[output]);
        outputSlots[output] = {descriptor->outputTypes[output], descriptor->outputIsColor[output],
                               static_cast<std::uint16_t>(words), outputWords};
        outputWords += packedWords(words);
    }
    auto state = reinterpret_cast<std::uint8_t*>(work_) + stateOffset(program_->bindings_, index);
    auto invocation = CustomNodeInvocation{};
    invocation.inputs = inputs;
    invocation.inputCount = descriptor->inputCount;
    invocation.inputSlots = inputSlots;
    invocation.outputs = signal ? nullptr : values() + operands[2];
    invocation.outputCount = descriptor->outputCount;
    invocation.outputSlots = outputSlots;
    invocation.constants = constants;
    invocation.constantCount = inputWords;
    invocation.state = state;
    invocation.stateBytes = descriptor->stateBytes;
    invocation.time = nodeTime();
    invocation.evaluationTime = time_;
    invocation.context = descriptor->context;
    invocation.effectTime = effectTime_;
    invocation.frameDelta = frameDelta_;
    invocation.hasTimeContext = evaluatedTimeContext_;
    invocation.signalPayload = payload;
    invocation.realEffectTime = realEffectTime_;
    invocation.realInstanceAge = realInstanceAge_;
    invocation.realFrameDelta = realFrameDelta_;
    invocation.quality = &quality_;
    invocation.instanceSeed = hasInstanceSeed_ ? &instanceSeed_ : nullptr;
    invocation.trulyRandomSeed = trulyRandomSeed_;
    invocation.pointSetCounts = pointSetCounts_;
    invocation.pointSetCountSize = pointSetCountSize_;
    invocation.pointSetEventTotals = pointSetEventTotals_;
    invocation.pointSetEventTotalSize = pointSetEventTotalSize_;
    invocation.pointSets = pointSets_;
    auto status = debugOperands(index, sources, descriptor->inputTypes, descriptor->inputIsColor,
                                descriptor->inputCount, signalSource);
    if (status != Result::Ok) return status;
    if (signal && signalObserver_ != nullptr)
    {
        status = signalObserver_(signalObserverContext_, program_->bytes_ + program_->nodeIdsOffset_ + std::size_t{index} * 16);
        if (status != Result::Ok) return status;
    }
    if (wrongValues_ && signal) // #581: the values leave the graph
        for (auto input = 0u; input < descriptor->inputCount; ++input)
            if (inputSlots[input].type != kLbTypeInt32) value_rules::leave(inputs + inputSlots[input].offset, inputSlots[input].words);
    status = descriptor->function(invocation);
    const auto finiteInputs = [&]() noexcept {
        for (auto input = 0u; input < descriptor->inputCount; ++input)
            for (auto word = 0u; word < inputSlots[input].words; ++word)
                if (inputSlots[input].type != kLbTypeInt32 && !std::isfinite(inputs[inputSlots[input].offset + word])) return false;
        return true;
    };
    if (status != Result::Ok)
    {
        // #581: a node that does not know what to do with a value gives 0.
        const auto* note = status == Result::ValueReplaced ? invocation.note : value_rules::noteOf(status);
        if (status != Result::ValueReplaced)
        {
            if (note == nullptr) return status;
            if (!signal) std::fill_n(invocation.outputs, outputWords, 0.0f);
            else if (invocation.selectedBranch == 0xff) invocation.selectedBranch = 0; // the Signal goes on
            if (!finiteInputs()) note = nullptr;
        }
        tellWrong(index, note);
    }
    for (auto output = 0u; output < descriptor->outputCount; ++output)
    {
        if (outputSlots[output].type == kLbTypeInt32) continue;
        for (auto word = 0u; word < outputSlots[output].words; ++word)
        {
            if (std::isfinite(invocation.outputs[outputSlots[output].offset + word])) continue;
            tellWrong(index, finiteInputs() ? &value_notes::kLbNotFinite : nullptr);
            wrongValues_ = true;
        }
    }
    if (invocationOut != nullptr) *invocationOut = invocation;
    return Result::Ok;
}

// mode 0: update during evaluation, 1: Signal input, 2: commit after a successful evaluation.
auto Instance::callLogical(std::uint32_t index, const std::uint32_t* operands, std::uint8_t signalSlot,
    std::uint64_t serial, int mode, const std::uint8_t* signalSource, std::uint64_t& emitted, bool& captured) noexcept
    -> Result
{
    emitted = 0;
    captured = false;
    auto descriptor = program_->bindings_[index].logicalDescriptor;
    if (descriptor == nullptr || (mode == 0 && descriptor->update == nullptr) ||
        (mode == 1 && (descriptor->onSignal == nullptr || signalSlot >= descriptor->signalInputCount)))
        return mode == 1 ? Result::InvalidValueType : Result::UnknownCustomNode;
    if (mode == 2 && descriptor->commit == nullptr) return Result::Ok;
    auto record = static_cast<const std::uint8_t*>(nullptr);
    auto logicalIndex = 0u;
    for (; logicalIndex < program_->logicalInstructionCount_; ++logicalIndex)
    {
        auto candidate = program_->bytes_ + program_->logicalInstructionRecordsOffset_ +
                         std::size_t{logicalIndex} * kLbLogicalInstructionRecordSize;
        if (read32(candidate) == index)
        {
            record = candidate;
            break;
        }
    }
    if (record == nullptr) return Result::InvalidBinary;
    auto output = values() + operands[2];
    alignas(kLbCustomWorkAlignment) double inputs[kLbCustomMaxPorts * 4]{};
    alignas(kLbCustomWorkAlignment) double outputs[4]{};
    std::uint8_t types[kLbCustomMaxPorts]{};
    for (auto input = 0u; input < descriptor->inputCount; ++input)
    {
        types[input] = floatTypeForWidth(descriptor->inputWidths[input]);
        auto source = operandPointer(operands[3 + input]);
        for (auto lane = 0u; lane < descriptor->inputWidths[input]; ++lane)
            inputs[input * 4 + lane] = !wrongValues_ || std::isfinite(source[lane]) ? source[lane] : 0.0f; // #581
    }
    for (auto lane = 0u; lane < descriptor->outputWidth; ++lane) outputs[lane] = output[lane];
    auto state = reinterpret_cast<std::uint8_t*>(work_) + stateOffset(program_->bindings_, index);
    auto invocation = LogicalNodeInvocation{};
    invocation.inputs = mode == 2 ? nullptr : inputs;
    invocation.inputCount = mode == 2 ? std::uint8_t{0} : descriptor->inputCount;
    invocation.inputWidths = mode == 2 ? nullptr : descriptor->inputWidths;
    invocation.outputs = outputs;
    invocation.outputWidth = descriptor->outputWidth;
    invocation.state = state;
    invocation.stateBytes = descriptor->stateBytes;
    invocation.configuration = read32(record + 24);
    invocation.eventTick = serial;
    invocation.signalInputSlot = mode == 1 ? signalSlot : std::uint8_t{0xff};
    invocation.time = time_;
    invocation.quality = mode == 1 ? &quality_ : nullptr;
    invocation.stepTime = evaluatedTimeContext_ ? effectTime_ : time_;
    if (mode == 1 && std::memcmp(descriptor->typeId, kLbLogicalVariableSetTypeId.data(), 16) == 0)
    {
        invocation.targetState = reinterpret_cast<std::uint8_t*>(work_) + stateOffset(program_->bindings_, invocation.configuration);
        invocation.targetStateBytes = program_->bindings_[invocation.configuration].logicalDescriptor->stateBytes;
    }
    if (mode == 2)
    {
        descriptor->commit(invocation);
    }
    else
    {
        auto status = debugOperands(index, operands + 3, types, nullptr, descriptor->inputCount, signalSource);
        if (status != Result::Ok) return status;
        if (mode == 1 && signalObserver_ != nullptr)
        {
            status = signalObserver_(signalObserverContext_, program_->bytes_ + program_->nodeIdsOffset_ + std::size_t{index} * 16);
            if (status != Result::Ok) return status;
        }
        status = mode == 0 ? descriptor->update(invocation) : descriptor->onSignal(invocation);
        if (status != Result::Ok)
        {
            if (status != Result::ValueReplaced) return status;
            program_->tellValue(valueNotes_, index, invocation.note); // #581
        }
        auto validBranches = descriptor->signalBranchCount == 0
                                 ? std::uint64_t{0}
                                 : (std::uint64_t{1} << descriptor->signalBranchCount) - 1;
        if ((invocation.emittedBranches & ~validBranches) != 0) return Result::InvalidValueType;
    }
    for (auto lane = 0u; lane < descriptor->outputWidth; ++lane)
    {
        auto value = static_cast<float>(outputs[lane]);
        if (!std::isfinite(value)) program_->tellValue(valueNotes_, index, &value_notes::kLbNotFinite); // #581
        output[lane] = value_rules::leaving(value);
    }
    emitted = invocation.emittedBranches;
    captured = invocation.captureSignalValue;
    if (mode == 0)
        write64(reinterpret_cast<std::uint8_t*>(work_) + program_->logicalEventMaskOffset_ + std::size_t{logicalIndex} * sizeof(std::uint64_t),
                emitted);
    return Result::Ok;
}
