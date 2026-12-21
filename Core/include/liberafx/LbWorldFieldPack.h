#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

// World Field bindings packed for the GPU (world_field::pack, Core/Source/Fields/LbWorldField.h) are resolved
// in effect world. Each GPU consumer (a GPU particle system, a Fluid 2D or a Fluid 3D) samples them in
// its own simulation space, which its Draw Matrix maps to effect world (#92). Before uploading a scope's
// block for one consumer, an engine rewrites the block's header with that consumer's Draw Matrix.
namespace liberafx::world_field_pack
{
inline constexpr std::size_t kLbHeaderWords = 32;

// matrix: the consumer's Draw Matrix, row-major with column vectors (translation at 3, 7, 11), effect
// space; null means identity. Writes effect-to-world rows 0..2 at words 2..13 and their inverse at
// 14..25. False (block unchanged) when the block has no header or the matrix is singular or not finite.
// #144 stage 5: the World Field has its own origin F; Core packs the effect's offset O - F at words 28..30,
// and it is added to the translation here (in double), so engines pass the Draw Matrix unchanged.
inline bool setConsumerMatrix(std::uint32_t *words, std::size_t count, const double *matrix) noexcept
{
    static constexpr double identity[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (!words || count < kLbHeaderWords) return false;
    double shifted[16]{};
    for (auto i = 0; i < 16; ++i) shifted[i] = matrix ? matrix[i] : identity[i];
    for (auto axis = 0; axis < 3; ++axis)
    {
        float offset = 0;
        std::memcpy(&offset, words + 28 + axis, sizeof offset);
        shifted[axis * 4 + 3] += static_cast<double>(offset);
    }
    const double *m = shifted;
    for (auto i = 0; i < 12; ++i)
        if (!std::isfinite(m[i])) return false;
    // Affine inverse: inverse of the 3x3 part, then -inverse * translation.
    const double a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], k = m[10];
    const double c00 = e * k - f * h, c01 = c * h - b * k, c02 = b * f - c * e;
    const double det = a * c00 + d * c01 + g * c02;
    if (!std::isfinite(det) || std::abs(det) < 1e-20) return false;
    const double inv = 1.0 / det;
    double r[12]{};
    r[0] = c00 * inv;
    r[1] = c01 * inv;
    r[2] = c02 * inv;
    r[4] = (f * g - d * k) * inv;
    r[5] = (a * k - c * g) * inv;
    r[6] = (c * d - a * f) * inv;
    r[8] = (d * h - e * g) * inv;
    r[9] = (b * g - a * h) * inv;
    r[10] = (a * e - b * d) * inv;
    for (auto row = 0; row < 3; ++row)
        r[row * 4 + 3] = -(r[row * 4] * m[3] + r[row * 4 + 1] * m[7] + r[row * 4 + 2] * m[11]);
    const auto bits = [](double value) {
        const auto single = static_cast<float>(value);
        std::uint32_t out = 0;
        std::memcpy(&out, &single, sizeof out);
        return out;
    };
    for (auto i = 0; i < 12; ++i)
    {
        words[2 + i] = bits(m[i]);
        words[14 + i] = bits(r[i]);
    }
    return true;
}
} // namespace liberafx::world_field_pack
