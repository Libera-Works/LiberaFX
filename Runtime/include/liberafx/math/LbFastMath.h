#pragma once

// #144 Fast math: the functions behind the FSin, FCos, FTan, FExp, FLog, FPow, FAtan2, FSqrt and FRsqrt nodes ("F" for
// Fast). Less accurate than LbDeterministicMath.h, faster, and still deterministic: float-only IEEE operations in a fixed
// order (no double, no C library, no contraction), so x64 and ARM64 give the same bits. NaN in gives NaN out.
// Accuracy (measured, docs/design/vm-typed-values.md "Fast math"): sin/cos/tan a few 1e-6 relative on |x| <= 65536
// (beyond, the angle is wrapped by 2 pi in float first: deterministic, coarser), exp/log about 2 ulp, pow the exp error
// times |y log x|, atan2 about 2e-6, rsqrt/sqrt about 5e-6 relative.

namespace liberafx::math::fast
{
auto sin(float x) noexcept -> float;
auto cos(float x) noexcept -> float;
auto tan(float x) noexcept -> float;
auto exp(float x) noexcept -> float;
auto log(float x) noexcept -> float;
auto pow(float x, float y) noexcept -> float;
auto atan2(float y, float x) noexcept -> float;
auto sqrt(float x) noexcept -> float;
auto rsqrt(float x) noexcept -> float;
}
