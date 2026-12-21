#pragma once
#include "LbScalarNodeCommon.h"
#include "liberafx/math/LbDeterministicMath.h"
#include <algorithm>
#include <cmath>

namespace liberafx::scalar_node_detail
{
inline auto easeOutBounce(double x) noexcept -> double
{
    constexpr double n1 = 7.5625;
    constexpr double d1 = 2.75;
    if (x < 1.0 / d1)
    {
        return n1 * x * x;
    }
    if (x < 2.0 / d1)
    {
        x -= 1.5 / d1;
        return n1 * x * x + 0.75;
    }
    if (x < 2.5 / d1)
    {
        x -= 2.25 / d1;
        return n1 * x * x + 0.9375;
    }
    x -= 2.625 / d1;
    return n1 * x * x + 0.984375;
}

inline auto evaluateEase(double x, int type) noexcept -> double
{
    constexpr double pi = 3.14159265358979323846;
    constexpr double c1 = 1.70158;
    constexpr double c2 = c1 * 1.525;
    constexpr double c3 = c1 + 1.0;
    constexpr double c4 = (2.0 * pi) / 3.0;
    constexpr double c5 = (2.0 * pi) / 4.5;

    x = std::clamp(x, 0.0, 1.0);
    switch (type)
    {
    default:
    case 0: return x; // Linear
    case 1: return 1.0 - liberafx::math::deterministic::cos((x * pi) / 2.0); // InSine
    case 2: return liberafx::math::deterministic::sin((x * pi) / 2.0); // OutSine
    case 3: return -(liberafx::math::deterministic::cos(pi * x) - 1.0) / 2.0; // InOutSine
    case 4: return x * x; // InQuad
    case 5: return 1.0 - (1.0 - x) * (1.0 - x); // OutQuad
    case 6: return x < 0.5 ? 2.0 * x * x : 1.0 - liberafx::math::deterministic::pow(-2.0 * x + 2.0, 2.0) / 2.0; // InOutQuad
    case 7: return x * x * x; // InCubic
    case 8: return 1.0 - liberafx::math::deterministic::pow(1.0 - x, 3.0); // OutCubic
    case 9: return x < 0.5 ? 4.0 * x * x * x : 1.0 - liberafx::math::deterministic::pow(-2.0 * x + 2.0, 3.0) / 2.0; // InOutCubic
    case 10: return x * x * x * x; // InQuart
    case 11: return 1.0 - liberafx::math::deterministic::pow(1.0 - x, 4.0); // OutQuart
    case 12: return x < 0.5 ? 8.0 * x * x * x * x : 1.0 - liberafx::math::deterministic::pow(-2.0 * x + 2.0, 4.0) / 2.0; // InOutQuart
    case 13: return x * x * x * x * x; // InQuint
    case 14: return 1.0 - liberafx::math::deterministic::pow(1.0 - x, 5.0); // OutQuint
    case 15: return x < 0.5 ? 16.0 * x * x * x * x * x : 1.0 - liberafx::math::deterministic::pow(-2.0 * x + 2.0, 5.0) / 2.0; // InOutQuint
    case 16: return x == 0.0 ? 0.0 : liberafx::math::deterministic::pow(2.0, 10.0 * x - 10.0); // InExpo
    case 17: return x == 1.0 ? 1.0 : 1.0 - liberafx::math::deterministic::pow(2.0, -10.0 * x); // OutExpo
    case 18: return x == 0.0 ? 0.0 : x == 1.0 ? 1.0 : x < 0.5 ? liberafx::math::deterministic::pow(2.0, 20.0 * x - 10.0) / 2.0 : (2.0 - liberafx::math::deterministic::pow(2.0, -20.0 * x + 10.0)) / 2.0; // InOutExpo
    case 19: return 1.0 - std::sqrt(std::max(0.0, 1.0 - x * x)); // InCirc
    case 20: return std::sqrt(std::max(0.0, 1.0 - liberafx::math::deterministic::pow(x - 1.0, 2.0))); // OutCirc
    case 21: return x < 0.5 ? (1.0 - std::sqrt(std::max(0.0, 1.0 - liberafx::math::deterministic::pow(2.0 * x, 2.0)))) / 2.0 : (std::sqrt(std::max(0.0, 1.0 - liberafx::math::deterministic::pow(-2.0 * x + 2.0, 2.0))) + 1.0) / 2.0; // InOutCirc
    case 22: return c3 * x * x * x - c1 * x * x; // InBack
    case 23: return 1.0 + c3 * liberafx::math::deterministic::pow(x - 1.0, 3.0) + c1 * liberafx::math::deterministic::pow(x - 1.0, 2.0); // OutBack
    case 24: return x < 0.5 ? (liberafx::math::deterministic::pow(2.0 * x, 2.0) * ((c2 + 1.0) * 2.0 * x - c2)) / 2.0 : (liberafx::math::deterministic::pow(2.0 * x - 2.0, 2.0) * ((c2 + 1.0) * (x * 2.0 - 2.0) + c2) + 2.0) / 2.0; // InOutBack
    case 25: return x == 0.0 ? 0.0 : x == 1.0 ? 1.0 : -liberafx::math::deterministic::pow(2.0, 10.0 * x - 10.0) * liberafx::math::deterministic::sin((x * 10.0 - 10.75) * c4); // InElastic
    case 26: return x == 0.0 ? 0.0 : x == 1.0 ? 1.0 : liberafx::math::deterministic::pow(2.0, -10.0 * x) * liberafx::math::deterministic::sin((x * 10.0 - 0.75) * c4) + 1.0; // OutElastic
    case 27: return x == 0.0 ? 0.0 : x == 1.0 ? 1.0 : x < 0.5 ? -(liberafx::math::deterministic::pow(2.0, 20.0 * x - 10.0) * liberafx::math::deterministic::sin((20.0 * x - 11.125) * c5)) / 2.0 : (liberafx::math::deterministic::pow(2.0, -20.0 * x + 10.0) * liberafx::math::deterministic::sin((20.0 * x - 11.125) * c5)) / 2.0 + 1.0; // InOutElastic
    case 28: return 1.0 - easeOutBounce(1.0 - x); // InBounce
    case 29: return easeOutBounce(x); // OutBounce
    case 30: return x < 0.5 ? (1.0 - easeOutBounce(1.0 - 2.0 * x)) / 2.0 : (1.0 + easeOutBounce(2.0 * x - 1.0)) / 2.0; // InOutBounce
    }
}

inline auto ease(CustomNodeInvocation& call) noexcept -> Result
{
    if (validate(call) != Result::Ok)
    {
        return Result::NonFinite;
    }
    const auto t = call.inputs[0];
    const auto type = static_cast<int>(std::llround(call.inputs[4]));
    return store(call, evaluateEase(t, type));
}
}
