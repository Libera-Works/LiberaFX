// Generated from Core/Shared/Vm/Formulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT.
// The CPU VM's nodes and batch loops call these; an input that is not allowed gives 0, and they tell it.
#pragma once

#include "../Math/LbFloatPolicy.h"
#include "../Math/LbDeterministicMath.h"
#include "../Gpu/LbLslCpp.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace liberafx::vm_formula
{
using gpu_reference::abs;
using gpu_reference::asfloat;
using gpu_reference::asuint;
using gpu_reference::ceil;
using gpu_reference::floor;
using gpu_reference::float3;
using gpu_reference::float4;
using gpu_reference::max;
using gpu_reference::sqrt;
using gpu_reference::trunc;
using gpu_reference::uint;

// Bits rather than std::isfinite: some MSVC toolsets call out for each element.
inline bool LiberaFinite(float x) noexcept { return (gpu_reference::asuint(x) & 0x7f800000u) != 0x7f800000u; }
inline float LiberaRounded(float x) noexcept { return x; }
inline float LiberaRounded(double x) noexcept { return math::deterministic::toFloat(x); }

inline float LiberaFormulaAdd(float x, float y) { return x + y; }
struct Add final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaAdd(inputs...); }
};

inline float LiberaFormulaSub(float x, float y) { return x - y; }
struct Sub final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaSub(inputs...); }
};

inline float LiberaFormulaMul(float x, float y) { return x * y; }
struct Mul final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaMul(inputs...); }
};

inline float LiberaFormulaDiv(float x, float y) { return x / y; }
struct Div final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = true;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::DivideByZero;
    static bool allowed(float, float y) noexcept { return y != 0.0f; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaDiv(inputs...); }
};

inline float LiberaFormulaAbs(float x) { return abs(x); }
struct Abs final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaAbs(inputs...); }
};

inline float LiberaFormulaSign(float x) { return (x > 0.0f ? 1.0f : 0.0f) - (x < 0.0f ? 1.0f : 0.0f); }
struct Sign final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaSign(inputs...); }
};

inline float LiberaFormulaFloor(float x, float size) { return floor(x / size) * size; }
struct Floor final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = true;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::DivideByZero;
    static bool allowed(float, float size) noexcept { return size != 0.0f; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaFloor(inputs...); }
};

inline float LiberaFormulaRound(float x)
{
    float whole = trunc(x);
    float rest = x - whole;
    return whole + trunc(rest + rest);
}
struct Round final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaRound(inputs...); }
};

inline float LiberaFormulaSqrt(float x) { return sqrt(x); }
struct Sqrt final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = true;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::NonFinite;
    static bool allowed(float x) noexcept { return x >= 0.0f; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaSqrt(inputs...); }
};

inline float LiberaFormulaMin(float x, float y) { return y < x ? y : x; }
struct Min final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaMin(inputs...); }
};

inline float LiberaFormulaMax(float x, float y) { return x < y ? y : x; }
struct Max final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaMax(inputs...); }
};

inline float LiberaFormulaClamp(float x, float low, float high)
{
    x = low < x ? x : low;
    return high < x ? high : x;
}
struct Clamp final
{
    static constexpr unsigned kInputs = 3;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaClamp(inputs...); }
};

inline float LiberaFormulaLerp(float x, float y, float t) { return x * (1.0f - t) + y * t; }
struct Lerp final
{
    static constexpr unsigned kInputs = 3;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = true;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaLerp(inputs...); }
    static float terms(float x, float y, float t) noexcept { return abs(x * (1.0f - t)) + abs(y * t); }
    static float termsOf(const float* inputs) noexcept { return terms(inputs[0], inputs[1], inputs[2]); }
};

inline float LiberaFormulaFrac(float x) { return x - floor(x); }
struct Frac final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaFrac(inputs...); }
};

inline float LiberaFormulaCeil(float x) { return ceil(x); }
struct Ceil final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaCeil(inputs...); }
};

