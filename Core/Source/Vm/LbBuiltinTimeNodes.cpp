#include "LbBuiltinNodesInternal.h"
#include "LbValueNoteTexts.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace liberafx::builtin_time_detail
{
template <unsigned kind> auto evaluateHostTime(CustomNodeInvocation& call) noexcept -> Result
{
    if (!call.hasTimeContext)
    {
        return Result::NotReady;
    }
    call.outputs[0] = kind == 0 ? call.effectTime : kind == 1 ? call.frameDelta :
        kind == 2 ? call.realEffectTime : kind == 3 ? call.realInstanceAge : call.realFrameDelta;
    return Result::Ok;
}

template <unsigned kind> auto makeHostTimeDescriptor() noexcept -> CustomNodeDescriptor
{
    auto descriptor = CustomNodeDescriptor{};
    const auto id = std::array<std::uint8_t, 16>{
        0xc9, 0x82, 0xe1, 0xbe, 0x8f, 0x78, 0x4d, 0x28,
        0x9a, 0x65, 0x4f, 0x4a, 0xa4, 0x52, 0x49, static_cast<std::uint8_t>(0xe6 + kind)};
    std::copy(id.begin(), id.end(), descriptor.typeId);
    descriptor.abiVersion = 1;
    descriptor.outputCount = 1;
    descriptor.outputTypes[0] = static_cast<std::uint8_t>(1);
    descriptor.function = evaluateHostTime<kind>;
    descriptor.reads = CustomNodeReads::Time;
    return descriptor;
}

struct CapturedLifetime final
{
    double duration;
    bool captured;
};

template <bool normalized> auto evaluateLifetime(CustomNodeInvocation& call) noexcept -> Result
{
    auto state = CapturedLifetime{};
    std::memcpy(&state, call.state, sizeof(state));
    if (!state.captured)
    {
        const auto wrong = !std::isfinite(call.inputs[0]) || call.inputs[0] < 0; // #581
        state.duration = wrong ? 0.0 : call.inputs[0];
        state.captured = true;
        std::memcpy(call.state, &state, sizeof(state));
        if (wrong) call.note = &value_notes::kLbLifeTime;
    }
    if (!std::isfinite(call.time) || call.time < 0)
    {
        return Result::InvalidArgument;
    }
    auto age = std::min(call.time, state.duration);
    call.outputs[0] = normalized ? (state.duration == 0 ? 1 : age / state.duration) : state.duration - age;
    return call.note != nullptr ? Result::ValueReplaced : Result::Ok;
}

template <bool normalized> auto makeLifetimeDescriptor() noexcept -> CustomNodeDescriptor
{
    auto descriptor = CustomNodeDescriptor{};
    const auto id = std::array<std::uint8_t, 16>{
        0x4a, 0x94, 0xe8, 0x82, 0x39, 0xe8, 0x4e, 0xfb,
        0x92, 0xc7, 0x18, 0,    0,    0,    0,    normalized ? std::uint8_t{2} : std::uint8_t{1}};
    std::copy(id.begin(), id.end(), descriptor.typeId);
    descriptor.abiVersion = 1;
    descriptor.inputCount = 1;
    descriptor.inputTypes[0] = 1;
    descriptor.outputCount = 1;
    descriptor.outputTypes[0] = static_cast<std::uint8_t>(1);
    descriptor.stateBytes = sizeof(CapturedLifetime);
    descriptor.function = evaluateLifetime<normalized>;
    return descriptor;
}

auto lifetimeNodeDescriptors() noexcept -> const builtin_node_detail::LifetimeNodeDescriptors&
{
    static const auto descriptors =
        builtin_node_detail::LifetimeNodeDescriptors{makeLifetimeDescriptor<false>(), makeLifetimeDescriptor<true>()};
    return descriptors;
}
auto hostTimeNodeDescriptors() noexcept -> const builtin_node_detail::HostTimeNodeDescriptors&
{
    static const auto descriptors =
        builtin_node_detail::HostTimeNodeDescriptors{makeHostTimeDescriptor<0>(), makeHostTimeDescriptor<1>(),
            makeHostTimeDescriptor<2>(), makeHostTimeDescriptor<3>(), makeHostTimeDescriptor<4>()};
    return descriptors;
}
// #109 Scalability: inputs[0..3] = Low, Medium, High, Ultra; inputs[4] = Cinematic (the second input's first lane).
auto evaluateScalability(CustomNodeInvocation& call) noexcept -> Result
{
    const auto tier = builtin_node_detail::effectiveQualityTier(call.quality);
    call.outputs[0] = tier < 4 ? call.inputs[tier] : call.inputs[4];
    return Result::Ok;
}

auto evaluateQualityTier(CustomNodeInvocation& call) noexcept -> Result
{
    call.outputs[0] = static_cast<double>(builtin_node_detail::effectiveQualityTier(call.quality));
    return Result::Ok;
}

// #290 Finish State: 0 Is Finishing, 1 Time Since Finish, 2 Progress. All 0 outside a host and before Finish.
template <unsigned kind> auto evaluateFinishState(CustomNodeInvocation& call) noexcept -> Result
{
    const auto state = call.quality ? call.quality->finish : EffectFinishState{};
    call.outputs[0] = kind == 0 ? (state.active ? 1.0 : 0.0) : kind == 1 ? state.time : state.progress;
    return Result::Ok;
}

// #101 Point Set Count (Emission): inputs[0] = the set's index in the scope's table, inputs[1] = domain (0 points,
// 1 primitives, 2 #152 events so far of an Event Points set); the compiler bakes both. A set the world has not
// published yet counts 0.
auto evaluatePointSetCount(CustomNodeInvocation& call) noexcept -> Result
{
    const auto set = call.inputs[0], domain = call.inputs[1];
    if (!std::isfinite(set) || !std::isfinite(domain) || set < 0 || domain < 0 || domain > 2) return Result::InvalidArgument;
    if (domain == 2) {
        const auto index = static_cast<std::uint64_t>(set);
        call.outputs[0] = call.pointSetEventTotals && index < call.pointSetEventTotalSize ? call.pointSetEventTotals[index] : 0.0;
        return Result::Ok;
    }
    const auto slot = static_cast<std::uint64_t>(set) * 2 + static_cast<std::uint64_t>(domain);
    call.outputs[0] = call.pointSetCounts && slot < call.pointSetCountSize ? static_cast<double>(call.pointSetCounts[slot]) : 0.0;
    return Result::Ok;
}

auto makeQualityDescriptor(std::uint8_t suffix, std::uint8_t inputs, CustomNodeFunction function) noexcept -> CustomNodeDescriptor
{
    auto descriptor = CustomNodeDescriptor{};
    const auto id = std::array<std::uint8_t, 16>{
        0x4a, 0x94, 0xe8, 0x82, 0x39, 0xe8, 0x4e, 0xfb, 0x92, 0xc7, 0x18, 0, 0, 0, 0, suffix};
    std::copy(id.begin(), id.end(), descriptor.typeId);
    descriptor.abiVersion = 1;
    descriptor.inputCount = inputs;
    if (inputs == 2)
    {
        descriptor.inputTypes[0] = 4;
        descriptor.inputTypes[1] = 1;
    }
    if (inputs == 1) descriptor.inputTypes[0] = 4;
    descriptor.outputCount = 1;
    descriptor.outputTypes[0] = static_cast<std::uint8_t>(1);
    descriptor.function = function;
    descriptor.reads = CustomNodeReads::Step; // the host quality, the finish state, the Point Set counts
    return descriptor;
}
} // namespace liberafx::builtin_time_detail

