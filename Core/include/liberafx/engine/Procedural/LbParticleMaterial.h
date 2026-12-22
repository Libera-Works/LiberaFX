#pragma once
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Procedural/LbPixelProgram.h"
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
// A program's rows as an RGBA32F texture: row n is the texel (n % width, n / width). width is always the same, so that a
// shader needs no size; the texels after the last row are 0.
inline constexpr std::size_t kLbProgramTextureWidth = kPixelRowTextureWidth;
inline constexpr auto programTextureHeight(std::size_t rows) -> std::size_t
{
    return rows == 0 ? 1 : (rows + kLbProgramTextureWidth - 1) / kLbProgramTextureWidth;
}
// What a draw gives its shader as the program's count: one more than the steps, as 0 means no program and a program that is one
// constant has no step.
inline auto programCount(const LiberaProceduralPixelProgram& program) -> std::uint32_t { return program.stepCount + 1; }
// texels has kLbProgramTextureWidth * programTextureHeight(rowFloats / 4) * 4 floats.
inline void programTexels(const float* rows, std::size_t rowFloats, float* texels)
{
    std::copy(rows, rows + rowFloats, texels);
    std::fill(texels + rowFloats, texels + kLbProgramTextureWidth * programTextureHeight(rowFloats / 4) * 4, 0.0f);
}
}
