#include "liberafx/engine/PointSets/LbPointSet.h"
#include "../Math/LbDeterministicMath.h"
#include <algorithm>
#include <cmath>

// #102 Point Texture (docs/design/morph-colors.md §2.4): the one sampling rule every engine texture goes through.
namespace liberafx::point_set {
namespace point_set_texture_detail {
double decodeSrgb(std::uint8_t value) noexcept
{
    const auto c = value / 255.0;
    return c <= 0.04045 ? c / 12.92 : liberafx::math::deterministic::pow((c + 0.055) / 1.055, 2.4);
}

// Texel index and blend weight along one axis: centres at (i + 0.5) / size.
void axis(double coordinate, std::uint32_t size, bool clamp, std::uint32_t& i0, std::uint32_t& i1, double& t) noexcept
{
    if (!clamp) coordinate -= std::floor(coordinate);
    const auto x = coordinate * size - 0.5;
    const auto f = std::floor(x);
    t = x - f;
    const auto n = static_cast<long long>(size);
    auto a = static_cast<long long>(f), b = a + 1;
    if (clamp)
    {
        a = std::clamp(a, 0LL, n - 1);
        b = std::clamp(b, 0LL, n - 1);
    }
    else
    {
        a = ((a % n) + n) % n;
        b = ((b % n) + n) % n;
    }
    i0 = static_cast<std::uint32_t>(a);
    i1 = static_cast<std::uint32_t>(b);
}
} // namespace point_set_texture_detail
using namespace point_set_texture_detail;

void sampleTexture(const Texture* texture, double u, double v, bool clamp, double* rgba) noexcept
{
    for (auto lane = 0; lane < 4; ++lane) rgba[lane] = 0;
    if (!texture || texture->width == 0 || texture->height == 0 ||
        texture->rgba.size() < std::size_t{texture->width} * texture->height * 4 || !std::isfinite(u) || !std::isfinite(v))
        return;
    std::uint32_t x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    double tx = 0, ty = 0;
    axis(u, texture->width, clamp, x0, x1, tx);
    axis(v, texture->height, clamp, y0, y1, ty);
    const auto texel = [&](std::uint32_t x, std::uint32_t y, int lane) {
        const auto byte = texture->rgba[(std::size_t{y} * texture->width + x) * 4 + lane];
        return texture->srgb && lane < 3 ? decodeSrgb(byte) : byte / 255.0;
    };
    for (auto lane = 0; lane < 4; ++lane)
    {
        const auto top = texel(x0, y0, lane) * (1 - tx) + texel(x1, y0, lane) * tx;
        const auto bottom = texel(x0, y1, lane) * (1 - tx) + texel(x1, y1, lane) * tx;
        rgba[lane] = top * (1 - ty) + bottom * ty;
    }
}
}
