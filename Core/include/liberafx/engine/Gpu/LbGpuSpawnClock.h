#pragma once

// #574 (docs/design/gpu-children.md §8.5): the births of one GPU particle system, step by step: how many, in which slots of the ring, and
// what is left over. One rule for every engine:
//   - a rate gives rate x seconds births a step; the fraction stays for the next step, whether the rate is fixed or changes;
//   - a step has at most `capacity` births, those of the rate first. What is more is lost, the fraction is not;
//   - a step runs when time has moved, and the first one of a system always, also at time 0. Bursts of a pause wait for the next step and
//     are born together. CPU particles do the same, so a card behaves alike on both;
//   - a system that its quality tier stops begins anew when it runs again, but its frame number and the count of its births go on, so
//     that new particles get other random values than those before.

#include "liberafx/engine/Gpu/LbGpuWork.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace liberafx::gpu_spawn {

struct SpawnStep {
    std::uint32_t start = 0, count = 0;    // the slots of this step's births, round the ring
    std::uint32_t bornBefore = 0;          // births before this step, modulo 2^32 (#213: the particles' ids and Seeds)
    std::uint32_t frame = 0;               // steps before this one
    std::uint32_t constraintTotal = 0;     // gpu_work::constraintSpawnTotal after this step (#108, #479)
};

class SpawnClock final {
    double fraction_ = 0;
    std::uint32_t cursor_ = 0, burst_ = 0, frame_ = 0, born_ = 0, constraintTotal_ = 0;
    bool started_ = false;

public:
    // Births at the next step beside those of the rate. Returns how many of them have room; the others are lost.
    auto addBurst(std::uint32_t count, std::uint32_t capacity) noexcept -> std::uint32_t
    {
        const auto taken = std::min(count, capacity > burst_ ? capacity - burst_ : 0u);
        burst_ += taken;
        return taken;
    }
    auto burst() const noexcept -> std::uint32_t { return burst_; }
    void clearBurst() noexcept { burst_ = 0; }
    // Steps so far.
    auto frame() const noexcept -> std::uint32_t { return frame_; }

    // Whether the step of a frame in which the system's time moved by `moved` seconds runs. One that does not leaves everything that waits
    // for it: the burst, Event Points and their snapshot. Drawing goes on.
    auto runs(double moved) const noexcept -> bool { return moved > 0 || !started_; }

    // seconds: the part of the step in which the system emits. False, and nothing has moved, when capacity is 0 or the rate or
    // the seconds are negative or give no number.
    auto step(std::uint32_t capacity, double rate, double seconds, SpawnStep& out) noexcept -> bool
    {
        const auto amount = fraction_ + rate * seconds;
        if (capacity == 0 || !(rate >= 0) || !(seconds >= 0) || !std::isfinite(amount)) return false;
        const auto whole = std::floor(amount);
        auto count = static_cast<std::uint32_t>(std::min(whole, static_cast<double>(capacity)));
        count += std::min(burst_, capacity - count);
        fraction_ = amount - whole;
        burst_ = 0;
        out = place(capacity, cursor_, count);
        return true;
    }

    // A step whose births the caller gives: `count` from slot `start` on, round the ring. capacity is not 0. Rate and burst stay as they are.
    auto place(std::uint32_t capacity, std::uint32_t start, std::uint32_t count) noexcept -> SpawnStep
    {
        constraintTotal_ = gpu_work::constraintSpawnTotal(constraintTotal_, start, count, capacity);
        const auto step = SpawnStep{start, count, born_, frame_, constraintTotal_};
        cursor_ = static_cast<std::uint32_t>((std::uint64_t{start} + count) % capacity);
        born_ += count;
        ++frame_;
        started_ = true;
        return step;
    }

    // Its quality tier stops the system (#231): the engine clears its particles.
    void stop() noexcept
    {
        fraction_ = 0;
        cursor_ = burst_ = constraintTotal_ = 0;
        started_ = true; // when it runs again, it waits for time as CPU particles do
    }
    // The system starts again from its first step.
    void reset() noexcept { *this = {}; }
};

}