inline float LiberaFormulaSmoothstep(float x, float low, float high)
{
    float t = (x - low) / (high - low);
    t = t > 0.0f ? (t < 1.0f ? t : 1.0f) : 0.0f;
    return t * t * (3.0f - 2.0f * t);
}
struct Smoothstep final
{
    static constexpr unsigned kInputs = 3;
    static constexpr bool kLimited = true;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float low, float high) noexcept { return low != high && abs(high - low) <= 8.0e37f; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaSmoothstep(inputs...); }
};

inline float LiberaFormulaEaseSpeeds(float t, float start, float end)
{
    t = t > 0.0f ? (t < 1.0f ? t : 1.0f) : 0.0f;
    float rest = 1.0f - t;
    return t * t * (3.0f - 2.0f * t) + start * (t * rest * rest) - end * (t * t * rest);
}
struct EaseSpeeds final
{
    static constexpr unsigned kInputs = 3;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaEaseSpeeds(inputs...); }
    static float terms(float, float start, float end) noexcept { return 1.0f + abs(start) + abs(end); }
    static float termsOf(const float* inputs) noexcept { return terms(inputs[0], inputs[1], inputs[2]); }
};

inline float LiberaFormulaSaturate(float x) { return x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f; }
struct Saturate final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaSaturate(inputs...); }
};

inline float LiberaFormulaDot(float4 x, float4 y) { return dot(x, y); }
struct Dot final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = true;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static constexpr unsigned kResultLanes = 1;
    static float4 value(const float4& x, const float4& y) noexcept { return float4(LiberaFormulaDot(x, y), 0.0f, 0.0f, 0.0f); }
    static float terms(const float4& x, const float4& y) noexcept { return dot(abs(x), abs(y)); }
    static float termsOf(const float* inputs) noexcept { return terms(float4(inputs[0], inputs[1], inputs[2], inputs[3]), float4(inputs[4], inputs[5], inputs[6], inputs[7])); }
};

inline float3 LiberaFormulaCross(float3 x, float3 y) { return cross(x, y); }
struct Cross final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = true;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static constexpr unsigned kResultLanes = 3;
    static float4 value(const float4& x, const float4& y) noexcept { return float4(LiberaFormulaCross(float3(x.x, x.y, x.z), float3(y.x, y.y, y.z)), 0.0f); }
    static float terms(const float3& x, const float3& y) noexcept { return dot(abs(x), float3(1.0f, 1.0f, 1.0f)) * dot(abs(y), float3(1.0f, 1.0f, 1.0f)); }
    static float termsOf(const float* inputs) noexcept { return terms(float3(inputs[0], inputs[1], inputs[2]), float3(inputs[3], inputs[4], inputs[5])); }
};

inline float LiberaFormulaLength(float4 v)
{
    float size = max(max(abs(v.x), abs(v.y)), max(abs(v.z), abs(v.w)));
    float4 part = v / (size > 0.0f ? size : 1.0f);
    return size * sqrt(dot(part, part));
}
struct Length final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = true;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static constexpr unsigned kResultLanes = 1;
    static float4 value(const float4& v) noexcept { return float4(LiberaFormulaLength(v), 0.0f, 0.0f, 0.0f); }
};

inline float4 LiberaFormulaNormalize(float4 v)
{
    float size = max(max(abs(v.x), abs(v.y)), max(abs(v.z), abs(v.w)));
    float4 part = v / (size > 0.0f ? size : 1.0f);
    float root = sqrt(dot(part, part));
    return part / (root > 0.0f ? root : 1.0f);
}
struct Normalize final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = true;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static constexpr unsigned kResultLanes = 4;
    static float4 value(const float4& v) noexcept { return float4(LiberaFormulaNormalize(v)); }
};

