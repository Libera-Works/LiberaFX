// #144 GPU math (docs/design/vm-typed-values.md, "GPU math" and "Fast math"): the accurate functions of
// Core/Shared/Shaders/GpuShared/LiberaMath.lsl stay within the stated tolerance of Core's LbDeterministicMath, and the wrap of
// huge angles has the same bits with fused operations. The Fast functions are one text for both sides (#395); their recorded
// bits are in LbMathDeterminism.cpp. Real GPUs add their own division and subnormal behaviour; the engine GPU checks measure that.
#include "../../Source/Math/LbDeterministicMath.h"
#include "../../Source/Gpu/LbLslCpp.h"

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

namespace liberafx::gpu_math_parity_test
{
using namespace liberafx::gpu_reference;
#define LIBERA_LOOP
#include "../../Source/Math/LbFastMath.generated.inl"
#undef LIBERA_LOOP
} // namespace liberafx::gpu_math_parity_test

namespace
{
namespace det = liberafx::math::deterministic;
namespace lfx_lsl = liberafx::gpu_math_parity_test;
auto failures = 0;

void require(bool condition, const char* what)
{
    if (condition) return;
    ++failures;
    std::printf("FAILED: %s\n", what);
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
// a * b + c with one rounding. The fmaf of MinGW's library rounds ties wrong (13.0: 47,401 of 200,000 of the values below), so
// there it is computed in double: the product of two floats is exact in it, and so are the sums here.
float fusedMultiplyAdd(float a, float b, float c)
{
#if defined(__MINGW32__)
    return static_cast<float>(static_cast<double>(a) * static_cast<double>(b) + static_cast<double>(c));
#else
    return std::fmaf(a, b, c);
#endif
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
                fused = fusedMultiplyAdd(-m, -1.7817598e-05f, fusedMultiplyAdd(-m, 6.283203125f, fused));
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
    checkWrapFusionProof();
    checkAccurateTolerance();
    if (failures) return EXIT_FAILURE;
    std::puts("gpu math parity tests passed");
    return EXIT_SUCCESS;
}
