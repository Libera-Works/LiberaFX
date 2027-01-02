#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

// World Field bindings packed for the GPU (world_field::pack, Core/Source/Fields/LbWorldField.h) are resolved
// in effect world. Each GPU consumer (a GPU particle system, a Fluid 2D or a Fluid 3D) samples them in
// its own simulation space, which its Draw Matrix maps to effect world (#92). Before uploading a scope's
// block for one consumer, an engine rewrites the block's header with that consumer's Draw Matrix.
namespace liberafx::world_field_pack
{
inline constexpr std::size_t kLbHeaderWords = 32, kLbFieldRowWords = 24;
// Word 1: the number of Fields, and above it the number of field rows before the words that never change (stillWords; 0: there are none).
inline constexpr std::uint32_t kLbFieldCountMask = 0xFFFFu;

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

// For a consumer that is scaled to nothing: its matrix has no inverse, and setConsumerMatrix is false. No Field is there for it, so every
// reading is 0, as where no Field reaches. The Point Sets of the block stay: they do not ask where the consumer is.
inline void hideFields(std::uint32_t *words, std::size_t count) noexcept
{
    if (words && count >= kLbHeaderWords) words[1] &= ~kLbFieldCountMask;
}

// #513: words of a block that stay the same as long as the effect plays: the distances of an SDF Field. They stand before all words
// whose number can change, so their place stays too. Send them once to a buffer, and again only when still(...) says something else.
// They begin with their number and a key of their content, then come the grids.
struct StillWords final
{
    std::uint32_t at = 0, count = 0, key = 0; // count 0: there are none
    bool operator==(const StillWords &other) const noexcept { return at == other.at && count == other.count && key == other.key; }
};

inline StillWords stillWords(const std::uint32_t *words, std::size_t count) noexcept
{
    if (!words || count < kLbHeaderWords || (words[1] >> 16) == 0) return {};
    const auto at = kLbHeaderWords + (words[1] >> 16) * kLbFieldRowWords;
    if (at + 2 > count || words[at] < 2 || words[at] > count - at) return {};
    return {static_cast<std::uint32_t>(at), words[at], words[at + 1]};
}

// #455: the grids of fluids in a block. Their cells never cross the CPU: the block lists the grids that it reads, and behind
// its last word the engine keeps a place for each (blockWords). Once the fluids of the frame have stepped, and before the
// words go to the GPU, the engine calls placeFluidGrid with the placement that the grid was made with, and then copies the
// grid to `cells`. A grid that is not placed stands still.
// Word 31: 0, or where the list is: a count, then for each grid 9 words (id, header, other effect, dims.xyz, shift.xyz).
inline constexpr std::size_t kLbFluidGridsWord = 31, kLbFluidHeaderWords = 28, kLbFluidGridWords = 9;
// In a fluid's header: 1 when the fourth number of a cell is packFluidCell (LbFluidField.h), 0 when it is the density.
inline constexpr std::size_t kLbFluidPackedWord = 19;

struct FluidGridRead final
{
    std::uint32_t grid = 0;       // SpawnableHost::setFluidGrid gave this id to the fluid
    std::uint32_t header = 0;     // the first of the kLbFluidHeaderWords words that placeFluidGrid writes
    std::uint32_t cells = 0;      // the first word of its cells in the buffer (4 floats a cell, x fastest)
    std::uint32_t cellCount = 0;
    // The fluid plays in another effect. Effects have no order, so its reader takes the grid of the frame before.
    bool otherEffect = false;
};

inline std::uint32_t fluidGridCount(const std::uint32_t *words, std::size_t count) noexcept
{
    if (!words || count < kLbHeaderWords) return 0;
    const std::size_t list = words[kLbFluidGridsWord];
    if (list < kLbHeaderWords || list >= count) return 0;
    return words[list] <= (count - list - 1) / kLbFluidGridWords ? words[list] : 0u;
}

// Grid `index` of the block. Cells of 4 words start at a multiple of 4, so a buffer of float4 can be copied to them.
inline bool fluidGrid(const std::uint32_t *words, std::size_t count, std::uint32_t index, FluidGridRead &out) noexcept
{
    if (index >= fluidGridCount(words, count)) return false;
    auto at = (count + 3) / 4 * 4;
    const auto *entry = words + words[kLbFluidGridsWord] + 1;
    for (std::uint32_t i = 0; ; ++i, entry += kLbFluidGridWords)
    {
        const auto cellCount = std::size_t{entry[3]} * entry[4] * entry[5];
        if (cellCount > (std::numeric_limits<std::uint32_t>::max() - at) / 4) return false;
        if (i == index)
        {
            out.grid = entry[0];
            out.header = entry[1];
            out.cells = static_cast<std::uint32_t>(at);
            out.cellCount = static_cast<std::uint32_t>(cellCount);
            out.otherEffect = entry[2] != 0;
            return out.header + kLbFluidHeaderWords <= count;
        }
        at += cellCount * 4;
    }
}

// The words that the buffer of this block needs: its own, and the places of the grids.
inline std::size_t blockWords(const std::uint32_t *words, std::size_t count) noexcept
{
    auto last = FluidGridRead{};
    const auto grids = fluidGridCount(words, count);
    return grids != 0 && fluidGrid(words, count, grids - 1, last) ? std::size_t{last.cells} + std::size_t{last.cellCount} * 4 : count;
}

// Writes the header of grid `index`: where its box is, how its velocity turns, and where its cells are. domainToEffect maps
// the fluid's domain metres to its effect's space (row-major, column vectors); the grid fills [boxMin, boxMin + boxSize].
// False when the matrix is not finite or dims are not those of the block (the grid stands still), or when the fluid is
// scaled to nothing: then the header is written too, and no point is inside.
inline bool placeFluidGrid(std::uint32_t *words, std::size_t count, std::uint32_t index, const double *domainToEffect,
    const double *boxMin, const double *boxSize, const std::uint32_t *dims) noexcept
{
    auto read = FluidGridRead{};
    if (!domainToEffect || !boxMin || !boxSize || !dims || !fluidGrid(words, count, index, read)) return false;
    const auto *entry = words + words[kLbFluidGridsWord] + 1 + std::size_t{index} * kLbFluidGridWords;
    // Cells to world: the domain's axes a cell long, from the corner of the box.
    double m[3][4]{};
    for (auto row = 0; row < 3; ++row)
    {
        float shift = 0;
        std::memcpy(&shift, entry + 6 + row, sizeof shift);
        m[row][3] = domainToEffect[row * 4 + 3] + static_cast<double>(shift);
        for (auto column = 0; column < 3; ++column)
        {
            if (dims[column] == 0 || dims[column] != entry[3 + column]) return false;
            m[row][column] = domainToEffect[row * 4 + column] * boxSize[column] / dims[column];
            m[row][3] += domainToEffect[row * 4 + column] * boxMin[column];
        }
    }
    const auto minor = [&](int r0, int r1, int c0, int c1) { return m[r0][c0] * m[r1][c1] - m[r0][c1] * m[r1][c0]; };
    const double cofactors[3][3] = {{minor(1, 2, 1, 2), -minor(0, 2, 1, 2), minor(0, 1, 1, 2)},
        {-minor(1, 2, 0, 2), minor(0, 2, 0, 2), -minor(0, 1, 0, 2)}, {minor(1, 2, 0, 1), -minor(0, 2, 0, 1), minor(0, 1, 0, 1)}};
    const auto det = m[0][0] * cofactors[0][0] + m[0][1] * cofactors[1][0] + m[0][2] * cofactors[2][0];
    if (!std::isfinite(det)) return false;
    // Scaled to nothing, or too small for a float: every point is one cell outside, and no cells are read.
    const auto nowhere = [&] {
        const float outside[12] = {0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1};
        std::memcpy(words + read.header, outside, sizeof outside);
        words[read.header + 15] = 0;
        return false;
    };
    if (det == 0) return nowhere();
    float out[24]{};
    for (auto row = 0; row < 3; ++row)
    {
        auto offset = 0.0;
        for (auto column = 0; column < 3; ++column)
        {
            const auto value = cofactors[row][column] / det;
            offset -= value * m[column][3];
            out[row * 4 + column] = static_cast<float>(value);
            out[12 + row * 4 + column] = static_cast<float>(domainToEffect[row * 4 + column]);
        }
        out[row * 4 + 3] = static_cast<float>(offset);
    }
    for (const auto value : out)
        if (!std::isfinite(value)) return nowhere();
    auto *header = words + read.header;
    std::memcpy(header, out, 12 * sizeof(float));
    for (auto k = 0; k < 3; ++k) header[12 + k] = dims[k];
    header[15] = read.cells;
    std::memcpy(header + 16, out + 12, 12 * sizeof(float));
    header[kLbFluidPackedWord] = 1;
    return true;
}
} // namespace liberafx::world_field_pack
