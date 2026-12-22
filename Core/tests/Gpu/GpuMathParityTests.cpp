// #144 GPU math (docs/design/vm-typed-values.md, "GPU math" and "Fast math"). Core/Shared/Shaders/GpuShared/
// LiberaMath.lsl, compiled here as C++ through a small HLSL shim (float literals suffixed at configure time):
//  - the Fast functions (LiberaMathF*) give the same bits as Core's LbFastMath on an IEEE device;
//  - the accurate functions (LiberaMath*) stay within the stated tolerance of Core's LbDeterministicMath.
// Real GPUs add their own division and subnormal behaviour; the engine GPU checks measure that part.
#include "../../Source/Math/LbDeterministicMath.h"
#include "../../Source/Math/LbFastMath.h"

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

namespace lfx_lsl
{
using uint = std::uint32_t;
struct float2
{
    float x, y;
    float2() = default;
    float2(float a, float b) : x(a), y(b) {}
};
struct float3
{
    float x, y, z;
    float3() = default;
    float3(float a, float b, float c) : x(a), y(b), z(c) {}
};
struct float4
{
    float x, y, z, w;
    float4() = default;
    float4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
};
inline float asfloat(uint v) { float f; std::memcpy(&f, &v, sizeof f); return f; }
inline uint asuint(float v) { uint u; std::memcpy(&u, &v, sizeof u); return u; }
inline float floor(float v) { return std::floor(v); }
inline float abs(float v) { return std::fabs(v); }
inline float sqrt(float v) { return std::sqrt(v); }
#define LIBERA_LOOP
#include "LiberaMath.lsl.inl"
#undef LIBERA_LOOP
} // namespace lfx_lsl

