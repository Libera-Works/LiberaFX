#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <array>

// #166 CPU noise nodes: Gradient Noise, Fbm, Turbulence and Curl Noise. Same formulas and hashes as the GPU
// operations (Core/Shared/Shaders/GpuShared/GradientNoise.lsl), through LbFieldNoise.h.
namespace liberafx::noise_node_detail
{
constexpr auto kLbNoiseNodeCount = 4;
using NoiseNodeDescriptors = std::array<CustomNodeDescriptor, kLbNoiseNodeCount>;
auto noiseNodeDescriptors() noexcept -> const NoiseNodeDescriptors&;
} // namespace liberafx::noise_node_detail
