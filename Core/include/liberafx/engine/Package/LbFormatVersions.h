#pragma once

#include <cstdint>

// Every file, package and binary format the runtime reads. Prerelease rule (docs/design/format-versions.md):
// all formats stay at version 1 until RC and there are no old-format readers; the tool and the runtimes
// always ship together and binaries are re-cooked. Mirrors Editor/Models/FormatVersions.cs in the editor.
namespace liberafx::formatVersions {

// LFXP spawnable package container layout.
inline constexpr std::uint16_t kLbSpawnablePackageBinary = 1;
// Spawnable group package ("packageVersion" inside LFXP).
inline constexpr std::uint32_t kLbSpawnablePackage = 1;
// VFX program bytecode (LBVM header).
inline constexpr std::uint16_t kLbVfxProgram = 1;
// CPU particle package payload.
inline constexpr std::uint32_t kLbCpuParticlePackage = 1;
// CPU particle render configuration JSON ("cpuParticleVersion").
inline constexpr std::uint32_t kLbCpuParticleRenderConfiguration = 1;
// LFGE block: the GPU work of a scope in LFXP, or a .lfxgpu bundle (Editor/Assets/Package/Blocks.json).
inline constexpr std::uint32_t kLbGpuBlock = 1;
// GPU particle programs, as the GPU layout states it (libera_gpu_layout).
inline constexpr std::uint32_t kLbGpuMetadata = 1;
// LGPK GPU register packet header.
inline constexpr std::uint32_t kLbGpuPacket = 1;
// LFBK baked data file (.lfxbake).
inline constexpr std::uint32_t kLbBakedData = 1;
// LFRS render target slot block, which only Core writes and reads (docs/design/slot-list-binary.md).
inline constexpr std::uint32_t kLbTargetSlotBlock = 1;

} // namespace liberafx::formatVersions
