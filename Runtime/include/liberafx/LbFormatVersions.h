#pragma once

#include <cstdint>

// Every file, package and binary format the runtime reads. Prerelease rule (docs/design/format-versions.md):
// all formats stay at version 1 until RC and there are no old-format readers; the tool and the runtimes
// always ship together and binaries are re-cooked. Mirrors Models/FormatVersions.cs in the editor.
namespace liberafx::formatVersions {

// LFXP spawnable package container layout.
inline constexpr std::uint16_t spawnablePackageBinary = 1;
// Spawnable group package ("packageVersion" inside LFXP).
inline constexpr std::uint32_t spawnablePackage = 1;
// VFX program bytecode (LBVM header).
inline constexpr std::uint16_t vfxProgram = 1;
// CPU particle package payload.
inline constexpr std::uint32_t cpuParticlePackage = 1;
// CPU particle render configuration JSON ("cpuParticleVersion").
inline constexpr std::uint32_t cpuParticleRenderConfiguration = 1;
// GPU executable payload JSON ({"version":…,"programs":[…]}) carried in LFXP.
inline constexpr std::uint32_t gpuExecutablePayload = 1;
// LGPK GPU register packet header.
inline constexpr std::uint32_t gpuPacket = 1;
// GPU particle program metadata JSON.
inline constexpr std::uint32_t gpuMetadata = 1;
// GPU renderer bindings JSON.
inline constexpr std::uint32_t gpuRendererBindings = 1;
// LFBK baked data file (.lfxbake).
inline constexpr std::uint32_t bakedData = 1;

} // namespace liberafx::formatVersions