namespace liberafx::builtin_node_detail
{
auto lifetimeNodeDescriptors() noexcept -> const LifetimeNodeDescriptors&
{
    return builtin_time_detail::lifetimeNodeDescriptors();
}

auto hostTimeNodeDescriptors() noexcept -> const HostTimeNodeDescriptors&
{
    return builtin_time_detail::hostTimeNodeDescriptors();
}

auto effectiveQualityTier(const HostQualitySnapshot* quality) noexcept -> unsigned
{
    if (!quality || quality->availability != HostQualityAvailability::Known) return static_cast<unsigned>(HostQualityTier::High);
    return std::min(static_cast<unsigned>(quality->tier), static_cast<unsigned>(HostQualityTier::Cinematic));
}

auto qualityNodeDescriptors() noexcept -> const QualityNodeDescriptors&
{
    static const auto descriptors = QualityNodeDescriptors{
        builtin_time_detail::makeQualityDescriptor(0x50, 2, builtin_time_detail::evaluateScalability),
        builtin_time_detail::makeQualityDescriptor(0x51, 0, builtin_time_detail::evaluateQualityTier),
        builtin_time_detail::makeQualityDescriptor(0x52, 1, builtin_time_detail::evaluatePointSetCount),
        builtin_time_detail::makeQualityDescriptor(0x53, 0, builtin_time_detail::evaluateFinishState<0>),
        builtin_time_detail::makeQualityDescriptor(0x54, 0, builtin_time_detail::evaluateFinishState<1>),
        builtin_time_detail::makeQualityDescriptor(0x55, 0, builtin_time_detail::evaluateFinishState<2>)};
    return descriptors;
}
} // namespace liberafx::builtin_node_detail
