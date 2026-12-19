// Generated from Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
// The GPU particle record (docs/design/particle-layout.md).
#pragma once

#include <array>
#include <cstdint>

namespace liberafx::gpu {

inline constexpr std::uint32_t kLbGpuParticleStrideBytes = 80u;
inline constexpr std::uint32_t kLbGpuParticleWords = 20u;

// Where each fixed attribute starts in the record, in bytes.
inline constexpr std::uint32_t kLbGpuParticlePositionOffset = 0u;
inline constexpr std::uint32_t kLbGpuParticleVelocityOffset = 16u;
inline constexpr std::uint32_t kLbGpuParticleColorOffset = 32u;
inline constexpr std::uint32_t kLbGpuParticleSizeOffset = 48u;
inline constexpr std::uint32_t kLbGpuParticleRotationOffset = 56u;
inline constexpr std::uint32_t kLbGpuParticleAgeOffset = 12u;
inline constexpr std::uint32_t kLbGpuParticleLifetimeOffset = 28u;
inline constexpr std::uint32_t kLbGpuParticleAliveOffset = 68u;
inline constexpr std::uint32_t kLbGpuParticleSeedOffset = 64u;
inline constexpr std::uint32_t kLbGpuParticleCustom0Offset = 60u;
inline constexpr std::uint32_t kLbGpuParticleCustom1Offset = 72u;
inline constexpr std::uint32_t kLbGpuParticleCustom2Offset = 76u;

// Value types by packet slot: Position, Velocity, Color, Size, Rotation, Age, Lifetime, Alive, Seed, Custom0, Custom1, Custom2.
inline constexpr std::array<std::uint32_t, 12> kLbGpuAttributeTypes = {
    5u, 5u, 6u, 4u, 0u, 0u, 0u, 3u, 2u, 0u, 0u, 0u
};

struct LbGpuParticle final {
    float positionAge[4]; // Position xyz, Age w
    float velocityLifetime[4]; // Velocity xyz, Lifetime w
    float color[4]; // Color xyzw
    float sizeRotation[4]; // Size xy, Rotation z, Custom0 w
    std::uint32_t seedAlive[4]; // Seed x, Alive y, Custom1 z (float bits), Custom2 w (float bits)
};
static_assert(sizeof(LbGpuParticle) == kLbGpuParticleStrideBytes);

} // namespace liberafx::gpu
