#pragma once

// Internal implementation shared by the built-in logical node descriptors (LbLogicalNodes.cpp).
// #359 a variable outside particle stages. Its value holds for one step: a Set only changes what the next step reads, so
// every read of a step agrees, whatever the order of the Signals. Of two Sets in one step the later one counts.
struct alignas(16) VariableState final {
    std::array<double, 4> value{}, next{}, pending{};
    double time = 0, pendingTime = 0;
    bool initialized = false, hasPending = false;
};

auto updateVariable(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (invocation.state == nullptr || invocation.stateBytes < sizeof(VariableState) || invocation.outputs == nullptr ||
        invocation.outputWidth != 4 || invocation.inputs == nullptr || invocation.inputCount != 1 ||
        invocation.configuration != 0 || !std::isfinite(invocation.stepTime)) return Result::InvalidArgument;
    auto state = static_cast<VariableState*>(invocation.state);
    if (!state->initialized)
        for (auto lane = 0u; lane < 4; ++lane) {
            if (!std::isfinite(invocation.inputs[lane])) return Result::NonFinite;
            state->next[lane] = invocation.inputs[lane];
        }
    // Evaluating the same step again gives the same value.
    state->pending = !state->initialized || invocation.stepTime != state->time ? state->next : state->value;
    state->pendingTime = invocation.stepTime;
    state->hasPending = true;
    std::copy_n(state->pending.data(), 4, invocation.outputs);
    invocation.emittedBranches = 0;
    return Result::Ok;
}

auto commitVariable(LogicalNodeInvocation& invocation) noexcept -> void
{
    if (invocation.state == nullptr || invocation.stateBytes < sizeof(VariableState)) return;
    auto state = static_cast<VariableState*>(invocation.state);
    if (!state->hasPending) return;
    state->value = state->pending;
    state->time = state->pendingTime;
    state->initialized = true;
    state->hasPending = false;
}

auto updateVariableSet(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (invocation.outputs == nullptr || invocation.outputWidth != 1) return Result::InvalidArgument;
    invocation.outputs[0] = 0;
    invocation.emittedBranches = 0;
    return Result::Ok;
}

auto onVariableSet(LogicalNodeInvocation& invocation) noexcept -> Result
{
    if (invocation.targetState == nullptr || invocation.targetStateBytes < sizeof(VariableState) || invocation.inputs == nullptr ||
        invocation.inputCount != 2 || invocation.signalInputSlot != 0 || invocation.outputs == nullptr) return Result::InvalidArgument;
    for (auto lane = 0u; lane < 4; ++lane)
        if (!std::isfinite(invocation.inputs[lane])) return Result::NonFinite;
    std::copy_n(invocation.inputs, 4, static_cast<VariableState*>(invocation.targetState)->next.data());
    invocation.emittedBranches = 1;
    return Result::Ok;
}
