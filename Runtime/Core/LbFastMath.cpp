#include "liberafx/math/LbFloatPolicy.h"
#include "liberafx/math/LbFastMath.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

// #144 Fast math (the FSin family). Float only: every step is one IEEE float operation (or an exact integer/bit
// operation), written in a fixed order with contraction off, so x64 and ARM64 give the same bits. One reduction and
// one low-degree minimax polynomial per function, without branches on the data. The same algorithm, constant for
// constant, is the .lsl module (Runtime/Shared/Shaders/GpuShared/LiberaMath.lsl, LiberaMathF*) and the C# twin
// (Gpu/LiberaGpu.Core/GpuShaderMath.cs, F*). docs/design/vm-typed-values.md, "Fast math".
namespace liberafx::math::fast
{
namespace fast_math_detail
{
constexpr auto inversePi = 0.318309886f;
// pi in two parts: 3.140625 has 8 significant bits, so n * part1 is exact for |n| < 2^16.
constexpr auto pi1 = 3.140625f;
constexpr auto pi2 = 9.67653589793e-4f;
// Beyond this the reduction loses its exactness: the angle is first wrapped by 2 pi in float.
constexpr auto reductionLimit = 65536.0f;
constexpr auto twoPiHigh = 6.283203125f;    // 2 pi to 16 significant bits
constexpr auto twoPiLow = -1.7817598e-05f;  // the next 16 bits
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

// floor of a float in int range, exactly (the same value as std::floor, without the library call).
auto floorToInt(float v) noexcept -> int
{
    const auto i = static_cast<int>(v);
    return i - static_cast<int>(static_cast<float>(i) > v);  // a compare, not a branch
}

#if defined(_MSC_VER)
#define LIBERAFX_FAST_MATH_COLD __declspec(noinline)
#else
#define LIBERAFX_FAST_MATH_COLD __attribute__((noinline, cold))
#endif

// Angles beyond the reduction range are wrapped by 2 pi in float first: x -= m 2 pi, with m = floor(x / 2 pi) cut to
// its top 8 significant bits (toward zero) and 2 pi in two 16-bit parts. Every product m * part is then exact, so a
// GPU compiler that fuses the multiply-subtract (FMA) gets the same bits as separate operations. Each pass shrinks |x|
// by 2^7 or more, so 24 reach the range from any finite float: deterministic and bounded, only coarser. Kept out of
// line, so the common path of sin/cos stays a few register instructions without spills.
LIBERAFX_FAST_MATH_COLD auto wrap(float x) noexcept -> float
{
    for (auto pass = 0; pass < 24; ++pass)
    {
        if (x > reductionLimit || x < -reductionLimit)
        {
            const auto m = fromBits(bits(std::floor(x * inverseTwoPi)) & 0xffff0000u);
            x = (x - m * twoPiHigh) - m * twoPiLow;
        }
    }
    return x;
}

// One reduction by pi: x = k pi + r with |r| <= pi/2 (plus rounding). The result comes back as r with the parity of
// k as a sign factor of +1 or -1 (a float multiply by it is exact): no struct through memory, no branch.
inline auto reduce(float x, float& sign) noexcept -> float
{
    if (x > reductionLimit || x < -reductionLimit) x = wrap(x);
    const auto k = floorToInt(x * inversePi + 0.5f);
    const auto n = static_cast<float>(k);
    sign = static_cast<float>(1 - ((k & 1) << 1));
    return (x - n * pi1) - n * pi2;
}

// Minimax over |r| <= pi/2: sine odd degree 7 (8.8e-7 absolute), cosine even degree 8 (9.5e-8; cos 0 is exactly 1).
auto kernelSin(float r) noexcept -> float
{
    const auto z = r * r;
    // r * (1 + z p) rather than r + r z p: the product keeps the sign of a zero r (-0 + +0 would give +0).
    return r * (1.0f + z * (-1.666567820e-01f + z * (8.312325728e-03f + z * -1.849089354e-04f)));
}

auto kernelCos(float r) noexcept -> float
{
    const auto z = r * r;
    return (1.0f - 0.5f * z) + (z * z) * (4.166543642e-02f + z * (-1.386518512e-03f + z * 2.337801498e-05f));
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

// sin(k pi + r) = (-1)^k sin r, cos(k pi + r) = (-1)^k cos r, tan(k pi + r) = tan r. A non-finite input gives
// NaN through x - x (inf - inf), without a test on the bits.
auto sin(float x) noexcept -> float
{
    if (!(x - x == 0.0f)) return quietNaN;
    auto sign = 0.0f;
    const auto r = reduce(x, sign);
    return kernelSin(r) * sign;
}

auto cos(float x) noexcept -> float
{
    if (!(x - x == 0.0f)) return quietNaN;
    auto sign = 0.0f;
    const auto r = reduce(x, sign);
    return kernelCos(r) * sign;
}

auto tan(float x) noexcept -> float
{
    if (!(x - x == 0.0f)) return quietNaN;
    auto sign = 0.0f;
    const auto r = reduce(x, sign);
    return kernelSin(r) / kernelCos(r);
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
} // namespace liberafx::math::fast

#undef LIBERAFX_FAST_MATH_COLD