inline float LiberaFormulaMod(float x, float y)
{
    uint size = asuint(x) & 0x7fffffffu;
    uint by = asuint(y) & 0x7fffffffu;
    if (size < by) return x;
    int exponent = int(size >> 23u);
    int last = int(by >> 23u);
    uint rest = size & 0x007fffffu;
    uint divisor = by & 0x007fffffu;
    if (exponent > 0) rest = rest | 0x00800000u;
    else exponent = 1;
    if (last > 0) divisor = divisor | 0x00800000u;
    else last = 1;
    rest = rest % divisor;
    for (int left = exponent - last; left > 0 && rest != 0u; left = left - 8)
        rest = (rest << uint(left < 8 ? left : 8)) % divisor;
    int power = last - 150;
    int part = power / 2;
    float value = float(rest) * asfloat(uint(part + 127) << 23u) * asfloat(uint(power - part + 127) << 23u);
    return (asuint(x) & 0x80000000u) != 0u ? -value : value;
}
struct Mod final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = true;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::DivideByZero;
    static bool allowed(float, float y) noexcept { return y != 0.0f; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaMod(inputs...); }
};

inline auto LiberaFormulaSin(float x) { return math::deterministic::sin(x); }
struct Sin final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaRounded(LiberaFormulaSin(inputs...)); }
    static float terms(float x) noexcept { return abs(x) > 65536.0f ? 3.0e38f : 1.0f; }
    static float termsOf(const float* inputs) noexcept { return terms(inputs[0]); }
};

inline auto LiberaFormulaCos(float x) { return math::deterministic::cos(x); }
struct Cos final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaRounded(LiberaFormulaCos(inputs...)); }
    static float terms(float x) noexcept { return abs(x) > 65536.0f ? 3.0e38f : 1.0f; }
    static float termsOf(const float* inputs) noexcept { return terms(inputs[0]); }
};

inline auto LiberaFormulaExp(float x) { return math::deterministic::exp(x); }
struct Exp final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaRounded(LiberaFormulaExp(inputs...)); }
};

inline auto LiberaFormulaLog(float x) { return math::deterministic::log(x); }
struct Log final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = true;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::NonFinite;
    static bool allowed(float x) noexcept { return x > 0.0f; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaRounded(LiberaFormulaLog(inputs...)); }
    static float terms(float) noexcept { return 1.0f; }
    static float termsOf(const float* inputs) noexcept { return terms(inputs[0]); }
};

inline auto LiberaFormulaPow(float x, float y) { return math::deterministic::pow(x, y); }
struct Pow final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaRounded(LiberaFormulaPow(inputs...)); }
};

