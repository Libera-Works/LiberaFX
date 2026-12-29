// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
// The GPU particle record (docs/design/particle-layout.md).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace liberafx::gpu {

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

// Value types by packet slot: Position, Velocity, Color, Size, Rotation, Age, Lifetime, Alive, Seed.
inline constexpr std::array<std::uint32_t, 9> kLbGpuAttributeTypes = {
    5u, 5u, 6u, 4u, 0u, 0u, 0u, 3u, 2u
};

// A particle is rows of 16 bytes, the elements of its buffer. The layout word of a program says which it has: their number in
// the lowest bits, then one bit for each row that can be absent.
inline constexpr std::uint32_t kLbGpuParticleRowBytes = 16u;
inline constexpr std::uint32_t kLbGpuParticleRowsMask = 63u;
inline constexpr std::uint32_t kLbGpuParticleVelocityBit = 64u;
inline constexpr std::uint32_t kLbGpuParticleColorBit = 128u;
// #394: uploaded CPU particles. All of them are alive, one with a Lifetime of 0 too.
inline constexpr std::uint32_t kLbGpuParticleUploadedBit = 256u;
// A particle with every row: an event copy, and what a readback for tests gives (fullGpuParticles).
inline constexpr std::uint32_t kLbGpuFullParticleLayout = 196u;
inline constexpr std::uint32_t kLbGpuFullParticleRows = 4u;
inline constexpr std::uint32_t kLbGpuFullParticleBytes = 64u;
// The most rows of a particle, those of its named attributes included (limit gpu-particle-stride).
inline constexpr std::uint32_t kLbGpuMaxParticleRows = 32u;
constexpr std::uint32_t gpuParticleRows(std::uint32_t layout) { return layout & kLbGpuParticleRowsMask; }
constexpr std::uint32_t gpuParticleWords(std::uint32_t layout) { return gpuParticleRows(layout) * 4u; }
constexpr std::uint32_t gpuParticleBytes(std::uint32_t layout) { return gpuParticleRows(layout) * kLbGpuParticleRowBytes; }
// The rows of the fixed attributes. Those of the named ones come after them.
constexpr std::uint32_t gpuParticleFixedRows(std::uint32_t layout) {
    return 2u + ((layout & kLbGpuParticleVelocityBit) != 0u ? 1u : 0u) + ((layout & kLbGpuParticleColorBit) != 0u ? 1u : 0u);
}
// The layout of a particle that stores these fixed attributes, one bit for each packet slot. Add the rows of the named ones.
constexpr std::uint32_t gpuParticleLayout(std::uint32_t attributes) {
    std::uint32_t layout = 2u;
    if ((attributes & (1u << kLbGpuParticleVelocitySlot | 1u << kLbGpuParticleRotationSlot)) != 0u) layout += kLbGpuParticleVelocityBit + 1u;
    if ((attributes & (1u << kLbGpuParticleColorSlot)) != 0u) layout += kLbGpuParticleColorBit + 1u;
    return layout;
}
// Whether a word from outside is the layout of a program.
constexpr bool gpuParticleLayoutKnown(std::uint32_t layout) {
    return (layout & ~(kLbGpuParticleRowsMask | kLbGpuParticleVelocityBit | kLbGpuParticleColorBit)) == 0u && gpuParticleRows(layout) >= gpuParticleFixedRows(layout) &&
        gpuParticleRows(layout) <= kLbGpuMaxParticleRows;
}
// The fixed attributes that an uploaded CPU particle has, one bit for each packet slot, and the layout for a packet that reads
// some of them.
inline constexpr std::uint32_t kLbGpuUploadReads = 1u << kLbGpuParticlePositionSlot | 1u << kLbGpuParticleAgeSlot | 1u << kLbGpuParticleLifetimeSlot | 1u << kLbGpuParticleSizeSlot | 1u << kLbGpuParticleVelocitySlot | 1u << kLbGpuParticleRotationSlot | 1u << kLbGpuParticleColorSlot;
constexpr std::uint32_t gpuUploadLayout(std::uint32_t reads) { return gpuParticleLayout(reads) | kLbGpuParticleUploadedBit; }
constexpr bool gpuUploadLayoutKnown(std::uint32_t layout) {
    return (layout & kLbGpuParticleUploadedBit) != 0u && gpuParticleLayoutKnown(layout & ~kLbGpuParticleUploadedBit);
}

