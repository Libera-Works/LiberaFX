#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <cstdint>

// Exact time (#144 stage 5, docs/design/vm-typed-values.md "Time"). Every clock that accumulates counts unsigned
// 64-bit ticks of 1/705,600,000 s: 24, 25, 30, 48, 50, 60, 90, 100, 120 and 144 Hz steps are whole tick counts, so
// fixed steps add with no rounding and the sum of the deltas always equals the end time minus the start time.
//
// Time points that the scheduler and the VM pass around as double seconds are "on the grid": the double nearest to
// ticks / kLbTicksPerSecond. A grid time converts back to its tick count exactly (ticksFromGridSeconds) for at least
// kLbExactGridSeconds of effect time, so durations are added and differences taken in ticks, and float appears only
// where a node reads the value.
namespace liberafx::ticks {
inline constexpr std::uint64_t kLbTicksPerSecond = 705600000u;
// 2^52 ticks (about 74 days): below this every tick count has its own grid double.
inline constexpr double kLbExactGridSeconds = 4503599627370496.0 / 705600000.0;

// round(seconds x rate), half away from zero; negative and NaN give 0, too large saturates.
LIBERA_RUNTIME_CORE_API auto ticksFromSeconds(double seconds) noexcept -> std::uint64_t;
// The grid double of a tick count: ticks / rate in double, rounded once.
LIBERA_RUNTIME_CORE_API auto secondsFromTicks(std::uint64_t ticks) noexcept -> double;
// The tick count whose grid double is `seconds` (exact round trip of secondsFromTicks); seconds that are not a grid
// time round to the nearest tick.
LIBERA_RUNTIME_CORE_API auto ticksFromGridSeconds(double seconds) noexcept -> std::uint64_t;
// A duration authored in seconds (Delay, Life Time). A binary32 value (every VM value) stands for every exact time
// that rounds to it, so it becomes the simplest tick count among them: the one with the smallest denominator d
// (dividing the tick rate) such that float(secondsFromTicks(t)) equals the value. float(2/60) is 1.7 ns after 2/60,
// yet it is exactly 2/60 here, so a key on a frame boundary is due on that boundary. Other doubles round.
LIBERA_RUNTIME_CORE_API auto durationTicks(double seconds) noexcept -> std::uint64_t;
// The grid double of durationTicks: where an authored duration enters the scheduler (Delay, Life Time). Infinity and
// NaN pass through unchanged.
LIBERA_RUNTIME_CORE_API auto snapDuration(double seconds) noexcept -> double;
// later - earlier for grid times, taken in ticks and converted once (negative when earlier is later). Non-finite or
// negative inputs fall back to the double difference.
LIBERA_RUNTIME_CORE_API auto elapsedSeconds(double later, double earlier) noexcept -> double;
// at + duration for a grid time and a grid duration (an elapsedSeconds or snapDuration result), added in ticks.
// Non-finite or negative inputs fall back to the double sum (an infinite Life Time stays infinite).
LIBERA_RUNTIME_CORE_API auto add(double at, double duration) noexcept -> double;

// The length of a frame as an engine gives it, on the grid. Many engines give a float: that of 1/60 stands for exactly 1/60, as a
// duration does (durationTicks), so the same frame rate gives the same steps everywhere (#623). The last length is kept, because
// durationTicks tries denominators and most frames are as long as the one before.
class FrameLength final {
public:
    auto operator()(double seconds) noexcept -> double
    {
        if (seconds != given_)
        {
            given_ = seconds;
            grid_ = snapDuration(seconds);
        }
        return grid_;
    }

private:
    double given_ = 0, grid_ = 0;
};
} // namespace liberafx::ticks
