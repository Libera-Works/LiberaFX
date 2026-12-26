// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
// The GPU particle record (docs/design/particle-layout.md).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace liberafx::gpu {

inline constexpr std::uint32_t kLbGpuParticleStrideBytes = 80u;
inline constexpr std::uint32_t kLbGpuParticleWords = 20u;
// A particle buffer has rows of 16 bytes as its elements, so many for each particle.
inline constexpr std::uint32_t kLbGpuParticleRowBytes = 16u;
inline constexpr std::uint32_t kLbGpuParticleRows = 5u;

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

// The packet slot of each fixed attribute.
inline constexpr std::uint32_t kLbGpuParticlePositionSlot = 0u;
inline constexpr std::uint32_t kLbGpuParticleVelocitySlot = 1u;
inline constexpr std::uint32_t kLbGpuParticleColorSlot = 2u;
inline constexpr std::uint32_t kLbGpuParticleSizeSlot = 3u;
inline constexpr std::uint32_t kLbGpuParticleRotationSlot = 4u;
inline constexpr std::uint32_t kLbGpuParticleAgeSlot = 5u;
inline constexpr std::uint32_t kLbGpuParticleLifetimeSlot = 6u;
inline constexpr std::uint32_t kLbGpuParticleAliveSlot = 7u;
inline constexpr std::uint32_t kLbGpuParticleSeedSlot = 8u;
inline constexpr std::uint32_t kLbGpuParticleCustom0Slot = 9u;
inline constexpr std::uint32_t kLbGpuParticleCustom1Slot = 10u;
inline constexpr std::uint32_t kLbGpuParticleCustom2Slot = 11u;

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

// One particle of a buffer that was read back from the GPU, as values. Readbacks and tests decode with this and with
// nothing else.
struct LbGpuParticleValues final {
    float position[3]{};
    float velocity[3]{};
    float color[4]{};
    float size[2]{};
    float rotation{};
    float age{};
    float lifetime{};
    bool alive{};
    std::uint32_t seed{};
    float custom0{};
    float custom1{};
    float custom2{};
};
inline std::size_t gpuParticleCount(std::size_t bytes) { return bytes / kLbGpuParticleStrideBytes; }
inline LbGpuParticleValues readGpuParticle(const void* buffer, std::size_t index) {
    const auto* at = static_cast<const unsigned char*>(buffer) + index * kLbGpuParticleStrideBytes;
    LbGpuParticleValues p;
    std::memcpy(&p.position, at + kLbGpuParticlePositionOffset, sizeof(p.position));
    std::memcpy(&p.velocity, at + kLbGpuParticleVelocityOffset, sizeof(p.velocity));
    std::memcpy(&p.color, at + kLbGpuParticleColorOffset, sizeof(p.color));
    std::memcpy(&p.size, at + kLbGpuParticleSizeOffset, sizeof(p.size));
    std::memcpy(&p.rotation, at + kLbGpuParticleRotationOffset, sizeof(p.rotation));
    std::memcpy(&p.age, at + kLbGpuParticleAgeOffset, sizeof(p.age));
    std::memcpy(&p.lifetime, at + kLbGpuParticleLifetimeOffset, sizeof(p.lifetime));
    std::uint32_t word = 0;
    std::memcpy(&word, at + kLbGpuParticleAliveOffset, sizeof(word));
    p.alive = word != 0u;
    std::memcpy(&p.seed, at + kLbGpuParticleSeedOffset, sizeof(p.seed));
    std::memcpy(&p.custom0, at + kLbGpuParticleCustom0Offset, sizeof(p.custom0));
    std::memcpy(&p.custom1, at + kLbGpuParticleCustom1Offset, sizeof(p.custom1));
    std::memcpy(&p.custom2, at + kLbGpuParticleCustom2Offset, sizeof(p.custom2));
    return p;
}
inline void writeGpuParticle(void* buffer, std::size_t index, const LbGpuParticleValues& p) {
    auto* at = static_cast<unsigned char*>(buffer) + index * kLbGpuParticleStrideBytes;
    std::memcpy(at + kLbGpuParticlePositionOffset, &p.position, sizeof(p.position));
    std::memcpy(at + kLbGpuParticleVelocityOffset, &p.velocity, sizeof(p.velocity));
    std::memcpy(at + kLbGpuParticleColorOffset, &p.color, sizeof(p.color));
    std::memcpy(at + kLbGpuParticleSizeOffset, &p.size, sizeof(p.size));
    std::memcpy(at + kLbGpuParticleRotationOffset, &p.rotation, sizeof(p.rotation));
    std::memcpy(at + kLbGpuParticleAgeOffset, &p.age, sizeof(p.age));
    std::memcpy(at + kLbGpuParticleLifetimeOffset, &p.lifetime, sizeof(p.lifetime));
    const std::uint32_t word = p.alive ? 1u : 0u;
    std::memcpy(at + kLbGpuParticleAliveOffset, &word, sizeof(word));
    std::memcpy(at + kLbGpuParticleSeedOffset, &p.seed, sizeof(p.seed));
    std::memcpy(at + kLbGpuParticleCustom0Offset, &p.custom0, sizeof(p.custom0));
    std::memcpy(at + kLbGpuParticleCustom1Offset, &p.custom1, sizeof(p.custom1));
    std::memcpy(at + kLbGpuParticleCustom2Offset, &p.custom2, sizeof(p.custom2));
}
// #347: the names of an event copy (LiberaEventGetNames, LiberaEventSetNames in the shaders).
inline std::uint32_t gpuEventNames(const void* buffer, std::size_t index) {
    std::uint32_t names = 0;
    std::memcpy(&names, static_cast<const unsigned char*>(buffer) + index * kLbGpuParticleStrideBytes + kLbGpuParticleAliveOffset, sizeof(names));
    return names;
}
inline void setGpuEventNames(void* buffer, std::size_t index, std::uint32_t names) {
    std::memcpy(static_cast<unsigned char*>(buffer) + index * kLbGpuParticleStrideBytes + kLbGpuParticleAliveOffset, &names, sizeof(names));
}

