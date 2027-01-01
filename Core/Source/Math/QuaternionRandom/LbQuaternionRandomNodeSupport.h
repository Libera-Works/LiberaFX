#pragma once

#include "LbQuaternionRandomNodes.h"
#include "../LbQuaternionMath.h"
#include "../LbRandomMath.h"
#include "../../Vm/LbValueNoteTexts.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace liberafx::quaternion_random_node_detail
{
using NodeFunction = Result (*)(CustomNodeInvocation&) noexcept;

// Runtime validates descriptor shape before dispatch. Direct calls are checked here as well.
inline auto validate(CustomNodeInvocation& call, std::initializer_list<unsigned> widths, unsigned outputWidth) noexcept -> Result
{
    if (call.inputs == nullptr && widths.size() != 0)
    {
        return Result::InvalidArgument;
    }
    if (call.outputs == nullptr || call.inputCount != widths.size() || call.outputCount != 1 || call.outputSlots[0].words != outputWidth ||
        (widths.size() != 0 && call.inputSlots == nullptr))
    {
        return Result::InvalidArgument;
    }
    for (auto lane = 0u; lane < outputWidth; ++lane)
    {
        call.outputs[lane] = 0;
    }
    auto index = 0u;
    for (auto width : widths)
    {
        if (call.inputSlots[index].words != width)
        {
            return Result::InvalidArgument;
        }
        for (auto lane = 0u; lane < width; ++lane)
        {
            if (!std::isfinite(call.inputs[index * 4 + lane]))
            {
                // #581: it was told where it comes from. No rotation, or 0.
                if (outputWidth == 4) call.outputs[3] = 1;
                return Result::ValueReplaced;
            }
        }
        ++index;
    }
    return Result::Ok;
}

inline auto quaternionInput(const CustomNodeInvocation& call, unsigned input = 0) noexcept -> math::LbQuaternion
{
    auto offset = input * 4;
    return {call.inputs[offset], call.inputs[offset + 1], call.inputs[offset + 2], call.inputs[offset + 3]};
}

inline auto vectorInput(const CustomNodeInvocation& call, unsigned input = 0) noexcept -> math::LbVector
{
    auto offset = input * 4;
    return {call.inputs[offset], call.inputs[offset + 1], call.inputs[offset + 2]};
}

template <std::size_t count>
auto output(CustomNodeInvocation& call, const std::array<double, count>& value) noexcept -> Result
{
    // Outputs are binary32 (#144). One that is not finite stays as on the GPU; the VM tells it (LbValueRules.h).
    for (auto lane = std::size_t{}; lane < count; ++lane)
    {
        call.outputs[lane] = static_cast<float>(value[lane]);
    }
    return call.note != nullptr ? Result::ValueReplaced : Result::Ok;
}

// #581: the nearest whole number in the range; it is told when it was another.
inline auto wholeInput(CustomNodeInvocation& call, unsigned input, double least, double most) noexcept -> double
{
    const auto value = static_cast<double>(call.inputs[input * 4]);
    const auto nearest = std::clamp(std::floor(value), least, most);
    if (nearest != value) call.note = &value_notes::kLbSeed;
    return nearest;
}

// Seed and Sample Index are inputs 0 and 1; the Node Seed (#213) is the last input (nodeSeedInput) and becomes the
// stream base of the node's draws (math::nodeSeedStream).
inline auto randomInputs(CustomNodeInvocation& call, unsigned nodeSeedInput, std::uint32_t& seed, std::uint32_t& sampleIndex,
    std::uint32_t& streamBase) noexcept -> bool
{
    const auto a = wholeInput(call, 0, 0, 4294967295.0), b = wholeInput(call, 1, 0, 4294967295.0);
    const auto c = call.inputs[nodeSeedInput * 4];
    if (c < 0 || c >= 3.0 * math::kLbNodeSeedSourceUnit || c != std::floor(c))
    {
        return false;
    }
    const auto source = static_cast<std::uint32_t>(c) / math::kLbNodeSeedSourceUnit; // #416
    const auto nodeSeed = static_cast<std::uint32_t>(c) % math::kLbNodeSeedSourceUnit;
    if (nodeSeed > math::kLbNodeSeedMax || (source != 0 && call.instanceSeed == nullptr)) return false;
    seed = static_cast<std::uint32_t>(a);
    // #213: in an instance's Effect Graph or Emission the instance seed mixes in, as for a system Seed.
    if (call.instanceSeed != nullptr)
        seed = math::instanceSystemSeed(seed,
            math::receivedSeed(static_cast<math::SystemSeedSource>(source), *call.instanceSeed, call.trulyRandomSeed));
    sampleIndex = static_cast<std::uint32_t>(b);
    streamBase = math::nodeSeedStream(nodeSeed);
    return true;
}

inline auto randomRange(double low, double high, double unit) noexcept -> double
{
    if (low > high)
    {
        std::swap(low, high);
    }
    if (low == high)
    {
        return low;
    }
    return low * (1 - unit) + high * unit;
}

auto quaternionIdentity(CustomNodeInvocation& call) noexcept -> Result;
auto quaternionCompose(CustomNodeInvocation& call) noexcept -> Result;
auto quaternionNormalize(CustomNodeInvocation& call) noexcept -> Result;
auto quaternionConjugate(CustomNodeInvocation& call) noexcept -> Result;
auto quaternionInverse(CustomNodeInvocation& call) noexcept -> Result;
auto quaternionMultiply(CustomNodeInvocation& call) noexcept -> Result;
auto quaternionFromEuler(CustomNodeInvocation& call) noexcept -> Result;
auto quaternionToEuler(CustomNodeInvocation& call) noexcept -> Result;
auto quaternionAxisAngle(CustomNodeInvocation& call) noexcept -> Result;
auto quaternionSlerp(CustomNodeInvocation& call) noexcept -> Result;
auto quaternionRotateVector(CustomNodeInvocation& call) noexcept -> Result;
auto randomFloat(CustomNodeInvocation& call) noexcept -> Result;
auto randomInt(CustomNodeInvocation& call) noexcept -> Result;
auto randomVector3(CustomNodeInvocation& call) noexcept -> Result;
auto randomUnitSphere(CustomNodeInvocation& call) noexcept -> Result;
auto randomInSphere(CustomNodeInvocation& call) noexcept -> Result;
// The same for a block of particles (CustomNodeBatchFunction), bit for bit: LbRandomColumns.cpp.
auto randomFloatColumns(CustomNodeInvocation& call, std::size_t size, const float* const* in, float* const* out) noexcept -> Result;
auto randomIntColumns(CustomNodeInvocation& call, std::size_t size, const float* const* in, float* const* out) noexcept -> Result;
auto randomVector3Columns(CustomNodeInvocation& call, std::size_t size, const float* const* in, float* const* out) noexcept -> Result;
auto randomUnitSphereColumns(CustomNodeInvocation& call, std::size_t size, const float* const* in, float* const* out) noexcept -> Result;
auto randomInSphereColumns(CustomNodeInvocation& call, std::size_t size, const float* const* in, float* const* out) noexcept -> Result;
}
