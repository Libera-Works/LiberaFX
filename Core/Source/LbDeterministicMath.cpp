#include "liberafx/math/LbFloatPolicy.h"
#include "liberafx/math/LbDeterministicMath.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

// #144 deterministic math. Every step below is an IEEE operation with one correctly rounded result (or an exact one),
// written in a fixed order, so any conforming platform produces the same bits. No C library transcendental is called.
namespace liberafx::math::deterministic
{
namespace deterministic_math_detail
{
constexpr auto quietNaN = std::numeric_limits<double>::quiet_NaN();
constexpr auto infinity = std::numeric_limits<double>::infinity();
constexpr auto pi = 3.14159265358979311600e+00;
constexpr auto halfPi = 1.57079632679489655800e+00;
constexpr auto sixthPi = 5.23598775598298815659e-01;
constexpr auto sqrt3 = 1.73205080756887719318e+00;
constexpr auto tanTwelfthPi = 2.67949192431122696e-01;
// pi/2 in three parts of 33 bits each (Cody-Waite): n * part is exact for |n| < 2^20.
constexpr auto halfPi1 = 1.57079632673412561417e+00;
constexpr auto halfPi2 = 6.07710050630396597660e-11;
constexpr auto halfPi3 = 2.02226624871116645580e-21;
constexpr auto twoOverPi = 6.36619772367581382433e-01;
constexpr auto quarterPiBound = 7.854e-01;  // pi/4 plus rounding slack
constexpr auto ln2High = 6.93147180369123816490e-01;
constexpr auto ln2Low = 1.90821492927058770002e-10;
constexpr auto ln2 = 6.93147180559945286227e-01;
constexpr auto inverseLn2 = 1.44269504088896338700e+00;
constexpr auto inverseLn10 = 4.34294481903251816668e-01;
constexpr auto radiansPerDegree = pi / 180.0;
constexpr auto halfSqrt2 = 7.07106781186547572737e-01;

// a[0] + z * (a[1] + z * (a[2] + ...)), evaluated innermost first.
template <std::size_t count>
auto horner(double z, const double (&a)[count]) noexcept -> double
{
    auto result = a[count - 1];
    for (auto index = count - 1; index-- > 0;) result = a[index] + z * result;
    return result;
}

// sin and cos on |r| <= pi/4 (+ a little).
auto kernelSin(double r) noexcept -> double
{
    if (r == 0) return r;  // keeps the sign of zero
    const auto z = r * r;
    constexpr double coefficients[] = {-1.66666666666666324348e-01, 8.33333333332248946124e-03,
        -1.98412698298579493134e-04, 2.75573137070700676789e-06, -2.50507602534068634195e-08, 1.58969099521155010221e-10};
    const auto polynomial = horner(z, coefficients);
    return r + (r * z) * polynomial;
}

auto kernelCos(double r) noexcept -> double
{
    const auto z = r * r;
    constexpr double coefficients[] = {4.16666666666666019037e-02, -1.38888888888741095749e-03,
        2.48015872894767294178e-05, -2.75573143513906633035e-07, 2.08757232129817482790e-09, -1.13596475577881948265e-11};
    const auto polynomial = horner(z, coefficients);
    return (1.0 - 0.5 * z) + (z * z) * polynomial;
}

#if defined(_MSC_VER)
#define LIBERAFX_DETERMINISTIC_MATH_COLD __declspec(noinline)
#else
#define LIBERAFX_DETERMINISTIC_MATH_COLD __attribute__((noinline, cold))
#endif

constexpr auto exactIntegerBound = 4503599627370496.0;  // 2^52: every double at or beyond it is an integer

#if defined(_MSC_VER)
#define LIBERAFX_DETERMINISTIC_MATH_INLINE __forceinline
#else
#define LIBERAFX_DETERMINISTIC_MATH_INLINE inline __attribute__((always_inline))
#endif

inline auto doubleBits(double value) noexcept -> std::uint64_t
{
    auto result = std::uint64_t{};
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

inline auto doubleFromBits(std::uint64_t value) noexcept -> double
{
    auto result = 0.0;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

// condition ? b : a on the bits, and a negation as a sign-bit flip: exact, and no branch to mispredict.
inline auto selectBits(bool condition, double a, double b) noexcept -> double
{
    const auto mask = std::uint64_t{0} - static_cast<std::uint64_t>(condition);
    return doubleFromBits((doubleBits(a) & ~mask) | (doubleBits(b) & mask));
}

inline auto negateIf(bool condition, double value) noexcept -> double
{
    return doubleFromBits(doubleBits(value) ^ (static_cast<std::uint64_t>(condition) << 63));
}

// Quadrant 0..3 of an integral n, exact for |n| < 2^53.
inline auto quadrant(double n) noexcept -> int
{
    if (n < exactIntegerBound && n > -exactIntegerBound) return static_cast<int>(static_cast<long long>(n) & 3);
    const auto q = n - 4.0 * std::floor(n * 0.25);
    return static_cast<int>(q);
}

inline auto withinQuarterPi(double r) noexcept -> bool
{
    return r <= quarterPiBound && r >= -quarterPiBound;
}

// Passes 2 to 8 of the reduction, for remainders one pass left above pi/4 (|x| beyond 2^20 pi/2). Out of line, so
// the common path keeps r and the quadrant in registers.
LIBERAFX_DETERMINISTIC_MATH_COLD auto reduceRadiansFurther(double r, int& q) noexcept -> double
{
    for (auto pass = 1; pass < 8 && !withinQuarterPi(r); ++pass)
    {
        const auto n = std::floor(r * twoOverPi + 0.5);
        r = ((r - n * halfPi1) - n * halfPi2) - n * halfPi3;
        q = (q + quadrant(n)) & 3;
    }
    return r;
}

// x = r + q pi/2 with |r| <= pi/4 (+ a little). One pass is exact for |x| <= 2^20 * pi/2. Larger inputs repeat the
// pass on the remainder (a few passes reach |r| <= pi/4), so the result stays a deterministic sine/cosine in
// [-1, 1], only less accurate. r comes back as the value and q through a reference: no struct through memory.
LIBERAFX_DETERMINISTIC_MATH_INLINE auto reduceRadians(double x, int& q) noexcept -> double
{
    q = 0;
    if (withinQuarterPi(x)) return x;
    const auto n = std::floor(x * twoOverPi + 0.5);
    const auto r = ((x - n * halfPi1) - n * halfPi2) - n * halfPi3;
    q = quadrant(n);
    return withinQuarterPi(r) ? r : reduceRadiansFurther(r, q);
}

// Degrees reduced exactly: fmod and n * 90 are exact for float inputs held in double.
inline auto reduceDegrees(double degrees, int& q) noexcept -> double
{
    const auto wrapped = std::fmod(degrees, 360.0);
    const auto n = std::floor(wrapped / 90.0 + 0.5);
    q = quadrant(n);
    return (wrapped - n * 90.0) * radiansPerDegree;
}

// The quadrant picks and negates on the bits (random angles would mispredict a switch or a branch).
LIBERAFX_DETERMINISTIC_MATH_INLINE void sinCosReduced(double r, int q, double& sine, double& cosine) noexcept
{
    const auto s = kernelSin(r);
    const auto c = kernelCos(r);
    const auto odd = (q & 1) != 0;
    sine = negateIf((q & 2) != 0, selectBits(odd, s, c));
    cosine = negateIf(((q + 1) & 2) != 0, selectBits(odd, c, s));
}

// e^x for |x| <= 745 (callers clamp first). Polynomial on |r| <= ln2/2: the Taylor tail beyond r^13 is below 1e-17.
auto expDouble(double x) noexcept -> double
{
    const auto n = std::floor(x * inverseLn2 + 0.5);
    const auto r = (x - n * ln2High) - n * ln2Low;
    constexpr double coefficients[] = {1.0, 1.0, 1.0 / 2, 1.0 / 6, 1.0 / 24, 1.0 / 120, 1.0 / 720, 1.0 / 5040,
        1.0 / 40320, 1.0 / 362880, 1.0 / 3628800, 1.0 / 39916800, 1.0 / 479001600, 1.0 / 6227020800.0};
    const auto polynomial = horner(r, coefficients);
    return std::ldexp(polynomial, static_cast<int>(n));
}

struct LogParts final
{
    double exponent = 0;  // integer part
    double fraction = 0;  // natural log of the mantissa in [sqrt(0.5), sqrt(2))
};

// Natural log split as exponent * ln2 + fraction, for finite x > 0.
LIBERAFX_DETERMINISTIC_MATH_INLINE auto logParts(double x) noexcept -> LogParts
{
    auto exponent = 0;
    auto mantissa = std::frexp(x, &exponent);
    if (mantissa < halfSqrt2)
    {
        mantissa *= 2;
        --exponent;
    }
    const auto f = mantissa - 1.0;
    const auto s = f / (2.0 + f);
    const auto z = s * s;
    constexpr double coefficients[] = {1.0 / 3, 1.0 / 5, 1.0 / 7, 1.0 / 9, 1.0 / 11, 1.0 / 13, 1.0 / 15, 1.0 / 17,
        1.0 / 19, 1.0 / 21, 1.0 / 23};
    const auto series = horner(z, coefficients);
    return {static_cast<double>(exponent), 2.0 * s + (2.0 * s * z) * series};
}

auto logDouble(double x) noexcept -> double
{
    const auto parts = logParts(x);
    return parts.exponent * ln2High + (parts.exponent * ln2Low + parts.fraction);
}

// atan on [0, 1]: reduced to |u| <= tan(pi/12), then a series whose tail beyond u^29 is below 1e-17.
auto atanUnit(double t) noexcept -> double
{
    auto offset = 0.0;
    if (t > tanTwelfthPi)
    {
        t = (t * sqrt3 - 1.0) / (t + sqrt3);
        offset = sixthPi;
    }
    const auto z = t * t;
    constexpr double coefficients[] = {1.0, -1.0 / 3, 1.0 / 5, -1.0 / 7, 1.0 / 9, -1.0 / 11, 1.0 / 13, -1.0 / 15,
        1.0 / 17, -1.0 / 19, 1.0 / 21, -1.0 / 23, 1.0 / 25, -1.0 / 27, 1.0 / 29};
    const auto series = horner(z, coefficients);
    return offset + t * series;
}

auto atanDouble(double x) noexcept -> double
{
    if (std::isnan(x)) return quietNaN;
    const auto negative = std::signbit(x);
    auto a = negative ? -x : x;
    auto result = 0.0;
    if (std::isinf(a)) result = halfPi;
    else if (a > 1.0) result = halfPi - atanUnit(1.0 / a);
    else result = atanUnit(a);
    return negative ? -result : result;
}

auto atan2Double(double y, double x) noexcept -> double
{
    if (std::isnan(x) || std::isnan(y)) return quietNaN;
    const auto yNegative = std::signbit(y);
    const auto signedValue = [yNegative](double value) noexcept { return yNegative ? -value : value; };
    if (y == 0)
    {
        if (std::signbit(x)) return signedValue(pi);
        return y;  // +-0
    }
    if (std::isinf(y))
    {
        if (std::isinf(x)) return signedValue(std::signbit(x) ? 3.0 * (pi / 4.0) : pi / 4.0);
        return signedValue(halfPi);
    }
    if (x == 0) return signedValue(halfPi);
    if (std::isinf(x)) return std::signbit(x) ? signedValue(pi) : signedValue(0.0);
    const auto ratio = atanDouble(y / x);
    if (x > 0) return ratio;
    return yNegative ? ratio - pi : ratio + pi;
}

// 0 inside the float range; float overflow threshold: FLT_MAX plus half an ulp rounds to infinity.
constexpr auto floatOverflow = 0x1.ffffffp+127;
} // namespace deterministic_math_detail

using namespace deterministic_math_detail;

auto toFloat(double value) noexcept -> float
{
    if (value >= floatOverflow) return std::numeric_limits<float>::infinity();
    if (value <= -floatOverflow) return -std::numeric_limits<float>::infinity();
    return static_cast<float>(value);
}

auto sinRadians(double x) noexcept -> double
{
    if (!std::isfinite(x)) return quietNaN;
    auto sine = 0.0, cosine = 0.0;
    auto q = 0;
    const auto r = reduceRadians(x, q);
    sinCosReduced(r, q, sine, cosine);
    return sine;
}

auto acosRadians(double x) noexcept -> double
{
    if (std::isnan(x) || x > 1.0 || x < -1.0) return quietNaN;
    return atan2Double(std::sqrt((1.0 - x) * (1.0 + x)), x);
}

auto atan2Radians(double y, double x) noexcept -> double
{
    return atan2Double(y, x);
}

auto sin(float x) noexcept -> float
{
    return toFloat(sinRadians(x));
}

auto cos(float x) noexcept -> float
{
    if (!std::isfinite(x)) return std::numeric_limits<float>::quiet_NaN();
    auto sine = 0.0, cosine = 0.0;
    auto q = 0;
    const auto r = reduceRadians(x, q);
    sinCosReduced(r, q, sine, cosine);
    return toFloat(cosine);
}

auto tan(float x) noexcept -> float
{
    if (!std::isfinite(x)) return std::numeric_limits<float>::quiet_NaN();
    auto sine = 0.0, cosine = 0.0;
    auto q = 0;
    const auto r = reduceRadians(x, q);
    sinCosReduced(r, q, sine, cosine);
    return toFloat(sine / cosine);
}

void sinCosDegrees(double degrees, double& sine, double& cosine) noexcept
{
    if (!std::isfinite(degrees))
    {
        sine = cosine = quietNaN;
        return;
    }
    auto q = 0;
    const auto r = reduceDegrees(degrees, q);
    sinCosReduced(r, q, sine, cosine);
}

void sinCosDegrees(float degrees, float& sine, float& cosine) noexcept
{
    auto s = 0.0, c = 0.0;
    sinCosDegrees(static_cast<double>(degrees), s, c);
    sine = toFloat(s);
    cosine = toFloat(c);
}

auto asin(float x) noexcept -> float
{
    const auto value = static_cast<double>(x);
    if (std::isnan(value) || value > 1.0 || value < -1.0) return std::numeric_limits<float>::quiet_NaN();
    // (1 - x)(1 + x) is exact in double for a float x.
    return toFloat(atan2Double(value, std::sqrt((1.0 - value) * (1.0 + value))));
}

auto acos(float x) noexcept -> float
{
    return toFloat(acosRadians(x));
}

auto atan(float x) noexcept -> float
{
    return toFloat(atanDouble(x));
}

auto atan2(float y, float x) noexcept -> float
{
    return toFloat(atan2Double(y, x));
}

auto exp(float x) noexcept -> float
{
    const auto value = static_cast<double>(x);
    if (std::isnan(value)) return std::numeric_limits<float>::quiet_NaN();
    if (value > 89.0) return std::numeric_limits<float>::infinity();
    if (value < -110.0) return 0.0f;
    return toFloat(expDouble(value));
}

auto exp2(float x) noexcept -> float
{
    const auto value = static_cast<double>(x);
    if (std::isnan(value)) return std::numeric_limits<float>::quiet_NaN();
    if (value > 129.0) return std::numeric_limits<float>::infinity();
    if (value < -160.0) return 0.0f;
    // Integer powers stay exact: the fraction is exact and e^0 is exactly 1.
    const auto n = std::floor(value + 0.5);
    return toFloat(std::ldexp(expDouble((value - n) * ln2), static_cast<int>(n)));
}

auto log(float x) noexcept -> float
{
    const auto value = static_cast<double>(x);
    if (std::isnan(value) || value < 0) return std::numeric_limits<float>::quiet_NaN();
    if (value == 0) return -std::numeric_limits<float>::infinity();
    if (std::isinf(value)) return std::numeric_limits<float>::infinity();
    return toFloat(logDouble(value));
}

auto log2(float x) noexcept -> float
{
    const auto value = static_cast<double>(x);
    if (std::isnan(value) || value < 0) return std::numeric_limits<float>::quiet_NaN();
    if (value == 0) return -std::numeric_limits<float>::infinity();
    if (std::isinf(value)) return std::numeric_limits<float>::infinity();
    const auto parts = logParts(value);
    return toFloat(parts.exponent + parts.fraction * inverseLn2);
}

auto log10(float x) noexcept -> float
{
    const auto value = static_cast<double>(x);
    if (std::isnan(value) || value < 0) return std::numeric_limits<float>::quiet_NaN();
    if (value == 0) return -std::numeric_limits<float>::infinity();
    if (std::isinf(value)) return std::numeric_limits<float>::infinity();
    return toFloat(logDouble(value) * inverseLn10);
}

auto pow(float x, float y) noexcept -> float
{
    const auto base = static_cast<double>(x), power = static_cast<double>(y);
    if (power == 0 || base == 1.0) return 1.0f;
    if (std::isnan(base) || std::isnan(power)) return std::numeric_limits<float>::quiet_NaN();
    const auto integral = std::floor(power) == power;
    const auto odd = integral && std::fmod(power, 2.0) != 0;
    auto magnitude = base;
    auto sign = 1.0;
    if (base < 0 || (base == 0 && std::signbit(base)))
    {
        if (!integral && base != 0) return std::numeric_limits<float>::quiet_NaN();
        magnitude = -base;
        if (odd) sign = -1.0;
    }
    if (std::isinf(power))
    {
        if (magnitude == 1.0) return 1.0f;
        return toFloat((magnitude < 1.0) == (power > 0) ? 0.0 : infinity);
    }
    if (magnitude == 0) return toFloat(sign * (power > 0 ? 0.0 : infinity));
    if (std::isinf(magnitude)) return toFloat(sign * (power > 0 ? infinity : 0.0));
    const auto exponent = power * logDouble(magnitude);
    if (exponent > 89.0) return toFloat(sign * infinity);
    if (exponent < -110.0) return toFloat(sign * 0.0);
    return toFloat(sign * expDouble(exponent));
}

auto cbrt(float x) noexcept -> float
{
    const auto value = static_cast<double>(x);
    if (std::isnan(value) || value == 0 || std::isinf(value)) return x;
    const auto magnitude = value < 0 ? -value : value;
    const auto root = expDouble(logDouble(magnitude) / 3.0);
    return toFloat(value < 0 ? -root : root);
}

auto hypot(float x, float y) noexcept -> float
{
    const auto a = static_cast<double>(x), b = static_cast<double>(y);
    if (std::isinf(a) || std::isinf(b)) return std::numeric_limits<float>::infinity();
    if (std::isnan(a) || std::isnan(b)) return std::numeric_limits<float>::quiet_NaN();
    // Squares of floats are exact in double; the sum and the root are each rounded once.
    return toFloat(std::sqrt(a * a + b * b));
}

auto sqrt(float x) noexcept -> float
{
    return std::sqrt(x);
}

// Double versions for Core code that keeps double intermediates (Matrix Euler, Procedural Model, Field falloff ...).
// The same kernels without the final rounding to float: deterministic, about 1 ulp of double.
auto sin(double x) noexcept -> double
{
    return sinRadians(x);
}

auto cos(double x) noexcept -> double
{
    if (!std::isfinite(x)) return quietNaN;
    auto sine = 0.0, cosine = 0.0;
    auto q = 0;
    const auto r = reduceRadians(x, q);
    sinCosReduced(r, q, sine, cosine);
    return cosine;
}

auto tan(double x) noexcept -> double
{
    if (!std::isfinite(x)) return quietNaN;
    auto sine = 0.0, cosine = 0.0;
    auto q = 0;
    const auto r = reduceRadians(x, q);
    sinCosReduced(r, q, sine, cosine);
    return sine / cosine;
}

auto asin(double x) noexcept -> double
{
    if (std::isnan(x) || x > 1.0 || x < -1.0) return quietNaN;
    return atan2Double(x, std::sqrt((1.0 - x) * (1.0 + x)));
}

auto acos(double x) noexcept -> double
{
    return acosRadians(x);
}

auto atan(double x) noexcept -> double
{
    return atanDouble(x);
}

auto atan2(double y, double x) noexcept -> double
{
    return atan2Double(y, x);
}

auto exp(double x) noexcept -> double
{
    if (std::isnan(x)) return quietNaN;
    if (x > 709.8) return infinity;
    if (x < -745.2) return 0.0;
    return expDouble(x);
}

auto log(double x) noexcept -> double
{
    if (std::isnan(x) || x < 0) return quietNaN;
    if (x == 0) return -infinity;
    if (std::isinf(x)) return infinity;
    return logDouble(x);
}

auto pow(double x, double y) noexcept -> double
{
    if (y == 0 || x == 1.0) return 1.0;
    if (std::isnan(x) || std::isnan(y)) return quietNaN;
    const auto integral = std::floor(y) == y;
    const auto odd = integral && std::fmod(y, 2.0) != 0;
    auto magnitude = x;
    auto sign = 1.0;
    if (x < 0 || (x == 0 && std::signbit(x)))
    {
        if (!integral && x != 0) return quietNaN;
        magnitude = -x;
        if (odd) sign = -1.0;
    }
    if (std::isinf(y))
    {
        if (magnitude == 1.0) return 1.0;
        return (magnitude < 1.0) == (y > 0) ? 0.0 : infinity;
    }
    if (magnitude == 0) return sign * (y > 0 ? 0.0 : infinity);
    if (std::isinf(magnitude)) return sign * (y > 0 ? infinity : 0.0);
    const auto exponent = y * logDouble(magnitude);
    if (exponent > 709.8) return sign * infinity;
    if (exponent < -745.2) return sign * 0.0;
    return sign * expDouble(exponent);
}

auto cbrt(double x) noexcept -> double
{
    if (std::isnan(x) || x == 0 || std::isinf(x)) return x;
    const auto magnitude = x < 0 ? -x : x;
    const auto root = expDouble(logDouble(magnitude) / 3.0);
    return x < 0 ? -root : root;
}

// The plain root of the sum of squares in a fixed order (unlike std::hypot, whose rounding differs by C library).
auto hypot(double x, double y) noexcept -> double
{
    if (std::isinf(x) || std::isinf(y)) return infinity;
    return std::sqrt(x * x + y * y);
}

auto hypot(double x, double y, double z) noexcept -> double
{
    if (std::isinf(x) || std::isinf(y) || std::isinf(z)) return infinity;
    return std::sqrt((x * x + y * y) + z * z);
}

auto contractionProbe(float a, float b, float c) noexcept -> float
{
    return a * b + c;
}

auto contractionProbe(double a, double b, double c) noexcept -> double
{
    return a * b + c;
}
} // namespace liberafx::math::deterministic

#undef LIBERAFX_DETERMINISTIC_MATH_COLD
#undef LIBERAFX_DETERMINISTIC_MATH_INLINE
