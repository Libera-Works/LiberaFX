// #144: Core's deterministic float math. Special values, accuracy against the C library in double (used only as a
// reference here), the contraction probe and the golden bits that every platform and compiler must reproduce.
#include "liberafx/math/LbDeterministicMath.h"
#include "liberafx/math/LbFastMath.h"
#include "liberafx/math/LbMathDeterminism.h"

#include <algorithm>
#include <cfloat>
#include <cinttypes>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>

namespace
{
namespace det = liberafx::math::deterministic;
namespace fast = liberafx::math::fast;
auto failures = 0;

void require(bool condition, const char* what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAILED: %s\n", what);
        ++failures;
    }
}

auto bits(float value) -> std::uint32_t
{
    auto result = std::uint32_t{};
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

// Distance in units in the last place, across zero.
auto ulps(float a, float b) -> std::int64_t
{
    const auto ordered = [](float value)
    {
        const auto raw = static_cast<std::int64_t>(bits(value));
        return raw & 0x80000000 ? -(raw & 0x7fffffff) : raw;
    };
    const auto difference = ordered(a) - ordered(b);
    return difference < 0 ? -difference : difference;
}

void checkSpecialValues()
{
    const auto inf = std::numeric_limits<float>::infinity();
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    require(det::sin(0.0f) == 0.0f && !std::signbit(det::sin(0.0f)), "sin(+0) = +0");
    require(det::sin(-0.0f) == 0.0f && std::signbit(det::sin(-0.0f)), "sin(-0) = -0");
    require(det::cos(0.0f) == 1.0f, "cos(0) = 1");
    require(std::isnan(det::sin(inf)) && std::isnan(det::cos(-inf)) && std::isnan(det::tan(nan)), "trig of inf/NaN");
    require(det::exp(0.0f) == 1.0f && det::exp(89.0f) == inf && det::exp(-200.0f) == 0.0f, "exp limits");
    require(det::exp(88.0f) < inf && det::exp(88.8f) == inf, "exp overflows at the float limit");
    require(det::exp2(10.0f) == 1024.0f && det::exp2(-3.0f) == 0.125f && det::exp2(0.0f) == 1.0f, "exp2 exact powers");
    require(det::log(1.0f) == 0.0f && det::log(0.0f) == -inf && std::isnan(det::log(-1.0f)) && det::log(inf) == inf,
            "log specials");
    require(det::log2(1024.0f) == 10.0f && det::log2(0.25f) == -2.0f, "log2 exact powers");
    require(det::log10(1000.0f) == 3.0f && det::log10(0.01f) == -2.0f, "log10 of powers of ten");
    require(det::pow(2.0f, 10.0f) == 1024.0f && det::pow(-2.0f, 3.0f) == -8.0f && det::pow(-2.0f, 2.0f) == 4.0f,
            "pow integer powers");
    require(std::isnan(det::pow(-2.0f, 0.5f)) && det::pow(nan, 0.0f) == 1.0f && det::pow(1.0f, nan) == 1.0f,
            "pow NaN rules");
    require(det::pow(0.0f, -1.0f) == inf && det::pow(0.0f, 2.0f) == 0.0f && det::pow(0.5f, inf) == 0.0f &&
                det::pow(2.0f, inf) == inf && det::pow(-1.0f, inf) == 1.0f,
            "pow zero and infinite cases");
    require(det::cbrt(27.0f) == 3.0f && det::cbrt(-8.0f) == -2.0f && det::cbrt(0.0f) == 0.0f, "cbrt");
    require(det::hypot(3.0f, 4.0f) == 5.0f && det::hypot(inf, nan) == inf && std::isnan(det::hypot(1.0f, nan)), "hypot");
    require(det::sqrt(16.0f) == 4.0f && std::isnan(det::sqrt(-1.0f)), "sqrt");
    const auto pi = 3.14159265358979f;
    require(det::atan2(0.0f, -1.0f) == pi && det::atan2(-0.0f, -1.0f) == -pi, "atan2 on the negative axis");
    require(det::atan2(0.0f, 1.0f) == 0.0f && std::signbit(det::atan2(-0.0f, 1.0f)), "atan2 keeps the zero sign");
    require(det::atan2(1.0f, 0.0f) == pi / 2 && det::atan2(-inf, inf) == -pi / 4, "atan2 axes and infinities");
    require(det::asin(1.0f) == pi / 2 && det::acos(-1.0f) == pi && det::acos(1.0f) == 0.0f, "asin/acos ends");
    require(std::isnan(det::asin(1.5f)) && std::isnan(det::acos(-1.5f)), "asin/acos outside [-1, 1]");
    require(det::atan(inf) == pi / 2 && det::atan(-1.0f) == -pi / 4, "atan");
    for (auto degrees : {0.0f, 90.0f, 180.0f, 270.0f, 360.0f, -90.0f, -180.0f, 450.0f, -720.0f})
    {
        auto sine = 0.0f, cosine = 0.0f;
        det::sinCosDegrees(degrees, sine, cosine);
        const auto quarter = static_cast<int>(std::fmod(std::fmod(degrees, 360.0f) + 360.0f, 360.0f) / 90.0f);
        const float expectedSine[4] = {0, 1, 0, -1};
        const float expectedCosine[4] = {1, 0, -1, 0};
        require(sine == expectedSine[quarter] && cosine == expectedCosine[quarter], "sinCosDegrees exact at 90-degree steps");
    }
    auto sine = 0.0f, cosine = 0.0f;
    det::sinCosDegrees(30.0f, sine, cosine);
    require(sine == 0.5f, "sin(30 degrees) = 0.5");
    // Huge arguments stay deterministic and bounded.
    for (auto x : {1e10f, -3e20f, 1e38f, FLT_MAX})
    {
        require(std::fabs(det::sin(x)) <= 1.0f && std::fabs(det::cos(x)) <= 1.0f, "trig of huge arguments stays in [-1, 1]");
    }
    require(det::toFloat(1e300) == inf && det::toFloat(-1e300) == -inf && det::toFloat(FLT_MAX) == FLT_MAX,
            "toFloat saturates to infinity");
}

struct Unary final
{
    const char* name;
    std::function<float(float)> actual;
    std::function<double(double)> reference;
    float low, high;
};

void checkAccuracy()
{
    const Unary functions[] = {
        {"sin", [](float x) { return det::sin(x); }, [](double x) { return std::sin(x); }, -1e5f, 1e5f},
        {"cos", [](float x) { return det::cos(x); }, [](double x) { return std::cos(x); }, -1e5f, 1e5f},
        {"tan", [](float x) { return det::tan(x); }, [](double x) { return std::tan(x); }, -1.5f, 1.5f},
        {"asin", [](float x) { return det::asin(x); }, [](double x) { return std::asin(x); }, -1.0f, 1.0f},
        {"acos", [](float x) { return det::acos(x); }, [](double x) { return std::acos(x); }, -1.0f, 1.0f},
        {"atan", [](float x) { return det::atan(x); }, [](double x) { return std::atan(x); }, -1e4f, 1e4f},
        {"exp", [](float x) { return det::exp(x); }, [](double x) { return std::exp(x); }, -87.0f, 88.0f},
        {"exp2", [](float x) { return det::exp2(x); }, [](double x) { return std::exp2(x); }, -125.0f, 127.0f},
        {"log", [](float x) { return det::log(x); }, [](double x) { return std::log(x); }, 1e-30f, 1e30f},
        {"log2", [](float x) { return det::log2(x); }, [](double x) { return std::log2(x); }, 1e-30f, 1e30f},
        {"log10", [](float x) { return det::log10(x); }, [](double x) { return std::log10(x); }, 1e-30f, 1e30f},
        {"cbrt", [](float x) { return det::cbrt(x); }, [](double x) { return std::cbrt(x); }, -1e20f, 1e20f},
        {"pow2.5", [](float x) { return det::pow(x, 2.5f); }, [](double x) { return std::pow(x, 2.5); }, 1e-10f, 1e10f},
        {"pow-x", [](float x) { return det::pow(1.7f, x); }, [](double x) { return std::pow(double{1.7f}, x); }, -150.0f, 150.0f},
        {"atan2", [](float x) { return det::atan2(x, -0.75f); }, [](double x) { return std::atan2(x, -0.75); }, -1e3f, 1e3f},
        {"hypot", [](float x) { return det::hypot(x, 1.25f); }, [](double x) { return std::hypot(x, 1.25); }, -1e19f, 1e19f},
    };
    for (const auto& function : functions)
    {
        auto worst = std::int64_t{};
        for (auto index = 0u; index <= 20000; ++index)
        {
            const auto t = static_cast<double>(index) / 20000.0;
            auto x = static_cast<float>(function.low + (function.high - function.low) * t);
            if (function.low > 0)  // log-spaced for positive ranges
            {
                x = static_cast<float>(std::exp(std::log(double{function.low}) +
                                                (std::log(double{function.high}) - std::log(double{function.low})) * t));
            }
            const auto expected = static_cast<float>(function.reference(x));
            const auto actual = function.actual(x);
            if (std::isnan(expected) || std::isinf(expected) || std::fabs(expected) < FLT_MIN) continue;
            const auto distance = ulps(actual, expected);
            if (distance > worst) worst = distance;
        }
        std::printf("accuracy %-6s worst %" PRId64 " ulp\n", function.name, worst);
        require(worst <= 1, function.name);
    }
}

// #144 Fast math: measured error per function, as the docs state it. "mixed" is |actual - expected| / max(|expected|, 1):
// relative for large results, absolute near zero (where sin/atan2 approach 0).
void checkFastAccuracy()
{
    struct FastCase final
    {
        const char* name;
        std::function<float(float)> actual;
        std::function<double(double)> reference;
        float low, high;
        double bound;
    };
    const FastCase functions[] = {
        {"FSin", [](float x) { return fast::sin(x); }, [](double x) { return std::sin(x); }, -1e4f, 1e4f, 4e-6},
        {"FCos", [](float x) { return fast::cos(x); }, [](double x) { return std::cos(x); }, -1e4f, 1e4f, 4e-6},
        {"FTan", [](float x) { return fast::tan(x); }, [](double x) { return std::tan(x); }, -1.5f, 1.5f, 8e-6},
        {"FExp", [](float x) { return fast::exp(x); }, [](double x) { return std::exp(x); }, -87.0f, 88.0f, 1e-6},
        {"FLog", [](float x) { return fast::log(x); }, [](double x) { return std::log(x); }, 1e-30f, 1e30f, 1e-6},
        {"FPow2.5", [](float x) { return fast::pow(x, 2.5f); }, [](double x) { return std::pow(x, 2.5); }, 1e-10f, 1e10f, 2e-5},
        {"FPow-x", [](float x) { return fast::pow(1.7f, x); }, [](double x) { return std::pow(double{1.7f}, x); }, -150.0f, 150.0f, 2e-5},
        {"FAtan2", [](float x) { return fast::atan2(x, -0.75f); }, [](double x) { return std::atan2(x, -0.75); }, -1e3f, 1e3f, 4e-6},
        {"FAtan2y", [](float x) { return fast::atan2(1.25f, x); }, [](double x) { return std::atan2(1.25, x); }, -1e3f, 1e3f, 4e-6},
        {"FSqrt", [](float x) { return fast::sqrt(x); }, [](double x) { return std::sqrt(x); }, 1e-40f, 1e38f, 1e-5},
        {"FRsqrt", [](float x) { return fast::rsqrt(x); }, [](double x) { return 1.0 / std::sqrt(x); }, 1e-40f, 1e38f, 1e-5},
    };
    for (const auto& function : functions)
    {
        auto worst = 0.0;
        auto worstUlp = std::int64_t{};
        for (auto index = 0u; index <= 200000; ++index)
        {
            const auto t = static_cast<double>(index) / 200000.0;
            auto x = static_cast<float>(function.low + (function.high - function.low) * t);
            if (function.low > 0)
            {
                x = static_cast<float>(std::exp(std::log(double{function.low}) +
                                                (std::log(double{function.high}) - std::log(double{function.low})) * t));
            }
            const auto expected = function.reference(x);
            if (std::isnan(expected) || std::isinf(expected) || std::fabs(expected) > 3e38) continue;
            const auto actual = function.actual(x);
            const auto error = std::fabs(double{actual} - expected) / std::max(std::fabs(expected), 1.0);
            if (error > worst) worst = error;
            const auto rounded = static_cast<float>(expected);
            if (std::fabs(rounded) >= FLT_MIN) worstUlp = std::max(worstUlp, ulps(actual, rounded));
        }
        std::printf("fast accuracy %-8s worst %.3g (bound %.0e), %" PRId64 " ulp\n", function.name, worst,
                    function.bound, worstUlp);
        require(worst <= function.bound, function.name);
    }
    require(fast::sin(0.0f) == 0.0f && std::signbit(fast::sin(-0.0f)), "FSin keeps the sign of zero");
    require(std::isnan(fast::log(-1.0f)) && fast::log(0.0f) == -std::numeric_limits<float>::infinity(), "FLog domain");
    require(fast::exp(-200.0f) == 0.0f && std::isinf(fast::exp(100.0f)), "FExp range");
    require(fast::pow(-2.0f, 3.0f) == -8.0f && std::isnan(fast::pow(-2.0f, 0.5f)) && fast::pow(0.0f, 0.0f) == 1.0f, "FPow signs");
    require(fast::rsqrt(0.0f) == std::numeric_limits<float>::infinity() && fast::sqrt(0.0f) == 0.0f, "FRsqrt / FSqrt at 0");
    require(std::isnan(fast::sin(std::numeric_limits<float>::infinity())), "FSin of infinity");
    for (const auto huge : {1e30f, -3e38f, 7.5e12f, 16777217.0f})
    {
        require(std::fabs(fast::sin(huge)) <= 1.0001f && std::fabs(fast::cos(huge)) <= 1.0001f, "FSin / FCos stay bounded for huge angles");
    }
}

void checkGoldenBits()
{
    const auto report = liberafx::math::checkMathDeterminism();
    require(report.contractionOff, "a * b + c must not be fused (build flags or LbFloatPolicy.h)");
    for (auto index = 0u; index < liberafx::math::kLbMathFunctionCount; ++index)
    {
        std::printf("digest %-14s %016" PRIx64 "\n", liberafx::math::mathFunctionName(index),
                    liberafx::math::mathFunctionDigest(index));
    }
    std::printf("functions %016" PRIx64 " expected %016" PRIx64 "\n", report.functions, report.expectedFunctions);
    require(report.functions == report.expectedFunctions, "function golden bits");
}
} // namespace

int main()
{
    checkSpecialValues();
    checkAccuracy();
    checkFastAccuracy();
    checkGoldenBits();
    if (failures) return EXIT_FAILURE;
    std::puts("deterministic math tests passed");
    return EXIT_SUCCESS;
}
