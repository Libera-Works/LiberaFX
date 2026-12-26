#include "LbNoiseNodes.h"
#include "../Fields/LbFieldNoise.h"
#include "../Vm/LbValueNoteTexts.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace liberafx::noise_node_detail
{
namespace noise = world_field::noise;

// Inputs: Position (Float3), Seed, Octaves, Gain. A seed must be a whole number 0..4294967295 (as the Random
// nodes). Octaves outside 1..8 (or not whole) and a gain outside 0..1 give 0, as the GPU operations do.
struct NoiseInputs
{
    noise::Float3 position{};
    std::uint32_t seed = 0;
    std::int32_t octaves = 0;
    float gain = 0;
};

auto readInputs(CustomNodeInvocation& call, unsigned count, NoiseInputs& inputs) noexcept -> Result
{
    if (call.inputs == nullptr || call.outputs == nullptr || call.inputSlots == nullptr || call.inputCount != count ||
        call.outputCount != 1)
    {
        return Result::InvalidArgument;
    }
    for (auto input = 0u; input < count; ++input)
    {
        for (auto lane = 0u; lane < call.inputSlots[input].words; ++lane)
        {
            if (!std::isfinite(call.inputs[input * 4 + lane]))
            {
                return Result::NonFinite;
            }
        }
    }
    inputs.position = {call.inputs[0], call.inputs[1], call.inputs[2]};
    const auto given = static_cast<double>(call.inputs[4]);
    const auto seed = std::clamp(std::floor(given), 0.0, 4294967295.0); // #581: the nearest one
    if (seed != given) call.note = &value_notes::kLbSeed;
    inputs.seed = static_cast<std::uint32_t>(seed);
    if (count > 2)
    {
        const auto octaves = call.inputs[8];
        inputs.octaves = octaves == std::floor(octaves) && octaves >= 1 && octaves <= 8 ? static_cast<std::int32_t>(octaves) : 0;
        inputs.gain = call.inputs[12];
    }
    return Result::Ok;
}

auto done(const CustomNodeInvocation& call) noexcept -> Result
{
    return call.note != nullptr ? Result::ValueReplaced : Result::Ok;
}

auto gradientNoise(CustomNodeInvocation& call) noexcept -> Result
{
    auto inputs = NoiseInputs{};
    const auto status = readInputs(call, 2, inputs);
    if (status != Result::Ok)
    {
        return status;
    }
    call.outputs[0] = noise::gradient(inputs.position, inputs.seed);
    return done(call);
}

auto fbm(CustomNodeInvocation& call) noexcept -> Result
{
    auto inputs = NoiseInputs{};
    const auto status = readInputs(call, 4, inputs);
    if (status != Result::Ok)
    {
        return status;
    }
    call.outputs[0] = noise::fbm(inputs.position, inputs.seed, inputs.octaves, inputs.gain);
    return done(call);
}

auto turbulence(CustomNodeInvocation& call) noexcept -> Result
{
    auto inputs = NoiseInputs{};
    const auto status = readInputs(call, 4, inputs);
    if (status != Result::Ok)
    {
        return status;
    }
    call.outputs[0] = noise::turbulence(inputs.position, inputs.seed, inputs.octaves, inputs.gain);
    return done(call);
}

auto curlNoise(CustomNodeInvocation& call) noexcept -> Result
{
    auto inputs = NoiseInputs{};
    const auto status = readInputs(call, 4, inputs);
    if (status != Result::Ok)
    {
        return status;
    }
    const auto value = noise::curl(inputs.position, inputs.seed, inputs.octaves, inputs.gain);
    call.outputs[0] = value[0];
    call.outputs[1] = value[1];
    call.outputs[2] = value[2];
    return done(call);
}

// Type ids 5e1d0166-7a1d-4e2b-9c3f-0000000000NN (Editor/Assets/Nodes/{GradientNoise,Fbm,Turbulence,CurlNoise}.json).
auto noiseDescriptor(unsigned id, unsigned inputCount, unsigned outputWidth, Result (*function)(CustomNodeInvocation&) noexcept) noexcept
    -> CustomNodeDescriptor
{
    auto descriptor = CustomNodeDescriptor{};
    const std::uint8_t prefix[] = {0x5e, 0x1d, 0x01, 0x66, 0x7a, 0x1d, 0x4e, 0x2b, 0x9c, 0x3f};
    for (auto index = 0u; index < 10; ++index)
    {
        descriptor.typeId[index] = prefix[index];
    }
    descriptor.typeId[15] = static_cast<std::uint8_t>(id);
    descriptor.abiVersion = 1;
    descriptor.reads = CustomNodeReads::Inputs;
    descriptor.inputCount = static_cast<std::uint8_t>(inputCount);
    descriptor.inputTypes[0] = 3;
    for (auto input = 1u; input < inputCount; ++input)
    {
        descriptor.inputTypes[input] = 1;
    }
    descriptor.outputCount = 1;
    descriptor.outputTypes[0] = static_cast<std::uint8_t>(outputWidth);
    descriptor.function = function;
    return descriptor;
}

auto noiseNodeDescriptors() noexcept -> const NoiseNodeDescriptors&
{
    static const auto descriptors = NoiseNodeDescriptors{
        noiseDescriptor(1, 2, 1, gradientNoise), noiseDescriptor(2, 4, 1, fbm), noiseDescriptor(3, 4, 1, turbulence),
        noiseDescriptor(4, 4, 3, curlNoise)};
    return descriptors;
}
} // namespace liberafx::noise_node_detail