inline auto LiberaFormulaEase(float t, float type)
{
    double x = t;
    x = std::clamp(x, 0.0, 1.0);
    double kind = LiberaFormulaRound(type);
    kind = std::clamp(kind, 0.0, 32.0);
    int k = int(kind);
    double pi = 3.14159265358979323846;
    bool first = x < 0.5;
    double back = -2.0 * x + 2.0;
    if (k == 0 || k == 32) return x;
    if (k == 31) return x * x * (3.0 - 2.0 * x);
    if (k == 2) return math::deterministic::sin((x * pi) * 0.5);
    if (k < 4)
    {
        double wave = math::deterministic::cos(k == 1 ? (x * pi) * 0.5 : pi * x);
        return k == 1 ? 1.0 - wave : -(wave - 1.0) * 0.5;
    }
    if (k < 16)
    {
        int power = k < 7 ? 2 : (k < 10 ? 3 : (k < 13 ? 4 : 5));
        int side = k - (power * 3 - 2);
        double base = side == 0 ? x : (side == 1 ? 1.0 - x : (first ? x : back));
        double value = base * base;
        double size = 2.0;
        if (power > 2) { value = value * base; size = 4.0; }
        if (power > 3) { value = value * base; size = 8.0; }
        if (power > 4) { value = value * base; size = 16.0; }
        return side == 0 ? value : (side == 1 ? 1.0 - value : (first ? size * value : 1.0 - value * 0.5));
    }
    if (k < 19 || (k > 24 && k < 28))
    {
        if (x == 0.0 || x == 1.0) return x;
        int side = k < 19 ? k - 16 : k - 25;
        double value = math::deterministic::pow(2.0, side == 0 ? 10.0 * x - 10.0 : (side == 1 ? -10.0 * x : (first ? 20.0 * x - 10.0 : -20.0 * x + 10.0)));
        if (k < 19) return side == 0 ? value : (side == 1 ? 1.0 - value : (first ? value * 0.5 : (2.0 - value) * 0.5));
        double turn = (2.0 * pi) / 3.0;
        double halfTurn = (2.0 * pi) / 4.5;
        value = value * math::deterministic::sin(side == 0 ? (x * 10.0 - 10.75) * turn : (side == 1 ? (x * 10.0 - 0.75) * turn : (20.0 * x - 11.125) * halfTurn));
        return side == 0 ? -value : (side == 1 ? value + 1.0 : (first ? -value * 0.5 : value * 0.5 + 1.0));
    }
    if (k < 22)
    {
        // The square root of 1 - b * b, from the distance 1 - b: a double keeps all its digits near the end of the circle.
        double rest = k == 19 ? 1.0 - x : (k == 20 ? x : (first ? 1.0 - 2.0 * x : 2.0 * x - 1.0));
        double root = std::sqrt(rest * (2.0 - rest));
        return k == 19 ? 1.0 - root : (k == 20 ? root : (first ? (1.0 - root) * 0.5 : (root + 1.0) * 0.5));
    }
    if (k < 25)
    {
        double over = 1.70158;
        double more = over * 1.525;
        double base = k == 23 ? x - 1.0 : (first ? 2.0 * x : 2.0 * x - 2.0);
        if (k == 22) return (over + 1.0) * x * x * x - over * x * x;
        if (k == 23) return 1.0 + (over + 1.0) * (base * base * base) + over * (base * base);
        return first ? ((base * base) * ((more + 1.0) * 2.0 * x - more)) * 0.5
            : ((base * base) * ((more + 1.0) * (x * 2.0 - 2.0) + more) + 2.0) * 0.5;
    }
    double place = k == 28 ? 1.0 - x : (k == 29 ? x : (first ? 1.0 - 2.0 * x : 2.0 * x - 1.0));
    double rise = 0.0;
    if (place >= 2.5 / 2.75) { place = place - 2.625 / 2.75; rise = 0.984375; }
    else if (place >= 2.0 / 2.75) { place = place - 2.25 / 2.75; rise = 0.9375; }
    else if (place >= 1.0 / 2.75) { place = place - 1.5 / 2.75; rise = 0.75; }
    double value = 7.5625 * place * place + rise;
    return k == 28 ? 1.0 - value : (k == 29 ? value : (first ? (1.0 - value) * 0.5 : (1.0 + value) * 0.5));
}
struct Ease final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaRounded(LiberaFormulaEase(inputs...)); }
    static float terms(float, float) noexcept { return 1.0f; }
    static float termsOf(const float* inputs) noexcept { return terms(inputs[0], inputs[1]); }
};

inline float LiberaFormulaRemap(float x, float low, float high, float toLow, float toHigh) { return toLow + (x - low) / (high - low) * (toHigh - toLow); }
struct Remap final
{
    static constexpr unsigned kInputs = 5;
    static constexpr bool kLimited = true;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::DivideByZero;
    static bool allowed(float, float low, float high, float, float) noexcept { return low != high; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaRemap(inputs...); }
    static float terms(float x, float low, float high, float toLow, float toHigh) noexcept { return abs(toLow) + abs((x - low) / (high - low)) * (abs(toLow) + abs(toHigh)); }
    static float termsOf(const float* inputs) noexcept { return terms(inputs[0], inputs[1], inputs[2], inputs[3], inputs[4]); }
};

inline float LiberaFormulaInverseLerp(float x, float low, float high) { return (x - low) / (high - low); }
struct InverseLerp final
{
    static constexpr unsigned kInputs = 3;
    static constexpr bool kLimited = true;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::DivideByZero;
    static bool allowed(float, float low, float high) noexcept { return low != high && abs(high - low) <= 3.4028234e38f; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaInverseLerp(inputs...); }
};

inline float LiberaFormulaStep(float x, float edge) { return x < edge ? 0.0f : 1.0f; }
struct Step final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaStep(inputs...); }
};

inline float LiberaFormulaTruncate(float x) { return trunc(x); }
struct Truncate final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaTruncate(inputs...); }
};

