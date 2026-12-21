#include "liberafx/math/LbFloatPolicy.h"
#include "liberafx/LbTicks.h"

#include <cmath>
#include <cstddef>
#include <limits>

// #144 stage 5: exact time. Only integer arithmetic and correctly rounded IEEE operations, so every platform agrees.
namespace liberafx::ticks {
namespace ticks_detail {
constexpr auto kRate = static_cast<double>(kLbTicksPerSecond);
// 2^63 ticks: far beyond any play time (about 415 years), and still exact as a double.
constexpr auto kMaxTicks = 9223372036854775808.0;

// The tick rate is 2^9 * 3^2 * 5^5 * 7^2, so it has 10 * 3 * 6 * 3 = 540 divisors (the denominators of tick times).
// A plain array: a debug standard library checks every std::array index, which takes a Debug build's constant
// evaluation past the compiler's step limit (MSVC and Clang with _ITERATOR_DEBUG_LEVEL=2).
struct Denominators final {
    std::uint64_t values[540]{};
    std::size_t count = 0;
};
constexpr auto makeDenominators() noexcept -> Denominators
{
    auto out = Denominators{};
    auto two = std::uint64_t{1};
    for (auto a = 0; a <= 9; ++a, two *= 2) {
        auto three = std::uint64_t{1};
        for (auto b = 0; b <= 2; ++b, three *= 3) {
            auto five = std::uint64_t{1};
            for (auto c = 0; c <= 5; ++c, five *= 5) {
                auto seven = std::uint64_t{1};
                for (auto d = 0; d <= 2; ++d, seven *= 7) out.values[out.count++] = two * three * five * seven;
            }
        }
    }
    // Ascending insertion sort, so the first denominator that fits is the smallest.
    for (auto i = std::size_t{1}; i < out.count; ++i)
        for (auto j = i; j > 0 && out.values[j - 1] > out.values[j]; --j) {
            const auto swap = out.values[j];
            out.values[j] = out.values[j - 1];
            out.values[j - 1] = swap;
        }
    return out;
}
constexpr auto kDenominators = makeDenominators();
static_assert(kDenominators.count == 540 && kDenominators.values[0] == 1 &&
              kDenominators.values[539] == kLbTicksPerSecond);

auto readsAs(std::uint64_t ticks, float value) noexcept -> bool
{
    return static_cast<float>(secondsFromTicks(ticks)) == value;
}
} // namespace ticks_detail
using namespace ticks_detail;

auto ticksFromSeconds(double seconds) noexcept -> std::uint64_t
{
    if (!(seconds > 0)) return 0;
    const auto scaled = seconds * kRate;
    if (!(scaled < kMaxTicks)) return static_cast<std::uint64_t>(kMaxTicks);
    return static_cast<std::uint64_t>(std::floor(scaled + 0.5));
}

auto secondsFromTicks(std::uint64_t ticks) noexcept -> double
{
    return static_cast<double>(ticks) / kRate;
}

auto ticksFromGridSeconds(double seconds) noexcept -> std::uint64_t
{
    const auto nearest = ticksFromSeconds(seconds);
    if (secondsFromTicks(nearest) == seconds) return nearest;
    if (nearest > 0 && secondsFromTicks(nearest - 1) == seconds) return nearest - 1;
    if (nearest < static_cast<std::uint64_t>(kMaxTicks) && secondsFromTicks(nearest + 1) == seconds) return nearest + 1;
    return nearest;
}

auto durationTicks(double seconds) noexcept -> std::uint64_t
{
    if (!(seconds > 0)) return 0;
    const auto single = static_cast<float>(seconds);
    if (!std::isfinite(single) || static_cast<double>(single) != seconds) return ticksFromSeconds(seconds);
    // Every real number in [low, high] rounds to `single`; the interval is widened by one tick on each side and
    // each candidate is checked by reading it back as float, so the bounds need not be exact.
    const auto below = static_cast<double>(std::nextafter(single, 0.0f));
    const auto above = static_cast<double>(std::nextafter(single, std::numeric_limits<float>::infinity()));
    const auto low = ticksFromSeconds((below + seconds) * 0.5);
    const auto high = std::isfinite(above) ? ticksFromSeconds((seconds + above) * 0.5) : ticksFromSeconds(seconds);
    const auto first = low > 0 ? low - 1 : 0;
    const auto last = high + 1;
    for (auto index = std::size_t{}; index < kDenominators.count; ++index) {
        const auto step = kLbTicksPerSecond / kDenominators.values[index];
        const auto multiple = (first + step - 1) / step * step;
        for (auto candidate = multiple; candidate <= last; candidate += step) {
            if (readsAs(candidate, single)) return candidate;
            if (step > last - first) break;
        }
    }
    return ticksFromSeconds(seconds);
}

auto elapsedSeconds(double later, double earlier) noexcept -> double
{
    if (!std::isfinite(later) || !std::isfinite(earlier)) return later - earlier;
    if (later >= 0 && earlier >= 0) {
        const auto a = ticksFromGridSeconds(later), b = ticksFromGridSeconds(earlier);
        return a >= b ? secondsFromTicks(a - b) : -secondsFromTicks(b - a);
    }
    return later - earlier;
}

auto snapDuration(double seconds) noexcept -> double
{
    if (!std::isfinite(seconds) || seconds < 0) return seconds;
    return secondsFromTicks(durationTicks(seconds));
}

auto add(double at, double duration) noexcept -> double
{
    if (!std::isfinite(at) || !std::isfinite(duration) || at < 0 || duration < 0) return at + duration;
    return secondsFromTicks(ticksFromGridSeconds(at) + ticksFromGridSeconds(duration));
}
} // namespace liberafx::ticks
