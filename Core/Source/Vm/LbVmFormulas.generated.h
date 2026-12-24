// Generated from Core/Shared/Vm/Formulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT.
// The CPU VM's nodes and batch loops call these; an input that is not allowed is their error.
#pragma once

#include "../Math/LbFloatPolicy.h"
#include "../Gpu/LbLslCpp.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <cstdint>

namespace liberafx::vm_formula
{
using gpu_reference::abs;
using gpu_reference::ceil;
using gpu_reference::floor;
using gpu_reference::sqrt;
using gpu_reference::trunc;

// Bits rather than std::isfinite: some MSVC toolsets call out for each element.
inline bool LiberaFinite(float x) noexcept { return (gpu_reference::asuint(x) & 0x7f800000u) != 0x7f800000u; }

inline float LiberaFormulaAbs(float x) { return abs(x); }
struct Abs final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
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
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float, float low, float high) noexcept { return low != high && abs(high - low) <= 8.0e37f; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaSmoothstep(inputs...); }
};

inline float LiberaFormulaSaturate(float x) { return x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f; }
struct Saturate final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static constexpr bool kShared = false;
    static constexpr Result kError = Result::InvalidArgument;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaSaturate(inputs...); }
};

// For the recorded reference (Core/tests/Vm/FormulaTests.cpp). packet: which input each GPU operand is. fixedInput: the input
// that has no operand (kLbVmNoInput: none), and the number that the GPU takes for it. terms: what gpuTolerance is measured
// against, if not the result.
inline constexpr std::uint8_t kLbVmNoInput = 255;
struct LbVmFormulaInfo final
{
    const char* name;
    std::uint8_t node;
    std::uint16_t gpuInstruction;
    std::uint8_t inputCount;
    std::uint8_t operandCount;
    std::uint8_t packet[4];
    std::uint8_t fixedInput;
    float fixedValue;
    bool finite;
    Result error;
    float (*terms)(const float* inputs) noexcept;
    std::uint32_t gpuTolerance;
};
inline constexpr LbVmFormulaInfo kLbVmFormulas[13] = {
    {"Abs", 1, 19, 1, 1, {0}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0},
    {"Sign", 4, 25, 1, 1, {0}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0},
    {"Floor", 2, 20, 2, 1, {0}, 1, 1.0f, false, Result::DivideByZero, nullptr, 0},
    {"Round", 3, 22, 1, 1, {0}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0},
    {"Sqrt", 5, 27, 1, 1, {0}, kLbVmNoInput, 0.0f, true, Result::NonFinite, nullptr, 4},
    {"Min", 18, 10, 2, 2, {0, 1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0},
    {"Max", 19, 11, 2, 2, {0, 1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0},
    {"Clamp", 20, 9, 3, 3, {0, 1, 2}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0},
    {"Lerp", 21, 30, 3, 3, {0, 1, 2}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, Lerp::termsOf, 4},
    {"Frac", 49, 23, 1, 1, {0}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 1},
    {"Ceil", 50, 21, 1, 1, {0}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0},
    {"Smoothstep", 53, 31, 3, 3, {1, 2, 0}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 8},
    {"Saturate", 55, 36, 1, 1, {0}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0},
};
} // namespace liberafx::vm_formula
