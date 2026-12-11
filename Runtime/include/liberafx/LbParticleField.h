#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

// Particle Field (docs/design/field-kinds.md §10.6): a Field made from one particle system's particles, gathered into
// an axis-aligned grid of at most 64 cells an axis and 32768 in all. Every particle adds itself to the 8 cells around
// it with trilinear (cloud-in-cell) weights, as fixed-point integers, so the sums never depend on the order the
// particles arrive in. The CPU (native Core) and the GPU (shader SDK module GpuFieldGather, integer atomics) run the
// same float arithmetic below, so both fill the same grid from the same grid coordinates.
//
// A cell is 4 words: the weight sum (density) and three value sums (velocity or a custom attribute, in effect space).
//   weight: floor(w * 32768 + 0.5)                          (unsigned; at most 65536 particles: < 2^31)
//   value:  floor(clamp(v, -511, 511) * w * 64 + 0.5)        (two's complement int32; |sum| < 2^31)
// Engines read the GPU grid back asynchronously and hand it to libera_spawnable_host_set_particle_field_source.
namespace liberafx::particle_field
{
inline constexpr std::uint32_t kLbWordsPerCell = 4;
inline constexpr std::uint32_t kLbMaxParticles = 65536;
inline constexpr std::uint32_t kLbMaxAxisCells = 64, kLbMaxCells = 32768;
inline constexpr float kLbWeightScale = 32768.0f, kLbValueScale = 64.0f, kLbValueLimit = 511.0f;

enum class Channel : std::uint8_t
{
    Density = 0,   // Force pushes away from crowded cells (down the density gradient)
    Velocity = 1,  // the particles' mean velocity
    Attribute = 2, // the mean of a custom attribute (1 to 3 lanes)
};

// The grid of a Particle Field: dims = ceil(2 * half / cell) an axis (1..64), centred on the Field's offset.
inline bool gridDims(const double half[3], double cell, std::uint32_t dims[3]) noexcept
{
    if (!(cell > 0) || !std::isfinite(cell)) return false;
    auto total = 1.0;
    for (auto axis = 0; axis < 3; ++axis)
    {
        if (!(half[axis] > 0) || !std::isfinite(half[axis])) return false;
        const auto count = std::max(1.0, std::ceil(2 * half[axis] / cell));
        if (count > kLbMaxAxisCells) return false;
        dims[axis] = static_cast<std::uint32_t>(count);
        total *= count;
    }
    return total <= kLbMaxCells;
}

// Adds one particle at grid coordinates g (cell centres at i + 0.5) to cells (kLbWordsPerCell words a cell, x fastest).
// The GPU kernel (GpuFieldGather.lsl, LiberaGpuFieldGatherScatter) is this function line by line.
inline void scatter(const float g[3], const float value[3], bool hasValue, const std::uint32_t dims[3], std::uint32_t *cells) noexcept
{
    for (auto axis = 0; axis < 3; ++axis)
        if (!(g[axis] >= -1.0f && g[axis] <= static_cast<float>(dims[axis]) + 1.0f)) return;
    float f[3];
    int base[3];
    for (auto axis = 0; axis < 3; ++axis)
    {
        const auto u = g[axis] - 0.5f;
        const auto floored = std::floor(u);
        f[axis] = u - floored;
        base[axis] = static_cast<int>(floored);
    }
    for (auto corner = 0u; corner < 8u; ++corner)
    {
        const std::uint32_t high[3] = {corner & 1u, (corner >> 1u) & 1u, (corner >> 2u) & 1u};
        int c[3];
        auto inside = true;
        for (auto axis = 0; axis < 3; ++axis)
        {
            c[axis] = base[axis] + static_cast<int>(high[axis]);
            inside = inside && c[axis] >= 0 && c[axis] < static_cast<int>(dims[axis]);
        }
        if (!inside) continue;
        const auto wx = high[0] == 1u ? f[0] : 1.0f - f[0];
        const auto wy = high[1] == 1u ? f[1] : 1.0f - f[1];
        const auto wz = high[2] == 1u ? f[2] : 1.0f - f[2];
        const auto w = wx * wy * wz;
        const auto weight = static_cast<std::uint32_t>(std::floor(w * kLbWeightScale + 0.5f));
        if (weight == 0u) continue;
        const auto at = (static_cast<std::uint32_t>(c[0]) +
                         dims[0] * (static_cast<std::uint32_t>(c[1]) + dims[1] * static_cast<std::uint32_t>(c[2]))) * kLbWordsPerCell;
        cells[at] += weight;
        if (!hasValue) continue;
        for (auto lane = 0; lane < 3; ++lane)
        {
            const auto v = std::isfinite(value[lane]) ? value[lane] : 0.0f;
            const auto q = static_cast<std::int32_t>(std::floor(std::clamp(v, -kLbValueLimit, kLbValueLimit) * w * kLbValueScale + 0.5f));
            std::uint32_t bits = 0;
            std::memcpy(&bits, &q, sizeof bits);
            cells[at + 1 + static_cast<std::uint32_t>(lane)] += bits;
        }
    }
}

// The GPU gather pass's constants GridRow0..2 (shader SDK module GpuFieldGather): simulation position -> grid
// coordinates, translation in the fourth lane. drawMatrix: the GPU system's Draw Matrix (simulation space -> effect
// world; row-major with column vectors; null = identity). boxMin and cell come from the program's particleFields entry.
inline bool gridFromSimulation(const double *drawMatrix, const double boxMin[3], double cell, float rows[12]) noexcept
{
    static constexpr double identity[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const double *m = drawMatrix ? drawMatrix : identity;
    if (!(cell > 0) || !std::isfinite(cell)) return false;
    for (auto row = 0; row < 3; ++row)
    {
        if (!std::isfinite(boxMin[row])) return false;
        for (auto column = 0; column < 4; ++column)
        {
            const auto value = m[row * 4 + column];
            if (!std::isfinite(value)) return false;
            rows[row * 4 + column] = static_cast<float>((column == 3 ? value - boxMin[row] : value) / cell);
        }
    }
    return true;
}
} // namespace liberafx::particle_field
