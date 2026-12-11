#pragma once
#include "liberafx/LbProceduralPixel.h"
#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace liberafx::procedural {
struct ParticleCustomTextureLayout final {
    std::size_t width = 0, height = 0, floats = 0;
    explicit operator bool() const noexcept { return width != 0 && height != 0; }
};
// Dense particle-major floats. Capacity follows the device's actual texture limits.
inline auto particleCustomTextureLayout(std::size_t particles, std::size_t channels, std::size_t maxDimension)
    -> ParticleCustomTextureLayout
{
    if (!particles || !channels || !maxDimension || particles > SIZE_MAX / channels) return {};
    const auto floats = particles * channels;
    const auto texels = floats / 4 + (floats % 4 != 0);
    const auto width = std::min(texels, maxDimension);
    const auto height = texels / width + (texels % width != 0);
    return height <= maxDimension ? ParticleCustomTextureLayout{width, height, floats} : ParticleCustomTextureLayout{};
}
inline constexpr std::size_t kLbParticleMaterialColumns = 256;
inline constexpr std::size_t kLbParticleMaterialTexels = sizeof(LiberaParticleMaterialValues) / (4 * sizeof(float));
inline constexpr std::size_t kLbParticleMaterialWidth = kLbParticleMaterialColumns * kLbParticleMaterialTexels;
inline constexpr auto particleMaterialRows(std::size_t count) -> std::size_t
{
    return (count + kLbParticleMaterialColumns - 1) / kLbParticleMaterialColumns;
}
// Portable RGBA32F program texture: four texels per row. All metadata is
// represented exactly as finite floats, including all 32 seed bits.
inline auto materialProgramTexels(const LiberaProceduralPixelOperation* operations, std::size_t count)
    -> std::array<float, LIBERA_PIXEL_MAX_OPERATIONS * 16>
{
    auto output = std::array<float, LIBERA_PIXEL_MAX_OPERATIONS * 16>{};
    for (auto i = std::size_t{}; i < count && i < LIBERA_PIXEL_MAX_OPERATIONS; ++i)
    {
        const auto& op = operations[i];
        auto* row = output.data() + i * 16;
        row[0] = static_cast<float>(op.kind + (op.seed & 65535u) * 64u);
        row[1] = static_cast<float>(op.inputA);
        row[2] = static_cast<float>(op.inputB);
        row[3] = static_cast<float>(op.seed >> 16);
        for (auto c = 0u; c < 12; ++c)
        {
            row[c + 4] = op.values[c];
        }
    }
    return output;
}
}
