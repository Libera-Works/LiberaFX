#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace liberafx::gpu {

inline constexpr std::uint32_t kGpuParticleStrideBytes = 80u;
inline constexpr std::uint32_t kGpuUniformBufferBytes = 48u;
inline constexpr std::uint32_t kGpuInstructionBlockBytes = 64u;
inline constexpr std::uint32_t kGpuKernelThreadsX = 64u;
inline constexpr std::uint32_t kGpuMaxRegisters = 128u;
inline constexpr std::uint32_t kGpuMaxParticlesPerPlayer = 1'000'000u;
inline constexpr std::uint32_t kGpuMaxFlowSteps = 64u;
inline constexpr std::uint32_t kGpuMaxFlowResources = 64u;
inline constexpr std::uint32_t kGpuMaxFlowBytes = 32u * 1024u * 1024u;
inline constexpr std::uint32_t kGpuFlowHeaderBytes = kGpuMaxFlowResources * 16u;
inline constexpr std::uint32_t kGpuPacketVersion = 1u;
inline constexpr std::uint32_t kGpuMaxMetadataVersion = 3u;
inline constexpr double kGpuMaxSpawnRate = 1'000'000.0;
inline constexpr std::string_view kGpuPacketMagic = "LGPK";

inline constexpr std::array<std::string_view, 10> kGpuUniformNames = {
    "capacity", "count", "spawnStart", "spawnCount", "deltaTime",
    "time", "emitterSeed", "frameIndex", "emitterPosition", "padding"
};
inline constexpr std::array<std::uint32_t, 10> kGpuUniformByteOffsets = {
    0u, 4u, 8u, 12u, 16u, 20u, 24u, 28u, 32u, 44u
};

} // namespace liberafx::gpu
