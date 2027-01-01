// #647 F5: the clock of the live preview (PreviewClock, LbPackagePreviewContract.h). A previewed effect follows the editor's times and
// nothing else: here a made-up effect that only adds up its steps. What a real effect makes of it: FixedStepTests.cpp.
#include "liberafx/engine/Live/LbPackagePreviewContract.h"
#include "../TestCheck.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace {
using liberafx::host::PreviewClock;
using Order = PreviewClock::Order;

struct Effect final {
    double time = 0.0;
    int restarts = 0;
    std::vector<double> ends; // where its frames ended

    // One engine frame, in which each step takes this long. Returns the steps.
    std::uint32_t frame(PreviewClock& clock, double millisecondsPerStep = 0.0)
    {
        auto steps = std::uint32_t{};
        auto delta = 0.0;
        for (;;) {
            const auto order = clock.next(time, steps, steps * millisecondsPerStep, delta);
            if (order == Order::Done) return steps;
            if (order == Order::Restart) {
                LIBERAFX_CHECK(time > 0.0);
                time = 0.0;
                ++restarts;
                continue;
            }
            LIBERAFX_CHECK(delta > 0.0 && delta <= PreviewClock::kLbLongestStep);
            time += delta;
            ends.push_back(time);
            ++steps;
        }
    }
};

bool near(double a, double b) { return std::abs(a - b) <= PreviewClock::kLbSameTime; }

// Two states that arrive in one engine frame are two frames of the effect.
void pairs()
{
    auto clock = PreviewClock{};
    auto effect = Effect{};
    for (auto state = 1; state <= 20; state += 2) {
        clock.setTime(state / 144.0);
        clock.setTime((state + 1) / 144.0);
        LIBERAFX_CHECK(effect.frame(clock) == 2 && !clock.isBehind(effect.time));
    }
    LIBERAFX_CHECK(effect.ends.size() == 20 && effect.restarts == 0);
    for (auto state = 1; state <= 20; ++state) LIBERAFX_CHECK(near(effect.ends[state - 1], state / 144.0));
    LIBERAFX_CHECK(effect.frame(clock) == 0); // no new state: it stands still, also while the editor plays
    clock.setTime(20 / 144.0);
    LIBERAFX_CHECK(effect.frame(clock) == 0 && effect.restarts == 0);
}

// The same late in a long effect: a double still tells such times apart, a float would not.
void late()
{
    constexpr auto kLbFirst = 144000; // 1,000 s
    auto clock = PreviewClock{};
    auto effect = Effect{kLbFirst / 144.0};
    clock.setTime(kLbFirst / 144.0);
    for (auto state = 1; state <= 1000; state += 2) {
        clock.setTime((kLbFirst + state) / 144.0);
        clock.setTime((kLbFirst + state + 1) / 144.0);
        LIBERAFX_CHECK(effect.frame(clock) == 2 && !clock.isBehind(effect.time));
    }
    LIBERAFX_CHECK(effect.restarts == 0 && near(effect.time, (kLbFirst + 1000) / 144.0));
    clock.setTime((kLbFirst + 999) / 144.0); // one state back is a step back here too
    auto delta = 0.0;
    LIBERAFX_CHECK(clock.next(effect.time, 0, 0.0, delta) == Order::Restart);
}

// Paused at 1.0 s while the effect is at 1.05 s: it ends at 1.0 s.
void ahead()
{
    auto clock = PreviewClock{};
    auto effect = Effect{1.05};
    clock.setTime(1.0);
    while (clock.isBehind(effect.time) || effect.restarts == 0) effect.frame(clock);
    LIBERAFX_CHECK(effect.restarts == 1 && near(effect.time, 1.0));
}

// More states than the queue holds: the oldest merge, the newest 64 each end a frame.
void fullQueue()
{
    auto clock = PreviewClock{};
    auto effect = Effect{};
    for (auto state = 1; state <= 200; ++state) clock.setTime(state / 144.0);
    while (clock.isBehind(effect.time)) LIBERAFX_CHECK(effect.frame(clock) <= PreviewClock::kLbStepsPerFrame);
    LIBERAFX_CHECK(near(effect.time, 200 / 144.0) && effect.ends.size() < 200);
    for (auto state = 0; state < 64; ++state) LIBERAFX_CHECK(near(effect.ends[effect.ends.size() - 64 + state], (137 + state) / 144.0));
}

// Dragging the time in the editor: many states forward and back.
void scrubbing()
{
    auto clock = PreviewClock{};
    auto effect = Effect{};
    clock.setTime(100.0); // a long jump: 6,000 steps
    LIBERAFX_CHECK(effect.frame(clock, 1.0) == 8 && clock.isBehind(effect.time));    // 8 ms in an engine frame
    LIBERAFX_CHECK(effect.frame(clock, 20.0) == 1 && clock.isBehind(effect.time));   // at least one step
    LIBERAFX_CHECK(effect.frame(clock) == PreviewClock::kLbStepsPerFrame);           // and at most 60
    const auto before = effect.time;
    for (const auto time : {90.0, 80.0, before + 0.01}) clock.setTime(time); // back, but not behind what has been played
    LIBERAFX_CHECK(effect.frame(clock) == 1 && effect.restarts == 0 && near(effect.time, before + 0.01));
    for (const auto time : {5.0, 0.5, 3.0, 0.02}) clock.setTime(time); // the newest earlier one wins at once
    LIBERAFX_CHECK(effect.frame(clock) == 2 && effect.restarts == 1 && near(effect.time, 0.02));
    // Back and forward again in one engine frame (the end of a loop): it starts again, although the newest time is later.
    clock.setTime(0.0);
    clock.setTime(0.03);
    LIBERAFX_CHECK(effect.frame(clock) == 2 && effect.restarts == 2 && near(effect.time, 0.03));
    clock.setTime(std::numeric_limits<double>::quiet_NaN());
    LIBERAFX_CHECK(effect.frame(clock) == 0 && effect.restarts == 3 && effect.time == 0.0);
}
}

int main()
{
    pairs();
    late();
    ahead();
    fullQueue();
    scrubbing();
    std::puts("PASS: the preview clock");
    return 0;
}
