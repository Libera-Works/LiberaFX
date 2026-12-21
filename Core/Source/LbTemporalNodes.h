#pragma once

// Internal implementation shared by the built-in logical node descriptors.
// Pending snapshots are committed only after the enclosing numeric evaluation succeeds.
struct alignas(16) TemporalState final {
    std::array<double, 4> current{}, previous{}, pendingCurrent{}, pendingPrevious{};
    double time = 0, pendingTime = 0;
    bool initialized = false, pending = false, valid = false, pendingValid = false;
};

auto sampleTemporal(LogicalNodeInvocation& invocation, bool reset) noexcept -> Result
{
    if (invocation.state == nullptr || invocation.stateBytes < sizeof(TemporalState) ||
        invocation.outputs == nullptr || invocation.outputWidth < 1 || invocation.outputWidth > 4 ||
        invocation.configuration > 1 || !std::isfinite(invocation.stepTime) || invocation.stepTime < 0 ||
        (reset && invocation.signalInputSlot != 0)) return Result::InvalidArgument;
    const auto validity = invocation.inputCount == 0;
    if (validity && (invocation.outputWidth != 1 || invocation.configuration != 0)) return Result::InvalidArgument;
    if (!validity && (invocation.inputCount != 1 || invocation.inputs == nullptr || invocation.inputWidths == nullptr ||
        invocation.inputWidths[0] != invocation.outputWidth)) return Result::InvalidArgument;
    auto state = static_cast<TemporalState*>(invocation.state);
    auto current = std::array<double, 4>{};
    if (!validity)
        for (auto lane = 0u; lane < invocation.outputWidth; ++lane) {
            if (!std::isfinite(invocation.inputs[lane])) return Result::NonFinite;
            current[lane] = invocation.inputs[lane];
        }
    if (!reset && state->initialized && invocation.stepTime < state->time) return Result::InvalidArgument;
    if (reset) {
        state->current = state->previous = current;
        state->time = invocation.stepTime;
        state->initialized = true;
        state->valid = false;
        state->pending = false;
    }
    else if (!state->initialized || invocation.stepTime != state->time) {
        state->pendingCurrent = current;
        state->pendingPrevious = state->initialized ? state->current : current;
        state->pendingTime = invocation.stepTime;
        state->pendingValid = state->initialized;
        state->pending = true;
    }
    else state->pending = false;
    if (validity) invocation.outputs[0] = (state->pending ? state->pendingValid : state->valid) ? 1 : 0;
    else {
        const auto& value = state->pending
            ? (invocation.configuration == 0 ? state->pendingPrevious : state->pendingCurrent)
            : (invocation.configuration == 0 ? state->previous : state->current);
        std::copy_n(value.data(), invocation.outputWidth, invocation.outputs);
    }
    invocation.emittedBranches = 0;
    return Result::Ok;
}

auto updateTemporal(LogicalNodeInvocation& invocation) noexcept -> Result { return sampleTemporal(invocation, false); }
auto resetTemporal(LogicalNodeInvocation& invocation) noexcept -> Result { return sampleTemporal(invocation, true); }
auto commitTemporal(LogicalNodeInvocation& invocation) noexcept -> void
{
    if (invocation.state == nullptr || invocation.stateBytes < sizeof(TemporalState)) return;
    auto state = static_cast<TemporalState*>(invocation.state);
    if (!state->pending) return;
    state->current = state->pendingCurrent; state->previous = state->pendingPrevious;
    state->time = state->pendingTime; state->valid = state->pendingValid;
    state->initialized = true; state->pending = false;
}
