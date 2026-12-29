#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"

namespace liberafx::gpu {

// The particle record itself (rows, layout word, attribute slots and types) is generated: LbGpuLayout.generated.h.
inline constexpr std::uint32_t kLbGpuUniformBufferBytes = 48u;
// #225 LGPK (docs/design/vm-typed-values.md, "#225: the concrete GPU format"): a 64-byte header, 32-byte instructions,
// then the constant pool (words, padded to 16 bytes). Registers are words: at most 512 per particle (2 KiB, limit
// gpu-registers), word-major in a uint buffer (Registers[word * capacity + particle]).
inline constexpr std::uint32_t kLbGpuPacketHeaderBytes = 64u;
inline constexpr std::uint32_t kLbGpuInstructionBytes = 32u;
inline constexpr std::uint32_t kLbGpuKernelThreadsX = 64u;
inline constexpr std::uint32_t kLbGpuMaxRegisterWords = 512u;
inline constexpr std::uint32_t kLbGpuMaxInstructions = 16384u;
inline constexpr std::uint32_t kLbGpuMaxConstantWords = 16384u;
// Operand words: 0xffffffff none; else bits 0-23 the word offset, 24-27 the value type, 31 a constant-pool offset.
inline constexpr std::uint32_t kLbGpuNoOperand = 0xffffffffu;
inline constexpr std::uint32_t kLbGpuConstantOperand = 0x80000000u;
inline constexpr auto gpuPacketBytes(std::uint64_t instructions, std::uint64_t constantWords) -> std::uint64_t
{
    return kLbGpuPacketHeaderBytes + instructions * kLbGpuInstructionBytes + (constantWords + 3u) / 4u * 16u;
}
inline constexpr std::uint64_t kLbGpuMaxWorkBytes = 256ull * 1024ull * 1024ull;
inline constexpr std::uint32_t kLbGpuMaxParticlesPerPlayer = 1'000'000u;
inline constexpr std::uint32_t kLbGpuMaxFlowSteps = 64u;
// Texture slots of one GPU Particle program (Spawn + Update): its own textures and Scene Depth each take one (limit gpu-texture-slots, Editor/Assets/Limits/Limits.json; GpuLimits.MaxTextureSlots).
// The kernel binds FlowMap0-3 (GpuParticle.shader.json); more is a compile error.
inline constexpr std::uint32_t kLbGpuMaxFlowResources = 4u;
inline constexpr std::uint32_t kLbGpuMaxFlowBytes = 32u * 1024u * 1024u;
inline constexpr std::uint32_t kLbGpuFlowHeaderBytes = kLbGpuMaxFlowResources * 16u;
// FieldMappings: four float4 rows per texture slot, then the six #128 Owner Discontinuity rows
// (LiberaGpuDiscontinuityRow() in GpuParticle.lsl), then the five #182 Emitter Delta rows: the Delta Matrix rows
// and (Delta Position, 0) (LiberaGpuEmitterDeltaRow(); the host computes them each step, LbGpuEmitterDelta.h), then the eight
// #437 rows of births along the emitter's way (LiberaGpuBirthRow(); SpawnableHost::gpuBirthSpread gives them).
inline constexpr std::uint32_t kLbGpuFieldMappingRowsPerSlot = 4u;
inline constexpr std::uint32_t kLbGpuDiscontinuityRow = kLbGpuMaxFlowResources * kLbGpuFieldMappingRowsPerSlot;
inline constexpr std::uint32_t kLbGpuDiscontinuityRowCount = 6u;
inline constexpr std::uint32_t kLbGpuEmitterDeltaRow = kLbGpuDiscontinuityRow + kLbGpuDiscontinuityRowCount;
inline constexpr std::uint32_t kLbGpuEmitterDeltaRowCount = 5u;
inline constexpr std::uint32_t kLbGpuBirthRow = kLbGpuEmitterDeltaRow + kLbGpuEmitterDeltaRowCount;
inline constexpr std::uint32_t kLbGpuBirthRowCount = 8u;
inline constexpr std::uint32_t kLbGpuFieldMappingRowCount = kLbGpuBirthRow + kLbGpuBirthRowCount;
inline constexpr std::uint32_t kLbGpuPacketVersion = formatVersions::kLbGpuPacket;
inline constexpr std::uint32_t kLbGpuMetadataVersion = formatVersions::kLbGpuMetadata;
inline constexpr double kLbGpuMaxSpawnRate = 1'000'000.0;
inline constexpr std::string_view kLbGpuPacketMagic = "LGPK";
inline constexpr auto gpuAttributeComponents(std::uint32_t type) -> std::uint32_t { return type >= 4 && type <= 6 ? type - 2 : 1; }
inline constexpr auto validGpuAttribute(std::uint32_t slot, std::uint32_t type, std::uint32_t customStride) -> bool
{
    if (slot < kLbGpuAttributeTypes.size()) return kLbGpuAttributeTypes[slot] == type;
    const auto offset = slot - static_cast<std::uint32_t>(kLbGpuAttributeTypes.size());
    return type <= 6 && offset < customStride && gpuAttributeComponents(type) <= customStride - offset;
}
// #225: what a GPU ribbon's points hold of their particles (GpuShared/RibbonPointValues.lsl): at most 16 lanes, each the slot of
// a scalar attribute or of one word of a named one, with its type (0 to 3) from bit 16. An attribute that nothing writes
// has no word: its slot is kLbGpuPointValueNone, and the lane is 0.
inline constexpr std::uint32_t kLbGpuMaxPointValues = 16u;
inline constexpr std::uint32_t kLbGpuPointValueNone = 65535u;
inline constexpr auto gpuPointValue(std::uint32_t slot, std::uint32_t type) -> std::uint32_t { return slot | type << 16; }
inline constexpr auto validGpuPointValue(std::uint32_t value, std::uint32_t customStride) -> bool
{
    const auto slot = value & 65535u, type = value >> 16;
    if (type > 3) return false;
    const auto fixed = static_cast<std::uint32_t>(kLbGpuAttributeTypes.size());
    return slot == kLbGpuPointValueNone || (slot < fixed ? kLbGpuAttributeTypes[slot] == type : slot - fixed < customStride);
}
inline constexpr auto gpuPointValueRows(std::size_t values) -> std::uint32_t { return values ? 1u + (static_cast<std::uint32_t>(values) + 3u) / 4u : 0u; }
inline constexpr auto gpuParticleStorageBytes(std::uint32_t capacity, std::uint32_t layout, std::uint32_t customStride) -> std::uint64_t
{
    return std::uint64_t{capacity} * (gpuParticleBytes(layout) + std::uint64_t{customStride} * sizeof(float));
}
// Two words per RGBA32F texel, each encoded as two exact 16-bit integers.
// This preserves integer bits without relying on floating denormals or NaNs.
inline constexpr auto gpuPresentationStride(std::uint32_t customStride) -> std::uint32_t { return 5u + customStride / 2u + (customStride % 2u != 0); }
inline constexpr auto gpuPresentationColumns(std::uint32_t capacity, std::uint32_t customStride, std::uint32_t maxDimension) -> std::uint32_t
{
    const auto stride = gpuPresentationStride(customStride);
    auto columns = stride <= maxDimension ? maxDimension / stride : 0u;
    if (columns > 64u) columns = 64u;
    if (columns > capacity) columns = capacity;
    return columns && (std::uint64_t{capacity} + columns - 1u) / columns <= maxDimension ? columns : 0u;
}

inline constexpr std::array<std::string_view, 10> kLbGpuUniformNames = {
    "capacity", "count", "spawnStart", "spawnCount", "deltaTime",
    "time", "emitterSeed", "spawnTotal", "emitterPosition", "padding"
};
inline constexpr std::array<std::uint32_t, 10> kLbGpuUniformByteOffsets = {
    0u, 4u, 8u, 12u, 16u, 20u, 24u, 28u, 32u, 44u
};

} // namespace liberafx::gpu