// One particle of a buffer, as values. Readbacks and tests decode with this and with nothing else.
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
};
inline std::size_t gpuParticleCount(std::size_t bytes, std::uint32_t layout = kLbGpuFullParticleLayout) { return bytes / gpuParticleBytes(layout); }
inline LbGpuParticleValues readGpuParticle(const void* buffer, std::size_t index, std::uint32_t layout = kLbGpuFullParticleLayout) {
    const auto* at = static_cast<const unsigned char*>(buffer) + index * gpuParticleBytes(layout);
    LbGpuParticleValues p;
    std::memcpy(&p.position, at + 0, sizeof(p.position));
    std::memcpy(&p.age, at + 12, sizeof(p.age));
    at += kLbGpuParticleRowBytes;
    std::memcpy(&p.lifetime, at + 0, sizeof(p.lifetime));
    std::memcpy(&p.seed, at + 4, sizeof(p.seed));
    std::memcpy(&p.size, at + 8, sizeof(p.size));
    at += kLbGpuParticleRowBytes;
    if ((layout & kLbGpuParticleVelocityBit) != 0u) {
        std::memcpy(&p.velocity, at + 0, sizeof(p.velocity));
        std::memcpy(&p.rotation, at + 12, sizeof(p.rotation));
        at += kLbGpuParticleRowBytes;
    }
    for (auto& lane : p.color) lane = 1.0f;
    if ((layout & kLbGpuParticleColorBit) != 0u) {
        std::memcpy(&p.color, at + 0, sizeof(p.color));
    }
    p.alive = (layout & kLbGpuParticleUploadedBit) != 0u || p.lifetime > 0.0f;
    return p;
}
// A dead particle is stored with a Lifetime of 0.
inline void writeGpuParticle(void* buffer, std::size_t index, const LbGpuParticleValues& values, std::uint32_t layout = kLbGpuFullParticleLayout) {
    auto* at = static_cast<unsigned char*>(buffer) + index * gpuParticleBytes(layout);
    auto p = values;
    if (!p.alive) p.lifetime = 0.0f;
    std::memset(at, 0, gpuParticleBytes(layout));
    std::memcpy(at + 0, &p.position, sizeof(p.position));
    std::memcpy(at + 12, &p.age, sizeof(p.age));
    at += kLbGpuParticleRowBytes;
    std::memcpy(at + 0, &p.lifetime, sizeof(p.lifetime));
    std::memcpy(at + 4, &p.seed, sizeof(p.seed));
    std::memcpy(at + 8, &p.size, sizeof(p.size));
    at += kLbGpuParticleRowBytes;
    if ((layout & kLbGpuParticleVelocityBit) != 0u) {
        std::memcpy(at + 0, &p.velocity, sizeof(p.velocity));
        std::memcpy(at + 12, &p.rotation, sizeof(p.rotation));
        at += kLbGpuParticleRowBytes;
    }
    if ((layout & kLbGpuParticleColorBit) != 0u) {
        std::memcpy(at + 0, &p.color, sizeof(p.color));
    }
}
// count particles of a program's buffer, each with every row.
inline void fullGpuParticles(void* full, const void* buffer, std::size_t count, std::uint32_t layout) {
    for (std::size_t index = 0; index < count; ++index) writeGpuParticle(full, index, readGpuParticle(buffer, index, layout));
}
// #347: the names of an event copy, which has them in the place of its Lifetime (LiberaEventCopy in the shaders).
inline std::uint32_t gpuEventNames(const void* buffer, std::size_t index) {
    return static_cast<std::uint32_t>(readGpuParticle(buffer, index).lifetime);
}
inline void setGpuEventNames(void* buffer, std::size_t index, std::uint32_t names) {
    auto p = readGpuParticle(buffer, index);
    p.lifetime = static_cast<float>(names);
    p.alive = names != 0u;
    writeGpuParticle(buffer, index, p);
}
// Writes the fixed rows of one uploaded particle, sets the named ones to 0 and returns where the next particle starts. source has
// a function for each attribute, by lane; only those of the rows that are there are called.
template <class Source> std::uint32_t* writeGpuUpload(std::uint32_t* out, std::uint32_t layout, const Source& source) {
    auto* const next = out + gpuParticleWords(layout);
    {
        const float row[4] = {source.position(0), source.position(1), source.position(2), source.age()};
        std::memcpy(out, row, sizeof(row));
        out += 4;
    }
    {
        // Seed: the bits of the sprite's random value, 0 to 1.
        const float row[4] = {source.lifetime(), source.seed(), source.size(0), source.size(1)};
        std::memcpy(out, row, sizeof(row));
        out += 4;
    }
    if ((layout & kLbGpuParticleVelocityBit) != 0u) {
        const float row[4] = {source.velocity(0), source.velocity(1), source.velocity(2), source.rotation()};
        std::memcpy(out, row, sizeof(row));
        out += 4;
    }
    if ((layout & kLbGpuParticleColorBit) != 0u) {
        const float row[4] = {source.color(0), source.color(1), source.color(2), source.color(3)};
        std::memcpy(out, row, sizeof(row));
        out += 4;
    }
    for (; out != next; ++out) *out = 0u;
    return next;
}

} // namespace liberafx::gpu
