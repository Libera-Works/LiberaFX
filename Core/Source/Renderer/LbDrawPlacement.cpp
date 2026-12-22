// #139 draw placement rules shared by every adapter (liberafx/engine/Renderer/LbDrawPlacement.h).
#include "liberafx/engine/Renderer/LbDrawPlacement.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace liberafx::host {

namespace draw_placement_detail {
using Vector = std::array<double, 3>;

auto column(const HostTransform& m, int axis) -> Vector
{
    return {m[axis], m[4 + axis], m[8 + axis]};
}

auto length(const Vector& v) -> double
{
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

auto apply(const HostTransform& m, const Vector& p) -> Vector
{
    return {m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3], m[4] * p[0] + m[5] * p[1] + m[6] * p[2] + m[7],
        m[8] * p[0] + m[9] * p[1] + m[10] * p[2] + m[11]};
}

// The inverse of an affine transform (the bottom row is taken as 0 0 0 1). False when singular.
auto inverse(const HostTransform& m, HostTransform& out) -> bool
{
    const auto a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    const auto determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!std::isfinite(determinant) || determinant == 0) return false;
    const auto s = 1 / determinant;
    const HostTransform r{(e * i - f * h) * s, (c * h - b * i) * s, (b * f - c * e) * s, 0,
        (f * g - d * i) * s, (a * i - c * g) * s, (c * d - a * f) * s, 0,
        (d * h - e * g) * s, (b * g - a * h) * s, (a * e - b * d) * s, 0, 0, 0, 0, 1};
    out = r;
    for (auto row = 0; row < 3; ++row)
        out[row * 4 + 3] = -(r[row * 4] * m[3] + r[row * 4 + 1] * m[7] + r[row * 4 + 2] * m[11]);
    return true;
}

auto multiply(const HostTransform& l, const HostTransform& r) -> HostTransform
{
    auto out = HostTransform{};
    for (auto row = 0; row < 4; ++row)
        for (auto col = 0; col < 4; ++col)
            for (auto k = 0; k < 4; ++k) out[row * 4 + col] += l[row * 4 + k] * r[k * 4 + col];
    return out;
}
} // namespace draw_placement_detail
using namespace draw_placement_detail;

auto resolveBounds(const draw::Bounds& bounds, const CoordinateBasis& basis, const HostTransform& owner,
    const std::array<double, 3>& cameraPosition, const HostTransform& instance, const Box& measured, Box& out) noexcept
    -> bool
{
    auto toInstance = HostTransform{};
    if (!inverse(instance, toInstance)) return false;
    auto result = measured;
    if (bounds.mode != draw::BoundsMode::Auto)
    {
        // The eight corners in the owner's host space (Camera: world axes at the camera), then in instance space.
        auto center = Vector{}, extent = Vector{};
        if (convertCoordinates(basis, SpatialValueKind::Position, true, bounds.center.data(), 3, center.data()) !=
                Result::Ok ||
            convertCoordinates(basis, SpatialValueKind::Vector, true, bounds.extent.data(), 3, extent.data()) !=
                Result::Ok)
            return false;
        for (auto& value : extent) value = std::abs(value);
        auto frame = owner;
        if (bounds.mode == draw::BoundsMode::Camera)
            frame = {1, 0, 0, cameraPosition[0], 0, 1, 0, cameraPosition[1], 0, 0, 1, cameraPosition[2], 0, 0, 0, 1};
        const auto local = multiply(toInstance, frame);
        for (auto corner = 0; corner < 8; ++corner)
        {
            const auto point = apply(local, {center[0] + ((corner & 1) ? extent[0] : -extent[0]),
                center[1] + ((corner & 2) ? extent[1] : -extent[1]), center[2] + ((corner & 4) ? extent[2] : -extent[2])});
            for (auto axis = 0; axis < 3; ++axis)
            {
                result.min[axis] = corner == 0 ? point[axis] : std::min(result.min[axis], point[axis]);
                result.max[axis] = corner == 0 ? point[axis] : std::max(result.max[axis], point[axis]);
            }
        }
    }
    // Padding: metres on every side, measured along each of the instance's axes.
    const auto padding = bounds.padding * (basis.unitsPerMetre > 0 ? basis.unitsPerMetre : 1.0);
    if (padding > 0)
        for (auto axis = 0; axis < 3; ++axis)
        {
            const auto scale = length(column(instance, axis));
            if (!(scale > 0)) return false;
            result.min[axis] -= padding / scale;
            result.max[axis] += padding / scale;
        }
    constexpr auto limit = static_cast<double>(std::numeric_limits<float>::max()) / 4;
    for (auto axis = 0; axis < 3; ++axis)
        if (!std::isfinite(result.min[axis]) || !std::isfinite(result.max[axis]) || std::abs(result.min[axis]) > limit ||
            std::abs(result.max[axis]) > limit || result.max[axis] < result.min[axis])
            return false;
    out = result;
    return true;
}

} // namespace liberafx::host
