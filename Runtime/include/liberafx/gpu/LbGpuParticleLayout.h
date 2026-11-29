#pragma once

#include <cstdint>

namespace liberafx::gpu {

inline constexpr std::uint32_t kGpuParticleStrideBytes = 80u;
inline constexpr std::uint32_t kGpuInstructionBlockBytes = 64u;
inline constexpr std::uint32_t kGpuMaxRegisters = 128u;
inline constexpr std::uint32_t kGpuMaxParticlesPerPlayer = 1'000'000u;
inline constexpr std::uint32_t kGpuMaxFlowResources = 64u;
inline constexpr std::uint32_t kGpuMaxFlowBytes = 32u * 1024u * 1024u;
inline constexpr std::uint32_t kGpuFlowHeaderBytes = kGpuMaxFlowResources * 16u;

} // namespace liberafx::gpu
