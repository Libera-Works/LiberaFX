#pragma once

// How much work the fluids of a process give the graphics card for one picture (#622, docs/design/fluid-budget.md). An operating system takes the
// card away from a program whose work does not end in time, about two seconds on Windows, and then everything on the screen is gone. So the
// steps of all fluids share one limit. Below it nothing changes. A fluid that has no room waits: its time is kept, and a later picture makes up
// for it, as for any long frame. Who waits longest comes first, so no fluid stands still because others were made before it.

#include "liberafx/engine/Gpu/LbGpuWorkFluids.h"

#include <cstdint>
#include <mutex>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::gpu {

// Cells times passes. A card of 2021 in the middle of its range does about 6 thousand million of them in a second, so this is less than a tenth
// of a second there, and less than a second on a card that is ten times slower.
inline constexpr std::uint64_t kLbFluidBudget = std::uint64_t{1} << 29;

// Any thread.
class LIBERA_RUNTIME_CORE_API FluidBudget final
{
public:
    explicit FluidBudget(std::uint64_t most = kLbFluidBudget) noexcept : most_(most) {}

    // The one of the process.
    static auto shared() noexcept -> FluidBudget&;

    [[nodiscard]] auto most() const noexcept -> std::uint64_t { return most_; }
    // Whether work of this cost may go out for this picture. ticket: of the fluid, 0 when it does not wait; it changes here only. A fluid that
    // does not ask again for a picture has lost its place.
    auto take(std::uint64_t picture, std::uint64_t cost, std::uint64_t& ticket) noexcept -> bool;
    // Whether a fluid waits now. What plays faster than the time, as a preview that catches up, makes no more steps for this picture then. Those
    // that went while they waited are forgotten when this was asked some times and no fluid took a step between.
    [[nodiscard]] auto waits() noexcept -> bool;
    // The card has done all that was sent, as after a wait for it: the picture has its full room again.
    void finished() noexcept;

private:
    struct Waiter final {
        std::uint64_t ticket = 0, cost = 0;
        bool came = false; // for the picture of now
    };
    static constexpr std::uint32_t kLbForgotten = 8; // more pictures than a render thread is behind

    std::mutex lock_;
    const std::uint64_t most_;
    std::uint64_t picture_ = 0, used_ = 0, tickets_ = 0;
    std::uint32_t asked_ = 0;     // waits(), since the last step
    std::vector<Waiter> waiters_; // by ticket, the oldest first
};

} // namespace liberafx::gpu

namespace liberafx::gpu_work {

struct FluidPace final {
    double delta = 0;  // for the step of this picture; 0: the fluid waits, and shows what it has
    bool held = false; // the limit took effect
};

// Before the step of a fluid: how far it goes for this picture. picture: any number that is another one for each picture of the engine; 0: there
// are no pictures, and nothing is limited. delta 0 stays 0.
// The limit is for playing in real time. A sequence of pictures for the editor must be the same each time, whatever else plays, so an engine gives
// 0 for its steps and waits for the graphics card after each.
LIBERA_RUNTIME_CORE_API auto paceFluid(Fluid2DWork& work, const gpu::Fluid2DSettings& settings, double delta, std::uint64_t picture,
    gpu::FluidBudget& budget = gpu::FluidBudget::shared()) noexcept -> FluidPace;
LIBERA_RUNTIME_CORE_API auto paceFluid(Fluid3DWork& work, const gpu::Fluid3DSettings& settings, double delta, std::uint64_t picture,
    gpu::FluidBudget& budget = gpu::FluidBudget::shared()) noexcept -> FluidPace;

} // namespace liberafx::gpu_work
