// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
// The rows of a drawn instance, 16 bytes each (docs/design/shared-plugin-code.md, 2.9).
#pragma once

#include <cstdint>

namespace liberafx::gpu {

inline constexpr std::uint32_t kLbDrawnRowBytes = 16u;

// The rows of an instance.
inline constexpr std::uint32_t kLbInstanceRowCount = 4u;
inline constexpr std::uint32_t kLbInstanceBytes = kLbInstanceRowCount * kLbDrawnRowBytes;
inline constexpr std::uint32_t kLbInstanceTransform0 = 0u; // model to host, a column vector from the right, the translation in w. Three rows of zeros: nothing is drawn
inline constexpr std::uint32_t kLbInstanceTransform1 = 1u;
inline constexpr std::uint32_t kLbInstanceTransform2 = 2u;
inline constexpr std::uint32_t kLbInstanceColor = 3u; // the colour of the Render Graph (a sprite's channels 0 to 3)

// The rows of the second buffer of a sprite.
inline constexpr std::uint32_t kLbSpriteChannelsRowCount = 4u;
inline constexpr std::uint32_t kLbSpriteChannelsBytes = kLbSpriteChannelsRowCount * kLbDrawnRowBytes;
inline constexpr std::uint32_t kLbSpriteChannelsRectCurrent = 0u; // channels 4 to 7: the flipbook's rectangle
inline constexpr std::uint32_t kLbSpriteChannelsRectNext = 1u; // channels 8 to 11: the next one
inline constexpr std::uint32_t kLbSpriteChannelsFlipbook = 2u; // channels 12 to 15: blend, frame position, frame count, phase
inline constexpr std::uint32_t kLbSpriteChannelsParticle = 3u; // channels 16 to 19: age, normalized age, lifetime, random

} // namespace liberafx::gpu