inline float LiberaFormulaMad(float x, float y, float z) { return x * y + z; }
struct Mad final
{
    static constexpr unsigned kInputs = 3;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaMad(inputs...); }
    static float terms(float x, float y, float z) noexcept { return abs(x * y) + abs(z); }
    static float termsOf(const float* inputs) noexcept { return terms(inputs[0], inputs[1], inputs[2]); }
};

inline float LiberaFormulaDegToRad(float x) { return x * 0.0174532924f; }
struct DegToRad final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaDegToRad(inputs...); }
};

inline float LiberaFormulaRadToDeg(float x) { return x * 57.2957764f; }
struct RadToDeg final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaRadToDeg(inputs...); }
};

inline auto LiberaFormulaTan(float x) { return math::deterministic::tan(x); }
struct Tan final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaRounded(LiberaFormulaTan(inputs...)); }
    static float terms(float x) noexcept { return abs(x) > 65536.0f ? 3.0e38f : 1.0f + math::deterministic::tan(x) * math::deterministic::tan(x); }
    static float termsOf(const float* inputs) noexcept { return terms(inputs[0]); }
};

inline auto LiberaFormulaExp2(float x) { return math::deterministic::exp2(x); }
struct Exp2 final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = false;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaRounded(LiberaFormulaExp2(inputs...)); }
};

inline auto LiberaFormulaLog10(float x) { return math::deterministic::log10(x); }
struct Log10 final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = true;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::NonFinite;
    static bool allowed(float x) noexcept { return x > 0.0f; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaRounded(LiberaFormulaLog10(inputs...)); }
    static float terms(float) noexcept { return 1.0f; }
    static float termsOf(const float* inputs) noexcept { return terms(inputs[0]); }
};

inline auto LiberaFormulaATan(float x) { return math::deterministic::atan(x); }
struct ATan final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaRounded(LiberaFormulaATan(inputs...)); }
};

inline auto LiberaFormulaATan2(float y, float x) { return math::deterministic::atan2(y, x); }
struct ATan2 final
{
    static constexpr unsigned kInputs = 2;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaRounded(LiberaFormulaATan2(inputs...)); }
};

inline float LiberaFormulaNormalizeRad(float x)
{
    float rest = LiberaFormulaMod(x, 6.28318548f);
    return rest >= 3.14159274f ? rest - 6.28318548f : (rest < -3.14159274f ? rest + 6.28318548f : rest);
}
struct NormalizeRad final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaNormalizeRad(inputs...); }
};

inline float LiberaFormulaNormalizeDeg(float x)
{
    float rest = LiberaFormulaMod(x, 360.0f);
    return rest >= 180.0f ? rest - 360.0f : (rest < -180.0f ? rest + 360.0f : rest);
}
struct NormalizeDeg final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kVector = false;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaNormalizeDeg(inputs...); }
};

