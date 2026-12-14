#include "liberafx/math/LbFloatPolicy.h"
#include "liberafx/math/LbFastMath.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

// #144 Fast math (the FSin family). Float only: every step is one IEEE float operation (or an exact integer/bit
// operation), written in a fixed order with contraction off, so x64 and ARM64 give the same bits. The polynomials are
// minimax fits of lower degree than the accurate functions in LbDeterministicMath.cpp. The same algorithm, constant
// for constant, is the .lsl module (Runtime/Shared/Shaders/GpuShared/GpuMath.lsl) and the C# twin
// (Gpu/LiberaGpu.Core/GpuFastMath.cs). docs/design/vm-typed-values.md, "Fast math".
namespace liberafx::math::fast
{
namespace fast_math_detail
{
constexpr auto twoOverPi = 0.636619772f;
// pi/2 in two parts: 1.5703125 has 8 significant bits, so n * part1 is exact for |n| < 2^16.
constexpr auto halfPi1 = 1.5703125f;
constexpr auto halfPi2 = 4.83826794897e-4f;
// Beyond this, the reduction loses its exactness: the angle is first wrapped by 2 pi in float (deterministic, coarse).
constexpr auto reductionLimit = 65536.0f;
constexpr auto twoPi = 6.28318531f;
constexpr auto inverseTwoPi = 0.159154943f;
constexpr auto log2e = 1.44269504f;
constexpr auto ln2High = 0.693359375f;
constexpr auto ln2Low = -2.12194440e-4f;
constexpr auto sqrtHalf = 0.707106781f;
constexpr auto halfPi = 1.57079633f;
constexpr auto pi = 3.14159265f;
constexpr auto sixthPi = 0.523598776f;
constexpr auto sqrt3 = 1.73205081f;
constexpr auto tanTwelfthPi = 0.267949194f;
constexpr auto quietNaN = std::numeric_limits<float>::quiet_NaN();
constexpr auto infinity = std::numeric_limits<float>::infinity();

auto bits(float value) noexcept -> std::uint32_t
{
    auto result = std::uint32_t{};
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

auto fromBits(std::uint32_t value) noexcept -> float
{
    auto result = 0.0f;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

auto finite(float value) noexcept -> bool
{
    return (bits(value) & 0x7f800000u) != 0x7f800000u;
}

struct Reduced final
{
    float r = 0;
    int quadrant = 0;
};

// floor of a float in int range, exactly (the same value as std::floor, without the library call).
auto floorToInt(float v) noexcept -> int
{
    auto i = static_cast<int>(v);
    if (static_cast<float>(i) > v) --i;
    return i;
}

auto reduce(float x) noexcept -> Reduced
{
    if (x > reductionLimit || x < -reductionLimit)
    {
        // Each pass shrinks |x| by 2^-23 or more: six reach the reduction range from any finite float.
        for (auto pass = 0; pass < 6; ++pass)
        {
            if (x > reductionLimit || x < -reductionLimit) x = x - twoPi * std::floor(x * inverseTwoPi);
        }
    }
    const auto k = floorToInt(x * twoOverPi + 0.5f);
    const auto n = static_cast<float>(k);
    const auto r = (x - n * halfPi1) - n * halfPi2;
    return {r, k & 3};
}

auto kernelSin(float r) noexcept -> float
{
    const auto z = r * r;
    return r + (r * z) * (-1.666337740e-01f + z * 8.162947385e-03f);
}

auto kernelCos(float r) noexcept -> float
{
    const auto z = r * r;
    return (1.0f - 0.5f * z) + (z * z) * (4.166104861e-02f + z * -1.364823070e-03f);
}

// 2^n for n in [-252, 254] as two exact power-of-two factors.
auto scale(float value, int n) noexcept -> float
{
    const auto half = n / 2;
    const auto rest = n - half;
    return (value * fromBits(static_cast<std::uint32_t>(half + 127) << 23)) *
           fromBits(static_cast<std::uint32_t>(rest + 127) << 23);
}

auto expKernel(float x) noexcept -> float
{
    const auto k = floorToInt(x * log2e + 0.5f);
    const auto n = static_cast<float>(k);
    const auto r = (x - n * ln2High) - n * ln2Low;
    const auto p = (1.0f + r) + (r * r) * (4.999920177e-01f +
        r * (1.666713329e-01f + r * (4.189449810e-02f + r * 8.312040658e-03f)));
    return scale(p, k);
}

// Natural log of a finite x > 0.
auto logKernel(float x) noexcept -> float
{
    auto exponentBias = 0;
    if (x < std::numeric_limits<float>::min())
    {
        x = x * 8388608.0f;  // 2^23: subnormals become normal, exactly
        exponentBias = -23;
    }
    const auto word = bits(x);
    auto exponent = static_cast<int>(word >> 23) - 127 + exponentBias;
    auto mantissa = fromBits((word & 0x007fffffu) | 0x3f800000u);
    if (mantissa > 2.0f * sqrtHalf)
    {
        mantissa = mantissa * 0.5f;
        exponent = exponent + 1;
    }
    const auto f = mantissa - 1.0f;
    const auto s = f / (2.0f + f);
    const auto z = s * s;
    const auto twoS = 2.0f * s;
    const auto fraction = twoS + (twoS * z) * (3.333339152e-01f + z * (1.998831355e-01f + z * 1.494919857e-01f));
    const auto e = static_cast<float>(exponent);
    return e * ln2High + (e * ln2Low + fraction);
}

// atan of t in [0, 1].
auto atanUnit(float t) noexcept -> float
{
    auto offset = 0.0f;
    if (t > tanTwelfthPi)
    {
        t = (t * sqrt3 - 1.0f) / (t + sqrt3);
        offset = sixthPi;
    }
    const auto z = t * t;
    return offset + (t + (t * z) * (-3.330297064e-01f + z * 1.863118385e-01f));
}
} // namespace fast_math_detail

using namespace fast_math_detail;

// Quadrants select without branches (random angles would mispredict a switch): the same values as
// q 0: s, 1: c, 2: -s, 3: -c for sine and q 0: c, 1: -s, 2: -c, 3: s for cosine.
auto sin(float x) noexcept -> float
{
    if (!finite(x)) return quietNaN;
    if (x == 0.0f) return x;
    const auto reduced = reduce(x);
    const auto s = kernelSin(reduced.r);
    const auto c = kernelCos(reduced.r);
    const auto value = (reduced.quadrant & 1) ? c : s;
    return (reduced.quadrant & 2) ? -value : value;
}

auto cos(float x) noexcept -> float
{
    if (!finite(x)) return quietNaN;
    const auto reduced = reduce(x);
    const auto s = kernelSin(reduced.r);
    const auto c = kernelCos(reduced.r);
    const auto value = (reduced.quadrant & 1) ? s : c;
    return ((reduced.quadrant + 1) & 2) ? -value : value;
}

auto tan(float x) noexcept -> float
{
    if (!finite(x)) return quietNaN;
    if (x == 0.0f) return x;
    const auto reduced = reduce(x);
    const auto s = kernelSin(reduced.r);
    const auto c = kernelCos(reduced.r);
    return (reduced.quadrant & 1) ? -c / s : s / c;
}

auto exp(float x) noexcept -> float
{
    if (x != x) return quietNaN;
    if (x > 88.7228394f) return infinity;
    if (x < -103.972084f) return 0.0f;
    return expKernel(x);
}

auto log(float x) noexcept -> float
{
    if (x != x || x < 0.0f) return quietNaN;
    if (x == 0.0f) return -infinity;
    if (x == infinity) return infinity;
    return logKernel(x);
}

auto pow(float x, float y) noexcept -> float
{
    if (y == 0.0f || x == 1.0f) return 1.0f;
    if (x != x || y != y) return quietNaN;
    const auto integral = std::floor(y) == y;
    const auto odd = integral && std::floor(y * 0.5f) * 2.0f != y;
    auto magnitude = x;
    auto sign = 1.0f;
    if (x < 0.0f || (x == 0.0f && std::signbit(x)))
    {
        if (!integral && x != 0.0f) return quietNaN;
        magnitude = -x;
        if (odd) sign = -1.0f;
    }
    if (!finite(y))
    {
        if (magnitude == 1.0f) return 1.0f;
        return (magnitude < 1.0f) == (y > 0.0f) ? 0.0f : infinity;
    }
    if (magnitude == 0.0f) return sign * (y > 0.0f ? 0.0f : infinity);
    if (magnitude == infinity) return sign * (y > 0.0f ? infinity : 0.0f);
    const auto exponent = y * logKernel(magnitude);
    if (exponent > 88.7228394f) return sign * infinity;
    if (exponent < -103.972084f) return sign * 0.0f;
    return sign * expKernel(exponent);
}

auto atan2(float y, float x) noexcept -> float
{
    if (x != x || y != y) return quietNaN;
    const auto yNegative = std::signbit(y);
    const auto ay = yNegative ? -y : y;
    const auto ax = std::signbit(x) ? -x : x;
    auto angle = 0.0f;
    if (ay == 0.0f) angle = std::signbit(x) ? pi : 0.0f;
    else if (ax == infinity && ay == infinity) angle = std::signbit(x) ? 2.35619449f : 0.785398163f;
    else if (ax == infinity) angle = std::signbit(x) ? pi : 0.0f;
    else if (ay == infinity || ax == 0.0f) angle = halfPi;
    else
    {
        angle = ay > ax ? halfPi - atanUnit(ax / ay) : atanUnit(ay / ax);
        if (std::signbit(x)) angle = pi - angle;
    }
    return yNegative ? -angle : angle;
}

auto rsqrt(float x) noexcept -> float
{
    if (x != x || x < 0.0f) return quietNaN;
    if (x == 0.0f) return std::signbit(x) ? -infinity : infinity;
    if (x == infinity) return 0.0f;
    auto factor = 1.0f;
    if (x < std::numeric_limits<float>::min())
    {
        x = x * 16777216.0f;  // 2^24, exact; rsqrt scales by 2^12
        factor = 4096.0f;
    }
    auto y = fromBits(0x5f375a86u - (bits(x) >> 1));
    const auto halfX = 0.5f * x;
    y = y * (1.5f - (halfX * y) * y);
    y = y * (1.5f - (halfX * y) * y);
    return y * factor;
}

auto sqrt(float x) noexcept -> float
{
    if (x != x || x < 0.0f) return quietNaN;
    if (x == 0.0f || x == infinity) return x;
    return x * rsqrt(x);
}
} // namespace liberafx::math::fast
