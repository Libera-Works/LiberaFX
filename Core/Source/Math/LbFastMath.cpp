#include "LbFloatPolicy.h"
#include "LbFastMath.h"
#include "../Gpu/LbLslCpp.h"

// #144 Fast math (the FSin family). Float only: every step is one IEEE float operation (or an exact integer/bit
// operation), written in a fixed order with contraction off, so x64 and ARM64 give the same bits. The formulas are those of
// the shaders, Core/Shared/Shaders/GpuShared/LiberaMath.lsl (LiberaMathF*): LbFastMath.generated.inl is that file as C++
// (FastMathCpp.cmake, #395). docs/design/vm-typed-values.md, "Fast math".
namespace liberafx::math::fast_math_shader
{
using namespace liberafx::gpu_reference;

// In place of the library's floor: a call in the text would cost the usual path registers. The sign is that of x, for -0 too.
inline auto floor(float x) noexcept -> float
{
    if (!(abs(x) < 8388608.0f)) return x; // From 2^23 on a float is a whole number.
    const auto whole = static_cast<int>(x);
    const auto value = static_cast<float>(whole - (static_cast<float>(whole) > x ? 1 : 0));
    return asfloat(asuint(value) | (asuint(x) & 0x80000000u));
}

#define LIBERA_LOOP
#include "LbFastMath.generated.inl"
#undef LIBERA_LOOP
} // namespace liberafx::math::fast_math_shader

namespace liberafx::math::fast
{
auto sin(float x) noexcept -> float { return fast_math_shader::LiberaMathFSin(x); }
auto cos(float x) noexcept -> float { return fast_math_shader::LiberaMathFCos(x); }
auto tan(float x) noexcept -> float { return fast_math_shader::LiberaMathFTan(x); }
auto exp(float x) noexcept -> float { return fast_math_shader::LiberaMathFExp(x); }
auto log(float x) noexcept -> float { return fast_math_shader::LiberaMathFLog(x); }
auto pow(float x, float y) noexcept -> float { return fast_math_shader::LiberaMathFPow(x, y); }
auto atan2(float y, float x) noexcept -> float { return fast_math_shader::LiberaMathFAtan2(y, x); }
} // namespace liberafx::math::fast