namespace
{
namespace det = liberafx::math::deterministic;
namespace fast = liberafx::math::fast;
auto failures = 0;

void require(bool condition, const char* what)
{
    if (condition) return;
    ++failures;
    std::printf("FAILED: %s\n", what);
}

auto bits(float value) -> std::uint32_t
{
    if (std::isnan(value)) return 0x7fc00000u;
    auto result = std::uint32_t{};
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

// The inputs of the Core determinism check: specials, uniform ranges, log-uniform magnitudes, raw bit patterns.
struct Generator final
{
    std::uint64_t state = 0;
    auto next() -> std::uint64_t
    {
        auto z = (state += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }
    auto sample(std::uint32_t index) -> float
    {
        constexpr float specials[] = {0.0f, -0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 2.0f, 3.14159265f, -3.14159265f, 1.57079633f,
            90.0f, 1e-30f, 1e30f, FLT_MIN, FLT_MAX, -FLT_MAX, 88.7f, -103.9f, 1e6f, 1e-40f,
            std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
            std::numeric_limits<float>::quiet_NaN()};
        if (index < std::size(specials)) return specials[index];
        const auto random = next();
        switch (index % 4)
        {
        case 0: return -10.0f + static_cast<float>(random >> 40) * 0x1p-24f * 20.0f;
        case 1: return -1.0f + static_cast<float>(random >> 40) * 0x1p-24f * 2.0f;
        case 2:
        {
            const auto value = std::ldexp(1.0f + static_cast<float>(random >> 41) * 0x1p-23f, static_cast<int>(random % 61) - 30);
            return (random & 0x100) ? -value : value;
        }
        default:
        {
            auto value = 0.0f;
            const auto word = static_cast<std::uint32_t>(random);
            std::memcpy(&value, &word, sizeof(value));
            return value;
        }
        }
    }
};

void checkFastBits()
{
    struct Case final
    {
        const char* name;
        std::function<float(float, float)> shader;
        std::function<float(float, float)> core;
    };
    const Case cases[] = {
        {"FSin", [](float x, float) { return lfx_lsl::LiberaMathFSin(x); }, [](float x, float) { return fast::sin(x); }},
        {"FCos", [](float x, float) { return lfx_lsl::LiberaMathFCos(x); }, [](float x, float) { return fast::cos(x); }},
        {"FTan", [](float x, float) { return lfx_lsl::LiberaMathFTan(x); }, [](float x, float) { return fast::tan(x); }},
        {"FExp", [](float x, float) { return lfx_lsl::LiberaMathFExp(x); }, [](float x, float) { return fast::exp(x); }},
        {"FLog", [](float x, float) { return lfx_lsl::LiberaMathFLog(x); }, [](float x, float) { return fast::log(x); }},
        {"FPow", [](float x, float y) { return lfx_lsl::LiberaMathFPow(x, y); }, [](float x, float y) { return fast::pow(x, y); }},
        {"FAtan2", [](float x, float y) { return lfx_lsl::LiberaMathFAtan2(x, y); }, [](float x, float y) { return fast::atan2(x, y); }},
    };
    for (const auto& item : cases)
    {
        auto first = Generator{0x51u};
        auto second = Generator{0x52u};
        auto mismatches = 0u;
        for (auto index = 0u; index < 65536; ++index)
        {
            const auto x = first.sample(index);
            const auto y = second.sample((index * 7u + 3u) % 65536u);
            if (bits(item.shader(x, y)) != bits(item.core(x, y)) && ++mismatches <= 3)
                std::printf("  %s(%a, %a): shader %a, core %a\n", item.name, x, y, item.shader(x, y), item.core(x, y));
        }
        std::printf("fast bits %-7s %u mismatches\n", item.name, mismatches);
        require(mismatches == 0, item.name);
    }
}

// Error relative to max(|expected|, 1), as DeterministicMathTests measures the Fast functions.
void checkAccurateTolerance()
{
    struct Case final
    {
        const char* name;
        std::function<float(float)> shader;
        std::function<float(float)> core;
        float low, high;
        double bound;
    };
    const Case cases[] = {
        {"sin", [](float x) { return lfx_lsl::LiberaMathSin(x); }, [](float x) { return det::sin(x); }, -1e4f, 1e4f, 4e-7},
        {"cos", [](float x) { return lfx_lsl::LiberaMathCos(x); }, [](float x) { return det::cos(x); }, -1e4f, 1e4f, 4e-7},
        {"tan", [](float x) { return lfx_lsl::LiberaMathTan(x); }, [](float x) { return det::tan(x); }, -1.5f, 1.5f, 1e-6},
        {"exp", [](float x) { return lfx_lsl::LiberaMathExp(x); }, [](float x) { return det::exp(x); }, -87.0f, 88.0f, 4e-7},
        {"log", [](float x) { return lfx_lsl::LiberaMathLog(x); }, [](float x) { return det::log(x); }, 1e-30f, 1e30f, 4e-7},
        {"pow2.5", [](float x) { return lfx_lsl::LiberaMathPow(x, 2.5f); }, [](float x) { return det::pow(x, 2.5f); }, 1e-10f, 1e10f, 4e-6},
        {"pow-x", [](float x) { return lfx_lsl::LiberaMathPow(1.7f, x); }, [](float x) { return det::pow(1.7f, x); }, -150.0f, 150.0f, 1e-5},
        {"atan2", [](float x) { return lfx_lsl::LiberaMathAtan2(x, -0.75f); }, [](float x) { return det::atan2(x, -0.75f); }, -1e3f, 1e3f, 4e-7},
        {"atan", [](float x) { return lfx_lsl::LiberaMathAtan(x); }, [](float x) { return det::atan(x); }, -1e3f, 1e3f, 4e-7},
        {"asin", [](float x) { return lfx_lsl::LiberaMathAsin(x); }, [](float x) { return det::asin(x); }, -1.0f, 1.0f, 4e-7},
        {"acos", [](float x) { return lfx_lsl::LiberaMathAcos(x); }, [](float x) { return det::acos(x); }, -1.0f, 1.0f, 4e-7},
    };
    for (const auto& item : cases)
    {
        auto worst = 0.0;
        for (auto index = 0u; index <= 200000; ++index)
        {
            const auto t = static_cast<double>(index) / 200000.0;
            auto x = static_cast<float>(item.low + (item.high - item.low) * t);
            if (item.low > 0)
                x = static_cast<float>(std::exp(std::log(double{item.low}) + (std::log(double{item.high}) - std::log(double{item.low})) * t));
            const auto expected = double{item.core(x)};
            if (!std::isfinite(expected) || std::fabs(expected) > 3e38) continue;
            const auto error = std::fabs(double{item.shader(x)} - expected) / std::max(std::fabs(expected), 1.0);
            worst = std::max(worst, error);
        }
        std::printf("gpu tolerance %-7s worst %.3g (bound %.0e)\n", item.name, worst, item.bound);
        require(worst <= item.bound, item.name);
    }
    require(lfx_lsl::LiberaMathSin(0.0f) == 0.0f && std::isnan(lfx_lsl::LiberaMathLog(-1.0f)), "accurate special values");
    require(lfx_lsl::LiberaMathPow(-2.0f, 3.0f) == -8.0f && lfx_lsl::LiberaMathPow(0.0f, 0.0f) == 1.0f, "accurate pow signs");
}
// The 2 pi wrap of huge angles must not depend on whether a GPU compiler fuses its multiply-subtract: the same wrap
// with every multiply-subtract as one fmaf must give the same bits for any finite float beyond 65536.
void checkWrapFusionProof()
{
    auto state = std::uint64_t{0x5eed0144};
    auto mismatches = 0;
    for (auto index = 0; index < 200000; ++index)
    {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        auto word = static_cast<std::uint32_t>(state >> 32);
        word = (word & 0x807fffffu) | ((0x8fu + (word >> 23) % 0x6fu) << 23);  // exponents 2^16 .. 2^126
        auto x = 0.0f;
        std::memcpy(&x, &word, sizeof(x));
        auto fused = x;
        for (auto pass = 0; pass < 24; ++pass)
        {
            if (fused > 65536.0f || fused < -65536.0f)
            {
                auto bitsValue = std::uint32_t{};
                const auto n = std::floor(fused * 0.159154943f);
                std::memcpy(&bitsValue, &n, sizeof(n));
                bitsValue &= 0xffff0000u;
                auto m = 0.0f;
                std::memcpy(&m, &bitsValue, sizeof(m));
                fused = std::fmaf(-m, -1.7817598e-05f, std::fmaf(-m, 6.283203125f, fused));
            }
        }
        const auto plain = lfx_lsl::LiberaMathWrapTwoPi(x);
        if (std::memcmp(&plain, &fused, sizeof(plain)) != 0 || !(plain <= 65536.0f && plain >= -65536.0f)) ++mismatches;
    }
    std::printf("wrap fusion proof   %d mismatches of 200000\n", mismatches);
    require(mismatches == 0, "the 2 pi wrap gives the same bits with fused multiply-subtracts");
}
} // namespace

int main()
{
    checkFastBits();
    checkWrapFusionProof();
    checkAccurateTolerance();
    if (failures) return EXIT_FAILURE;
    std::puts("gpu math parity tests passed");
    return EXIT_SUCCESS;
}
