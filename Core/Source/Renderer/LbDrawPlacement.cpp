// #139 draw placement rules shared by every adapter (liberafx/engine/Renderer/LbDrawPlacement.h), and the way back from a
// draw to its Bounds (#413, LbDrawnBox.h).
#include "liberafx/engine/Renderer/LbDrawPlacement.h"
#include "liberafx/engine/Renderer/LbDrawnBox.h"

#include <algorithm>
#include <cmath>
#include <cstring>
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

// Camera: a frame at the camera with the world's axes. Otherwise the owner's.
auto boxFrame(draw::BoundsMode mode, const HostTransform& owner, const Vector& camera) -> HostTransform
{
    if (mode != draw::BoundsMode::Camera) return owner;
    return {1, 0, 0, camera[0], 0, 1, 0, camera[1], 0, 0, 1, camera[2], 0, 0, 0, 1};
}
} // namespace draw_placement_detail
using namespace draw_placement_detail;

auto axesOf(const CoordinateBasis& basis) noexcept -> HostTransform
{
    auto axes = HostTransform{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    for (auto axis = 0; axis < 3; ++axis)
    {
        auto unit = Vector{}, column = Vector{};
        unit[axis] = 1;
        // A basis that does not convert leaves a column of zeros: such axes have no inverse, and no box.
        if (convertCoordinates(basis, SpatialValueKind::Vector, true, unit.data(), 3, column.data()) != Result::Ok) continue;
        for (auto row = 0; row < 3; ++row) axes[row * 4 + axis] = column[row];
    }
    return axes;
}

auto resolveBounds(const draw::Bounds& bounds, const HostTransform& axes, const HostTransform& owner,
    Places cameras, const HostTransform& instance, const Box& measured, Box& out) noexcept -> bool
{
    auto toInstance = HostTransform{};
    if (!inverse(instance, toInstance)) return false;
    const auto units = length(column(axes, 0));
    if (!(units > 0)) return false;
    auto result = measured;
    if (bounds.mode != draw::BoundsMode::Auto)
    {
        auto any = false;
        // The box in the owner's host space (Camera: world axes at the camera), then in instance space.
        const auto place = [&](const Vector& camera)
        {
            const auto local = multiply(multiply(toInstance, boxFrame(bounds.mode, owner, camera)), axes);
            const auto center = apply(local, bounds.center);
            for (auto axis = 0; axis < 3; ++axis)
            {
                auto half = 0.0;
                for (auto from = 0; from < 3; ++from) half += std::abs(local[axis * 4 + from] * bounds.extent[from]);
                result.min[axis] = any ? std::min(result.min[axis], center[axis] - half) : center[axis] - half;
                result.max[axis] = any ? std::max(result.max[axis], center[axis] + half) : center[axis] + half;
            }
            any = true;
        };
        if (bounds.mode != draw::BoundsMode::Camera) place({});
        else
            for (const auto& camera : cameras)
                if (std::isfinite(camera[0]) && std::isfinite(camera[1]) && std::isfinite(camera[2])) place(camera);
        if (!any) return false;
    }
    // Padding: metres on every side, measured along each of the instance's axes.
    const auto padding = bounds.padding * units;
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

auto drawnBoxRows(draw::BoundsMode mode, const CoordinateBasis& basis, const HostTransform& owner,
    const std::array<double, 3>& cameraPosition, const std::array<double, 3>& origin, std::array<double, 12>& out) noexcept
    -> bool
{
    // Box space to the host's world: the basis, then the frame; and back.
    auto back = HostTransform{};
    if (!inverse(multiply(boxFrame(mode, owner, cameraPosition), axesOf(basis)), back)) return false;
    const auto place = host::apply(back, origin); // not std::apply
    for (auto row = 0; row < 3; ++row)
    {
        for (auto column = 0; column < 3; ++column) out[row * 4 + column] = back[row * 4 + column];
        out[row * 4 + 3] = place[row];
    }
    return true;
}

auto decodeDrawnBox(const std::uint32_t* words, Box& out) noexcept -> bool
{
    if (!words) return false;
    double values[kLbDrawnBoxWords]{};
    for (auto index = 0u; index < kLbDrawnBoxWords; ++index)
    {
        if (words[index] == 0) return false;
        // DrawnBox.lsl LiberaDrawnKey: a negative number's bits are turned round, the others have the highest bit set.
        const auto bits = (words[index] & 0x80000000u) != 0 ? words[index] & 0x7FFFFFFFu : ~words[index];
        auto value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        if (!std::isfinite(value)) return false;
        values[index] = value;
    }
    for (auto axis = std::size_t{}; axis < 3; ++axis)
    {
        out.max[axis] = values[axis];
        out.min[axis] = -values[axis + 3];
    }
    return true;
}

} // namespace liberafx::host
