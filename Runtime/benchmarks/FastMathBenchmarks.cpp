// #144 Fast math speed: nanoseconds per call of each accurate deterministic function (LbDeterministicMath, double
// inside) and its Fast twin (LbFastMath, float only), over 1M inputs in the function's useful range, best of 5 runs.
// The C library is listed for reference only (Core never calls it). Results go to docs/design/vm-typed-values.md.
#include "liberafx/math/LbDeterministicMath.h"
#include "liberafx/math/LbFastMath.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
namespace det = liberafx::math::deterministic;
namespace fast = liberafx::math::fast;
volatile float sink = 0;

template <typename Function> auto measure(const std::vector<float>& a, const std::vector<float>& b, Function function) -> double
{
    auto best = 1e30;
    for (auto run = 0; run < 5; ++run)
    {
        const auto start = std::chrono::steady_clock::now();
        auto total = 0.0f;
        for (auto index = std::size_t{}; index < a.size(); ++index) total += function(a[index], b[index]);
        const auto end = std::chrono::steady_clock::now();
        sink = total;
        best = std::min(best, std::chrono::duration<double, std::nano>(end - start).count() / static_cast<double>(a.size()));
    }
    return best;
}

auto inputs(float low, float high, std::size_t count) -> std::vector<float>
{
    auto values = std::vector<float>(count);
    auto state = 0x12345678u;
    for (auto& value : values)
    {
        state = state * 1664525u + 1013904223u;
        value = low + (high - low) * static_cast<float>(state >> 8) * (1.0f / 16777216.0f);
    }
    return values;
}
} // namespace

int main()
{
    constexpr auto count = std::size_t{1} << 20;
    std::printf("function  accurate ns  Fast ns  speedup  (C library ns, reference only)\n");
    // Each function is a lambda inlined into its own loop (no std::function indirection).
    const auto row = [&](const char* name, float low, float high, float lowB, float highB, auto accurate, auto quick, auto library)
    {
        const auto a = inputs(low, high, count);
        const auto b = inputs(lowB, highB, count);
        const auto slow = measure(a, b, accurate);
        const auto fastNs = measure(a, b, quick);
        const auto libraryNs = measure(a, b, library);
        std::printf("%-8s  %11.2f  %7.2f  %6.2fx  (%.2f)\n", name, slow, fastNs, slow / fastNs, libraryNs);
    };
    row("sin", -100, 100, 0, 1, [](float x, float) { return det::sin(x); }, [](float x, float) { return fast::sin(x); }, [](float x, float) { return std::sin(x); });
    row("cos", -100, 100, 0, 1, [](float x, float) { return det::cos(x); }, [](float x, float) { return fast::cos(x); }, [](float x, float) { return std::cos(x); });
    row("tan", -1.5f, 1.5f, 0, 1, [](float x, float) { return det::tan(x); }, [](float x, float) { return fast::tan(x); }, [](float x, float) { return std::tan(x); });
    row("exp", -20, 20, 0, 1, [](float x, float) { return det::exp(x); }, [](float x, float) { return fast::exp(x); }, [](float x, float) { return std::exp(x); });
    row("log", 1e-3f, 1e3f, 0, 1, [](float x, float) { return det::log(x); }, [](float x, float) { return fast::log(x); }, [](float x, float) { return std::log(x); });
    row("pow", 0.01f, 10, -4, 4, [](float x, float y) { return det::pow(x, y); }, [](float x, float y) { return fast::pow(x, y); }, [](float x, float y) { return std::pow(x, y); });
    row("atan2", -10, 10, -10, 10, [](float x, float y) { return det::atan2(x, y); }, [](float x, float y) { return fast::atan2(x, y); }, [](float x, float y) { return std::atan2(x, y); });
    row("sqrt", 1e-3f, 1e3f, 0, 1, [](float x, float) { return det::sqrt(x); }, [](float x, float) { return fast::sqrt(x); }, [](float x, float) { return std::sqrt(x); });
    row("rsqrt", 1e-3f, 1e3f, 0, 1, [](float x, float) { return 1.0f / det::sqrt(x); }, [](float x, float) { return fast::rsqrt(x); }, [](float x, float) { return 1.0f / std::sqrt(x); });
    return 0;
}
