// #574: the births of a GPU particle system (LbGpuSpawnClock.h).
#include "liberafx/engine/Gpu/LbGpuSpawnClock.h"
#include "../TestCheck.h"

#include <cmath>
#include <initializer_list>
#include <limits>

using namespace liberafx::gpu_spawn;

int main()
{
    auto step = SpawnStep{};
    {
        // 10 a second in steps of a quarter: 2.5 each, so 2, 3, 2, 3, round a ring of 4.
        auto clock = SpawnClock{};
        auto cursor = 0u, born = 0u, frame = 0u;
        for (const auto count : {2u, 3u, 2u, 3u})
        {
            LIBERAFX_CHECK(clock.step(4, 10, 0.25, step));
            LIBERAFX_CHECK(step.count == count && step.start == cursor && step.bornBefore == born && step.frame == frame);
            LIBERAFX_CHECK(step.constraintTotal == born + count);
            cursor = (cursor + count) % 4;
            born += count;
            ++frame;
        }
        LIBERAFX_CHECK(clock.frame() == 4);
    }
    {
        // Over the capacity: 6.25 births for 4 slots. The fraction stays, so the third step after it has a birth.
        auto clock = SpawnClock{};
        LIBERAFX_CHECK(clock.step(4, 6.25, 1, step) && step.count == 4);
        LIBERAFX_CHECK(clock.step(4, 0.25, 1, step) && step.count == 0);
        LIBERAFX_CHECK(clock.step(4, 0.25, 1, step) && step.count == 0);
        LIBERAFX_CHECK(clock.step(4, 0.25, 1, step) && step.count == 1);
    }
    {
        // Over a longer time the births are the authored rate, at every frame rate: 37.5 a second for 60 seconds.
        for (const auto frames : {24, 60, 144})
        {
            auto clock = SpawnClock{};
            auto born = 0u;
            for (auto frame = 0; frame < frames * 60; ++frame)
            {
                LIBERAFX_CHECK(clock.step(64, 37.5, 1.0 / frames, step));
                born += step.count;
            }
            LIBERAFX_CHECK(born == 2250 || born == 2249); // the sum of the fractions may end just below the last whole birth
        }
    }
    {
        // Bursts: at most the capacity waits, and the births of the rate go first.
        auto clock = SpawnClock{};
        LIBERAFX_CHECK(clock.addBurst(3, 4) == 3 && clock.addBurst(3, 4) == 1 && clock.addBurst(1, 4) == 0 && clock.burst() == 4);
        LIBERAFX_CHECK(clock.step(4, 3, 1, step) && step.count == 4 && clock.burst() == 0);
        LIBERAFX_CHECK(clock.step(4, 0, 1, step) && step.count == 0 && step.bornBefore == 4); // the rest of the burst is lost
        LIBERAFX_CHECK(clock.addBurst(2, 4) == 2 && clock.step(4, 3, 0, step) && step.count == 2); // also in a step of no time
        clock.addBurst(2, 4);
        clock.clearBurst();
        LIBERAFX_CHECK(clock.step(4, 0, 1, step) && step.count == 0);
    }
    {
        // The first step runs at time 0. In a pause none does; what was triggered is born together when time moves, up to the capacity.
        auto clock = SpawnClock{};
        clock.addBurst(1, 4);
        LIBERAFX_CHECK(clock.runs(0) && clock.step(4, 0, 0, step) && step.count == 1);
        LIBERAFX_CHECK(!clock.runs(0) && clock.addBurst(2, 4) == 2 && !clock.runs(0) && clock.addBurst(1, 4) == 1);
        LIBERAFX_CHECK(clock.runs(0.01) && clock.step(4, 0, 0.01, step) && step.count == 3 && clock.burst() == 0);
        LIBERAFX_CHECK(clock.step(4, 0, 0.01, step) && step.count == 0); // not twice
        clock.addBurst(3, 4);
        LIBERAFX_CHECK(clock.addBurst(3, 4) == 1 && clock.step(4, 0, 0.01, step) && step.count == 4);
        clock.stop();
        LIBERAFX_CHECK(!clock.runs(0) && clock.runs(0.01));
        clock.reset();
        LIBERAFX_CHECK(clock.runs(0));
        clock.stop(); // stopped before its first step
        LIBERAFX_CHECK(!clock.runs(0));
    }
    {
        // Stopped by the quality tier: the ring, the fraction, the burst and the count of the Constraints begin anew; ids go on.
        auto clock = SpawnClock{};
        LIBERAFX_CHECK(clock.step(4, 2.75, 1, step) && step.count == 2);
        clock.addBurst(1, 4);
        clock.stop();
        LIBERAFX_CHECK(clock.step(4, 1.5, 1, step));
        LIBERAFX_CHECK(step.count == 1 && step.start == 0 && step.bornBefore == 2 && step.frame == 1 && step.constraintTotal == 1);
        clock.reset();
        LIBERAFX_CHECK(clock.step(4, 1.5, 1, step) && step.count == 1 && step.bornBefore == 0 && step.frame == 0);
    }
    {
        // The caller gives the slots: the ring goes on behind them, and the count of the Constraints agrees with it.
        auto clock = SpawnClock{};
        clock.addBurst(1, 8);
        step = clock.place(8, 6, 3);
        LIBERAFX_CHECK(step.start == 6 && step.count == 3 && step.bornBefore == 0 && step.frame == 0 && step.constraintTotal % 8 == 1);
        LIBERAFX_CHECK(!clock.runs(0) && clock.burst() == 1 && clock.step(8, 0, 1, step) && step.start == 1 && step.count == 1 && step.bornBefore == 3);
    }
    {
        // What is no number moves nothing.
        auto clock = SpawnClock{};
        clock.addBurst(1, 4);
        const auto nan = std::numeric_limits<double>::quiet_NaN(), huge = std::numeric_limits<double>::max();
        LIBERAFX_CHECK(!clock.step(0, 1, 1, step) && !clock.step(4, nan, 1, step) && !clock.step(4, 1, nan, step));
        LIBERAFX_CHECK(!clock.step(4, -1, 1, step) && !clock.step(4, 1, -1, step) && !clock.step(4, huge, 10, step));
        LIBERAFX_CHECK(clock.frame() == 0 && clock.burst() == 1);
        LIBERAFX_CHECK(clock.step(4, huge, 1, step) && step.count == 4); // a number, only too many
    }
    return 0;
}
