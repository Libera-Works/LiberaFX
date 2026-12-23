// Generated from Core/Shared/Vm/Formulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT.
// The CPU VM's nodes and batch loops call these; an input that is not allowed is their error.
#pragma once

#include "../Math/LbFloatPolicy.h"
#include "../Gpu/LbLslCpp.h"

#include <cstdint>

namespace liberafx::vm_formula
{
using gpu_reference::abs;
using gpu_reference::ceil;
using gpu_reference::floor;

// Bits rather than std::isfinite: some MSVC toolsets call out for each element.
inline bool LiberaFinite(float x) noexcept { return (gpu_reference::asuint(x) & 0x7f800000u) != 0x7f800000u; }

inline float LiberaFormulaAbs(float x) { return abs(x); }
struct Abs final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaAbs(inputs...); }
};

inline float LiberaFormulaSign(float x) { return (x > 0.0f ? 1.0f : 0.0f) - (x < 0.0f ? 1.0f : 0.0f); }
struct Sign final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaSign(inputs...); }
};

inline float LiberaFormulaFrac(float x) { return x - floor(x); }
struct Frac final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaFrac(inputs...); }
};

inline float LiberaFormulaCeil(float x) { return ceil(x); }
struct Ceil final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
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
    static bool allowed(float, float low, float high) noexcept { return low != high && abs(high - low) <= 8.0e37f; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaSmoothstep(inputs...); }
};

inline float LiberaFormulaSaturate(float x) { return x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f; }
struct Saturate final
{
    static constexpr unsigned kInputs = 1;
    static constexpr bool kLimited = false;
    static constexpr bool kFinite = true;
    static bool allowed(float) noexcept { return true; }
    template <typename... Inputs> static float value(Inputs... inputs) noexcept { return LiberaFormulaSaturate(inputs...); }
};

// For the recorded reference (Core/tests/Vm/FormulaTests.cpp). packet: which input each GPU operand is.
struct LbVmFormulaInfo final
{
    const char* name;
    std::uint8_t node;
    std::uint16_t gpuInstruction;
    std::uint8_t inputCount;
    std::uint8_t packet[4];
    std::uint32_t gpuTolerance;
};
inline constexpr LbVmFormulaInfo kLbVmFormulas[6] = {
    {"Abs", 1, 19, 1, {0}, 0},
    {"Sign", 4, 25, 1, {0}, 0},
    {"Frac", 49, 23, 1, {0}, 1},
    {"Ceil", 50, 21, 1, {0}, 0},
    {"Smoothstep", 53, 31, 3, {1, 2, 0}, 8},
    {"Saturate", 55, 36, 1, {0}, 0},
};
} // namespace liberafx::vm_formula
