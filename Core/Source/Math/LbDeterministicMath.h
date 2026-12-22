#pragma once

// #144: Core's own float math functions. They give the same bits on every platform and compiler, unlike the C library.
// Each function evaluates in double using only IEEE operations that are correctly rounded (+ - * /, sqrt, floor,
// ldexp/frexp, conversions), then rounds to float once. NaN in gives NaN out; the NaN bit pattern is not part of the
// promise. Trigonometry is fully reduced for |x| <= 2^20 * pi/2 and stays deterministic, less accurate, beyond.
// docs/design/vm-typed-values.md, "Determinism rules".

#include <cstdint>

namespace liberafx::math::deterministic
{
auto sin(float x) noexcept -> float;
auto cos(float x) noexcept -> float;
auto tan(float x) noexcept -> float;
auto asin(float x) noexcept -> float;
auto acos(float x) noexcept -> float;
auto atan(float x) noexcept -> float;
auto atan2(float y, float x) noexcept -> float;
auto exp(float x) noexcept -> float;
auto exp2(float x) noexcept -> float;
auto log(float x) noexcept -> float;
auto log2(float x) noexcept -> float;
auto log10(float x) noexcept -> float;
auto pow(float x, float y) noexcept -> float;
auto cbrt(float x) noexcept -> float;
auto hypot(float x, float y) noexcept -> float;
// Double versions (same kernels, no final rounding to float) for Core code that keeps double intermediates.
auto sin(double x) noexcept -> double;
auto cos(double x) noexcept -> double;
auto tan(double x) noexcept -> double;
auto asin(double x) noexcept -> double;
auto acos(double x) noexcept -> double;
auto atan(double x) noexcept -> double;
auto atan2(double y, double x) noexcept -> double;
auto exp(double x) noexcept -> double;
auto log(double x) noexcept -> double;
auto pow(double x, double y) noexcept -> double;
auto cbrt(double x) noexcept -> double;
auto hypot(double x, double y) noexcept -> double;
auto hypot(double x, double y, double z) noexcept -> double;
// Correctly rounded by IEEE 754, so the hardware instruction is already deterministic.
auto sqrt(float x) noexcept -> float;

// Sine and cosine of an angle in degrees. The angle is reduced exactly in degrees first, so multiples of 90 give exact
// 0 and +-1 (Transform and quaternion rotations rely on it).
void sinCosDegrees(float degrees, float& sine, float& cosine) noexcept;
// Same, in double, for callers that keep a double intermediate.
void sinCosDegrees(double degrees, double& sine, double& cosine) noexcept;
// Radian sine and cosine in double (used by slerp and the double-evaluated functions).
auto sinRadians(double x) noexcept -> double;
auto acosRadians(double x) noexcept -> double;
auto atan2Radians(double y, double x) noexcept -> double;

// Returns a * b + c evaluated in a separate translation unit. With contraction off this is two roundings; a build
// that fuses it gives different bits, which the determinism check reports.
auto contractionProbe(float a, float b, float c) noexcept -> float;
auto contractionProbe(double a, double b, double c) noexcept -> double;

// Rounds a double to float without undefined behaviour for values beyond the float range (they become +-inf).
auto toFloat(double value) noexcept -> float;
}