// #394: a CPU particle on its way to the GPU has only the rows its draw reads. The layout word says which: the number of
// rows in the lowest bits, then one bit for each row that can be absent. 0 is the full record above.
inline constexpr std::uint32_t kLbGpuUploadRowsMask = 15u;
inline constexpr std::uint32_t kLbGpuUploadVelocityBit = 16u;
inline constexpr std::uint32_t kLbGpuUploadColorBit = 32u;
// The fixed attributes such a particle has, one bit for each packet slot.
inline constexpr std::uint32_t kLbGpuUploadReads = 1u << kLbGpuParticlePositionSlot | 1u << kLbGpuParticleAgeSlot | 1u << kLbGpuParticleLifetimeSlot | 1u << kLbGpuParticleSizeSlot | 1u << kLbGpuParticleVelocitySlot | 1u << kLbGpuParticleRotationSlot | 1u << kLbGpuParticleColorSlot;
// The layout for a packet that reads these attributes.
constexpr std::uint32_t gpuUploadLayout(std::uint32_t reads) {
    std::uint32_t layout = 2u;
    if ((reads & (1u << kLbGpuParticleVelocitySlot | 1u << kLbGpuParticleRotationSlot)) != 0u) layout += kLbGpuUploadVelocityBit + 1u;
    if ((reads & (1u << kLbGpuParticleColorSlot)) != 0u) layout += kLbGpuUploadColorBit + 1u;
    return layout;
}
// Whether a layout word from outside is one of these.
constexpr bool gpuUploadKnown(std::uint32_t layout) {
    return layout == 2u + ((layout & kLbGpuUploadVelocityBit) != 0u ? kLbGpuUploadVelocityBit + 1u : 0u) + ((layout & kLbGpuUploadColorBit) != 0u ? kLbGpuUploadColorBit + 1u : 0u);
}
constexpr std::uint32_t gpuUploadWords(std::uint32_t layout) { return (layout & kLbGpuUploadRowsMask) * 4u; }
// Writes one particle and returns where the next one starts. source has a function for each attribute, by lane; only those
// of the rows that are there are called.
template <class Source> std::uint32_t* writeGpuUpload(std::uint32_t* out, std::uint32_t layout, const Source& source) {
    {
        const float row[4] = {source.position(0), source.position(1), source.position(2), source.age()};
        std::memcpy(out, row, sizeof(row));
        out += 4;
    }
    // Seed: the bits of the sprite's random value, 0 to 1.
    {
        const float row[4] = {source.lifetime(), source.seed(), source.size(0), source.size(1)};
        std::memcpy(out, row, sizeof(row));
        out += 4;
    }
    if ((layout & kLbGpuUploadVelocityBit) != 0u) {
        const float row[4] = {source.velocity(0), source.velocity(1), source.velocity(2), source.rotation()};
        std::memcpy(out, row, sizeof(row));
        out += 4;
    }
    if ((layout & kLbGpuUploadColorBit) != 0u) {
        const float row[4] = {source.color(0), source.color(1), source.color(2), source.color(3)};
        std::memcpy(out, row, sizeof(row));
        out += 4;
    }
    return out;
}
// What a shader reads from such a buffer. For tests.
inline LbGpuParticleValues readGpuUpload(const std::uint32_t* buffer, std::size_t index, std::uint32_t layout) {
    const auto* at = buffer + index * gpuUploadWords(layout);
    LbGpuParticleValues p;
    p.alive = true;
    std::memcpy(&p.position, at + 0, sizeof(p.position));
    std::memcpy(&p.age, at + 3, sizeof(p.age));
    at += 4;
    std::memcpy(&p.lifetime, at + 0, sizeof(p.lifetime));
    std::memcpy(&p.seed, at + 1, sizeof(p.seed));
    std::memcpy(&p.size, at + 2, sizeof(p.size));
    at += 4;
    if ((layout & kLbGpuUploadVelocityBit) != 0u) {
        std::memcpy(&p.velocity, at + 0, sizeof(p.velocity));
        std::memcpy(&p.rotation, at + 3, sizeof(p.rotation));
        at += 4;
    }
    for (auto& lane : p.color) lane = 1.0f;
    if ((layout & kLbGpuUploadColorBit) != 0u) {
        std::memcpy(&p.color, at + 0, sizeof(p.color));
        at += 4;
    }
    return p;
}

} // namespace liberafx::gpu
