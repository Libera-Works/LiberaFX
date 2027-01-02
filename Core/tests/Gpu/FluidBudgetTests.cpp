// #622: the work that all fluids of a process give the graphics card for one picture has a limit. Below it a step is the step that was asked for;
// above it a fluid waits, keeps its time, and comes before those that did not wait.
#include "../TestCheck.h"
#include "liberafx/engine/Gpu/LbFluidBudget.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace fluid_budget_tests
{
using namespace liberafx;
using gpu_work::paceFluid;

constexpr auto kLbFrame = 1.0 / 60;

auto water(std::uint32_t cells) -> gpu::Fluid3DSettings
{
    auto s = gpu::Fluid3DSettings{};
    s.model = 2;
    s.width = s.height = s.depth = cells;
    s.domainWidth = s.domainHeight = s.domainDepth = 2;
    s.maximumSubsteps = 16;
    return s;
}

auto cost(const gpu::Fluid3DSettings& s, double delta) -> std::uint64_t
{
    auto frame = gpu::Fluid3DFrame{};
    auto plan = gpu::Fluid3DPlan{};
    LIBERAFX_CHECK(gpu::makeFluid3DFrame(s, delta, frame) && gpu::makeFluid3DPlan(s, plan));
    return gpu::fluid3DCellCount(s) * plan.count * frame.substeps;
}

// What plays today stays as it is, to the last bit: one large fluid at 60 and at 30 pictures a second, and a paused one.
auto below() -> void
{
    auto budget = gpu::FluidBudget{};
    const auto settings = water(64);
    auto work = gpu_work::Fluid3DWork{};
    for (auto picture = std::uint64_t{1}; picture < 100; ++picture)
    {
        const auto delta = picture % 2 ? kLbFrame : 2 * kLbFrame;
        const auto paced = paceFluid(work, settings, delta, picture, budget);
        LIBERAFX_CHECK(paced.delta == delta && !paced.held && work.owed == 0 && work.ticket == 0 && work.discarded == 0);
        LIBERAFX_CHECK(paceFluid(work, settings, 0, picture, budget).delta == 0);
    }
    std::printf("water of 64 x 64 x 64 cells at 30 pictures a second: %.0f %% of the limit\n", 100.0 * double(cost(settings, 2 * kLbFrame)) / double(budget.most()));
    LIBERAFX_CHECK(!budget.waits());
    // An engine without pictures, and a Flow Map, which is made once.
    for (auto index = 0; index < 1000; ++index) LIBERAFX_CHECK(paceFluid(work, settings, kLbFrame, 0, budget).delta == kLbFrame);
    auto map = gpu::Fluid2DSettings{};
    map.model = 4;
    map.width = map.height = 1024;
    auto flat = gpu_work::Fluid2DWork{};
    for (auto index = 0; index < 1000; ++index) LIBERAFX_CHECK(paceFluid(flat, map, kLbFrame, 100, budget).delta == kLbFrame);
}

// The fault: a game that makes 150 steps by hand in one picture sent the work of 150, about 4 s on a fast card.
auto byHand() -> void
{
    const auto settings = water(64);
    auto budget = gpu::FluidBudget{};
    auto work = gpu_work::Fluid3DWork{};
    auto sent = std::uint64_t{}, all = std::uint64_t{};
    auto played = 0.0;
    for (auto step = 0; step < 150; ++step)
    {
        const auto paced = paceFluid(work, settings, kLbFrame, 1, budget);
        sent += paced.delta > 0 ? cost(settings, paced.delta) : 0;
        all += cost(settings, kLbFrame);
        played += paced.delta;
    }
    std::printf("150 steps in one picture: %.1f limits of work were asked for, %.2f were sent\n", double(all) / double(budget.most()), double(sent) / double(budget.most()));
    LIBERAFX_CHECK(all > 5 * budget.most() && sent <= budget.most() && sent * 2 > budget.most());
    LIBERAFX_CHECK(std::fabs(played + work.owed - 150 * kLbFrame) < 1e-9); // no time is lost by waiting
    LIBERAFX_CHECK(budget.waits());
    // The next picture goes on with what is owed.
    const auto next = paceFluid(work, settings, kLbFrame, 2, budget);
    LIBERAFX_CHECK(next.delta > kLbFrame && !next.held && work.owed == 0 && work.ticket == 0 && !budget.waits());
    // And after a wait for the card, the same picture has room again.
    while (paceFluid(work, settings, kLbFrame, 2, budget).delta > 0) {}
    budget.finished();
    LIBERAFX_CHECK(paceFluid(work, settings, kLbFrame, 2, budget).delta > 0);
    // A smoke that stands still is made once, so it never waits: no later step would make it.
    while (paceFluid(work, settings, kLbFrame, 2, budget).delta > 0) {}
    auto still = settings;
    still.still = 1;
    auto standing = gpu_work::Fluid3DWork{};
    const auto made = paceFluid(standing, still, kLbFrame, 2, budget);
    LIBERAFX_CHECK(made.delta == kLbFrame && !made.held);
}

// More fluids than there is room for: every one goes on, equally often, and a picture never gets more than the limit.
auto inTurn() -> void
{
    const auto settings = water(64);
    const auto each = cost(settings, kLbFrame);
    auto budget = gpu::FluidBudget{each * 5 / 2}; // room for two and a half
    auto works = std::array<gpu_work::Fluid3DWork, 7>{};
    auto times = std::array<double, 7>{};
    for (auto picture = std::uint64_t{1}; picture <= 700; ++picture)
    {
        auto sent = std::uint64_t{};
        for (auto index = 0u; index < works.size(); ++index)
        {
            const auto paced = paceFluid(works[index], settings, kLbFrame, picture, budget);
            if (paced.delta > 0) sent += cost(settings, paced.delta);
            times[index] += paced.delta;
        }
        LIBERAFX_CHECK(sent <= budget.most() && sent > 0);
    }
    const auto [least, most] = std::minmax_element(times.begin(), times.end());
    std::printf("seven fluids with room for two and a half: each was given %.2f to %.2f s of 11.67 s\n", *least, *most);
    LIBERAFX_CHECK(*least > 0.5 * *most && *least > 1);
    // Those that wait go away: who is left plays as before.
    for (auto picture = std::uint64_t{701}; picture < 710; ++picture)
    {
        const auto paced = paceFluid(works[0], settings, kLbFrame, picture, budget);
        LIBERAFX_CHECK(picture < 703 || paced.delta == kLbFrame);
    }
}

// A fluid that is too large for the whole limit: it steps as far as fits, and at least once.
auto alone() -> void
{
    const auto settings = water(64);
    auto plan = gpu::Fluid3DPlan{};
    LIBERAFX_CHECK(gpu::makeFluid3DPlan(settings, plan));
    const auto step = gpu::fluid3DCellCount(settings) * plan.count;
    for (const auto steps : {3u, 0u})
    {
        auto budget = gpu::FluidBudget{step * steps + step / 2};
        auto work = gpu_work::Fluid3DWork{};
        for (auto picture = std::uint64_t{1}; picture < 20; ++picture)
        {
            const auto paced = paceFluid(work, settings, 0.05, picture, budget);
            auto frame = gpu::Fluid3DFrame{};
            LIBERAFX_CHECK(paced.held && gpu::makeFluid3DFrame(settings, paced.delta, frame) && frame.substeps == std::max(steps, 1u) && frame.discardedDelta == 0);
        }
        LIBERAFX_CHECK(work.owed == 0 && work.discarded > 0.5);
    }
}

// A preview that catches up makes one step for a picture while a fluid waits, and goes on as before when no fluid waits any more.
auto preview() -> void
{
    auto clock = host::PreviewClock{};
    clock.setTime(5);
    auto delta = 0.0;
    LIBERAFX_CHECK(clock.next(0, 1, 0, delta) == host::PreviewClock::Order::Step);
    auto& budget = gpu::FluidBudget::shared();
    auto ticket = std::uint64_t{};
    LIBERAFX_CHECK(budget.take(1, budget.most(), ticket) && !budget.take(1, 1, ticket) && ticket != 0);
    LIBERAFX_CHECK(clock.next(0, 1, 0, delta) == host::PreviewClock::Order::Done);
    LIBERAFX_CHECK(clock.next(0, 0, 0, delta) == host::PreviewClock::Order::Step);
    auto asked = 0; // the fluid is gone and never comes back
    while (clock.next(0, 1, 0, delta) == host::PreviewClock::Order::Done && asked < 100) ++asked;
    LIBERAFX_CHECK(asked > 2 && asked < 20);
    LIBERAFX_CHECK(budget.take(2, 1, ticket) && ticket == 0);
}
} // namespace fluid_budget_tests

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    fluid_budget_tests::below();
    fluid_budget_tests::byHand();
    fluid_budget_tests::inTurn();
    fluid_budget_tests::alone();
    fluid_budget_tests::preview();
    std::puts("fluid budget: OK");
    return 0;
}
