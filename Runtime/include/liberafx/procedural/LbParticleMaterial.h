#pragma once
#include "liberafx/LbProceduralPixel.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace liberafx::procedural {
inline constexpr std::size_t particleMaterialColumns = 256;
inline constexpr std::size_t particleMaterialTexels = sizeof(LibraParticleMaterialValues) / (4 * sizeof(float));
inline constexpr std::size_t particleMaterialWidth = particleMaterialColumns * particleMaterialTexels;
inline constexpr auto particleMaterialRows(std::size_t count) -> std::size_t
{
    return (count + particleMaterialColumns - 1) / particleMaterialColumns;
}
// Portable RGBA32F program texture: four texels per row. All metadata is
// represented exactly as finite floats, including all 32 seed bits.
inline auto materialProgramTexels(const LibraProceduralPixelOperation* operations, std::size_t count)
    -> std::array<float, LIBRA_PIXEL_MAX_OPERATIONS * 16>
{
    auto output = std::array<float, LIBRA_PIXEL_MAX_OPERATIONS * 16>{};
    for (auto i = std::size_t{}; i < count && i < LIBRA_PIXEL_MAX_OPERATIONS; ++i)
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
