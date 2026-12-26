#pragma once

// The draw of a Fluid 3D for one camera (docs/design/fluid-3d.md section 5): the constants of the SDK modules fluid-3d-volume,
// fluid-3d-volume-lit and fluid-3d-extent that come from the settings and from where the box and the camera are. An engine adds its
// matrices and how its depth picture is read.

#include "liberafx/engine/Fields/LbFluid3D.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace liberafx::gpu {

// Host positions may be relative to any point, the same one for the box and the eye.
struct Fluid3DDrawView {
    std::array<double, 16> domainToHost{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // column-major, affine
    std::array<double, 3> eye{};              // host axes
    std::array<double, 3> forward{0, 0, 1};   // the direction of view, length 1, host axes
    std::uint32_t cells[3] = {0, 0, 0};       // texels of the volume textures
    std::uint32_t orthographic = 0;
};

// Each float4 has the name of the module's constant.
struct Fluid3DDrawConstants {
    std::array<float, 4> camera{};  // the eye in the box (w 1); orthographic: the direction to the viewer (w 0)
    std::array<float, 4> grid{}, domain{}, color{}, look{}, light{};
    std::array<float, 4> forward{}; // how far a place of the box lies along the direction of view: dot(xyz, place) + w
};
static_assert(sizeof(Fluid3DDrawConstants) == 7 * 16, "The draw constants have no padding.");

// The light of a fluid that is not lit (fluid-3d-volume): towards it, along the axes of the box.
inline constexpr std::array<float, 4> kLbFluid3DPlainLight{0.35f, 1, 0.25f, 0};

// False: the box is flat or not finite, so there is nothing to draw.
inline auto makeFluid3DDraw(const Fluid3DSettings& s, const Fluid3DDrawView& view, Fluid3DDrawConstants& out) noexcept -> bool
{
    const auto& m = view.domainToHost;
    const auto at = [&](int row, int column) { return m[static_cast<std::size_t>(column * 4 + row)]; };
    const auto cofactor = [&](int row, int column) {
        const auto r0 = (row + 1) % 3, r1 = (row + 2) % 3, c0 = (column + 1) % 3, c1 = (column + 2) % 3;
        return at(r0, c0) * at(r1, c1) - at(r0, c1) * at(r1, c0);
    };
    const auto determinant = at(0, 0) * cofactor(0, 0) + at(0, 1) * cofactor(0, 1) + at(0, 2) * cofactor(0, 2);
    if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12) return false;
    auto c = Fluid3DDrawConstants{};
    for (auto axis = 0; axis < 3; ++axis)
    {
        auto local = 0.0, along = 0.0;
        for (auto row = 0; row < 3; ++row)
        {
            const auto index = static_cast<std::size_t>(row);
            local += cofactor(row, axis) / determinant * (view.orthographic ? -view.forward[index] : view.eye[index] - at(row, 3));
            along += view.forward[index] * at(row, axis);
        }
        c.camera[static_cast<std::size_t>(axis)] = static_cast<float>(local);
        c.forward[static_cast<std::size_t>(axis)] = static_cast<float>(along);
    }
    auto distance = 0.0;
    for (auto row = 0; row < 3; ++row) distance += view.forward[static_cast<std::size_t>(row)] * (at(row, 3) - view.eye[static_cast<std::size_t>(row)]);
    c.camera[3] = view.orthographic ? 0.0f : 1.0f;
    c.forward[3] = static_cast<float>(distance);
    c.grid = {static_cast<float>(view.cells[0]), static_cast<float>(view.cells[1]), static_cast<float>(view.cells[2]), static_cast<float>(s.marchSteps)};
    c.domain = {s.domainWidth, s.domainHeight, s.domainDepth, s.absorption};
    c.color = {s.colorR, s.colorG, s.colorB, s.colorA};
    c.look = {static_cast<float>(s.model), std::max(s.sourceTemperature, 1e-3f), s.emission, s.foam};
    c.light = kLbFluid3DPlainLight;
    out = c;
    return true;
}

}