// For the recorded reference (Core/tests/Vm/FormulaTests.cpp). packet: which input each GPU operand is. fixedInput: the input
// that has no operand (kLbVmNoInput: none), and the number that the GPU takes for it. terms: what gpuTolerance is measured
// against, if not the result.
inline constexpr std::uint8_t kLbVmNoInput = 255;
inline constexpr std::uint16_t kLbVmNoInstruction = 65535;
struct LbVmFormulaInfo final
{
    const char* name;
    std::uint8_t node; // 0: none, only the GPU has the operation
    std::uint16_t gpuInstruction; // kLbVmNoInstruction: none
    std::uint8_t lanes; // of an input: 1, or the whole vector that the node takes
    std::uint8_t resultLanes;
    std::uint8_t narrow[2]; // the nodes for 2 and 3 lanes, else 0
    std::uint8_t inputCount;
    std::uint8_t operandCount;
    std::uint8_t packet[5];
    std::uint8_t inputsPerOperand[4]; // 2: the input and the next one are the operand's x and y
    std::uint8_t fixedInput;
    float fixedValue;
    bool finite;
    Result error;
    float (*terms)(const float* inputs) noexcept;
    std::uint32_t gpuTolerance;
    bool ownRule; // the GPU does not give 0 for each error of the CPU
};
inline constexpr LbVmFormulaInfo kLbVmFormulas[43] = {
    {"Add", 0, 3, 1, 1, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, nullptr, 0, true},
    {"Sub", 0, 4, 1, 1, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, nullptr, 0, true},
    {"Mul", 0, 5, 1, 1, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, nullptr, 0, true},
    {"Div", 0, 6, 1, 1, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, false, Result::DivideByZero, nullptr, 3, true},
    {"Abs", 1, 19, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"Sign", 4, 25, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"Floor", 2, 20, 1, 1, {0, 0}, 2, 1, {0}, {1}, 1, 1.0f, false, Result::DivideByZero, nullptr, 0, false},
    {"Round", 3, 22, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"Sqrt", 5, 27, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::NonFinite, nullptr, 4, false},
    {"Min", 18, 10, 1, 1, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"Max", 19, 11, 1, 1, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"Clamp", 20, 9, 1, 1, {0, 0}, 3, 3, {0, 1, 2}, {1, 1, 1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"Lerp", 21, 30, 1, 1, {0, 0}, 3, 3, {0, 1, 2}, {1, 1, 1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, Lerp::termsOf, 4, false},
    {"Frac", 49, 23, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 1, false},
    {"Ceil", 50, 21, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"Smoothstep", 53, 31, 1, 1, {0, 0}, 3, 3, {1, 2, 0}, {1, 1, 1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 8, false},
    {"EaseSpeeds", 66, 88, 1, 1, {0, 0}, 3, 3, {0, 1, 2}, {1, 1, 1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, EaseSpeeds::termsOf, 4, false},
    {"Saturate", 55, 36, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"Dot", 32, 33, 4, 1, {26, 29}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, Dot::termsOf, 4, false},
    {"Cross", 34, 34, 3, 3, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, Cross::termsOf, 4, false},
    {"Length", 31, 13, 4, 1, {25, 28}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, nullptr, 8, false},
    {"Normalize", 33, 12, 4, 4, {27, 30}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 12, false},
    {"Mod", 48, 24, 1, 1, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, true, Result::DivideByZero, nullptr, 0, false},
    {"Sin", 9, 7, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, Sin::termsOf, 4, false},
    {"Cos", 10, 8, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, Cos::termsOf, 4, false},
    {"Exp", 51, 28, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, nullptr, 8, false},
    {"Log", 7, 29, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::NonFinite, Log::termsOf, 8, false},
    {"Pow", 6, 26, 1, 1, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, nullptr, 256, false},
    {"Ease", 58, 48, 1, 1, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, Ease::termsOf, 32, false},
    {"Remap", 0, 32, 1, 1, {0, 0}, 5, 3, {0, 1, 3}, {1, 2, 2}, kLbVmNoInput, 0.0f, false, Result::DivideByZero, Remap::termsOf, 8, false},
    {"InverseLerp", 54, kLbVmNoInstruction, 1, 1, {0, 0}, 3, 3, {0, 1, 2}, {1, 1, 1}, kLbVmNoInput, 0.0f, false, Result::DivideByZero, nullptr, 4, false},
    {"Step", 56, kLbVmNoInstruction, 1, 1, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"Truncate", 57, kLbVmNoInstruction, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"Mad", 22, 89, 1, 1, {0, 0}, 3, 3, {0, 1, 2}, {1, 1, 1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, Mad::termsOf, 2, false},
    {"DegToRad", 14, kLbVmNoInstruction, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 1, false},
    {"RadToDeg", 15, kLbVmNoInstruction, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, nullptr, 1, false},
    {"Tan", 11, kLbVmNoInstruction, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, Tan::termsOf, 16, false},
    {"Exp2", 52, kLbVmNoInstruction, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, nullptr, 256, false},
    {"Log10", 8, kLbVmNoInstruction, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::NonFinite, Log10::termsOf, 8, false},
    {"ATan", 12, kLbVmNoInstruction, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"ATan2", 13, kLbVmNoInstruction, 1, 1, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"NormalizeRad", 16, kLbVmNoInstruction, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
    {"NormalizeDeg", 17, kLbVmNoInstruction, 1, 1, {0, 0}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},
};
} // namespace liberafx::vm_formula
