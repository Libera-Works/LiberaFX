#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// #574 The box of a decal from a row of its Render Graph, for CPU and GPU particles (docs/design/shared-plugin-code.md, 2.9). The engine
// brings it from effect space to its own and places its decal.
namespace liberafx::decal {

// Where a row has position, xAxis, yAxis, zAxis, size (three numbers each) and color (four): the order of the draw's render slots.
enum Slot : std::uint32_t { Position, XAxis, YAxis, ZAxis, Size, Colour, SlotCount };

struct Box final {
    // Effect space, row-major, for column vectors: the columns are the axes times the size (metres), then the centre. The picture's right is
    // +X, its top +Z, and it is projected along -Y.
    std::array<double, 12> rows{};
    std::array<float, 4> color{};
};

// For Godot, whose decal is smoothstep(fade, 1, cosine * 0.5 + 0.5) strong where its axis and the surface have this cosine: the fade that ends at
// maxAngle (degrees), 0 to 0.999; 90 and more: no fade.
inline auto normalFade(double maxAngle) noexcept -> float
{
    if (!(maxAngle < 90)) return 0;
    const auto end = std::cos(maxAngle * 3.14159265358979323846 / 180) * 0.5 + 0.5;
    return static_cast<float>(end > 0.999 ? 0.999 : end);
}

// #647 Which of two decals on one surface covers the other: the one with the higher number. An engine has one number for each decal and no
// distance that counts, so the Global Order decides first, then the place in the Draw Stack; the 1023rd place and all after it share one.
inline constexpr auto kLbPlacesInGlobalOrder = 1024u;
inline constexpr auto sortOrder(std::int32_t globalOrder, std::uint32_t order) noexcept -> std::int32_t
{
    return globalOrder * static_cast<std::int32_t>(kLbPlacesInGlobalOrder) + static_cast<std::int32_t>(std::min(order, kLbPlacesInGlobalOrder - 1));
}

// For Godot, which sorts decals by their distance to the camera, the nearest last: how much nearer one counts, in the host's units. 100 m for a
// place, so that it wins over the distance between two decals of one view.
inline constexpr auto sortDistance(std::int32_t sortOrder, double unitsPerMetre) noexcept -> double
{
    return sortOrder * 100.0 * (unitsPerMetre > 0 ? unitsPerMetre : 1.0);
}

// A smaller box draws nothing. Cubic metres.
inline constexpr auto kLbSmallestVolume = 1e-12;

// plain: no material is connected. Its colour is that of a surface, 0 to 1; a material gets the full value, for its glow (#647).
// False: there is no decal. The box has no volume, as that of a dead slot's zero row, or a number is not finite.
template <class Real, class Index>
auto box(const Real* row, const Index* slots, Box& out, bool plain = false) noexcept -> bool
{
    auto finite = true;
    const auto read = [&](std::size_t slot, std::size_t lane) {
        const auto value = static_cast<double>(row[static_cast<std::size_t>(slots[slot]) + lane]);
        finite = finite && std::isfinite(value);
        return value;
    };
    auto made = Box{};
    auto& m = made.rows;
    for (auto lane = std::size_t{}; lane < 3; ++lane)
    {
        for (auto axis = std::size_t{}; axis < 3; ++axis) m[lane * 4 + axis] = read(XAxis + axis, lane) * read(Size, axis);
        m[lane * 4 + 3] = read(Position, lane);
    }
    for (auto lane = std::size_t{}; lane < 4; ++lane) made.color[lane] = static_cast<float>(read(Colour, lane));
    if (plain) for (auto& value : made.color) value = std::clamp(value, 0.f, 1.f);
    const auto volume = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);
    if (!finite || !std::isfinite(volume) || std::abs(volume) < kLbSmallestVolume) return false;
    out = made;
    return true;
}

} // namespace liberafx::decal
