// #150 the size of the fake lights' sum (LbFakeLight.h).
#include "liberafx/engine/Renderer/LbFakeLight.h"

#include <algorithm>
#include <cmath>

namespace liberafx::draw {

namespace fake_light_detail {
constexpr auto kLbLines = 540.0;
constexpr auto kLbWholeUpTo = 360.0; // lines: a small picture keeps a sum of its own size
constexpr auto kLbPast = 0.1;        // of kLbLines: how far past a limit the size must be

auto automatic(double part) noexcept -> std::uint32_t
{
    if (part * kLbLines <= kLbWholeUpTo) return 1;
    return static_cast<std::uint32_t>(std::clamp(std::floor(part + 0.5), 2.0, static_cast<double>(kLbFakeLightSmallest)));
}
} // namespace fake_light_detail
using namespace fake_light_detail;

auto fakeLightStep(double resolution, std::uint32_t width, std::uint32_t height, std::uint32_t previous) noexcept -> std::uint32_t
{
    if (!std::isfinite(resolution) || resolution < 0) return 0;
    if (resolution > 0)
    {
        auto best = 1u;
        for (auto step = 2u; step <= kLbFakeLightSmallest; ++step)
            if (std::fabs(resolution - 1.0 / step) < std::fabs(resolution - 1.0 / best) - 1e-9) best = step;
        return best;
    }
    // The lines of a 16:9 picture with as many pixels, so an upright one and half a split screen are judged fairly.
    const auto part = std::sqrt(static_cast<double>(width) * height * 9.0 / 16.0) / kLbLines;
    if (previous < 1 || previous > kLbFakeLightSmallest) return automatic(part);
    const auto atLeast = automatic(std::max(part - kLbPast, 0.0));
    const auto atMost = automatic(part + kLbPast);
    return std::clamp(previous, atLeast, atMost);
}

} // namespace liberafx::draw
