#include "liberafx/engine/Gpu/LbFluidBudget.h"

#include <algorithm>
#include <cmath>
#include <new>

namespace liberafx::gpu {

auto FluidBudget::shared() noexcept -> FluidBudget&
{
    static auto budget = FluidBudget{};
    return budget;
}

auto FluidBudget::take(std::uint64_t picture, std::uint64_t cost, std::uint64_t& ticket) noexcept -> bool
{
    const auto guard = std::lock_guard<std::mutex>(lock_);
    asked_ = 0;
    if (picture != picture_)
    {
        picture_ = picture;
        used_ = 0;
        waiters_.erase(std::remove_if(waiters_.begin(), waiters_.end(), [](const Waiter& each) { return !each.came; }), waiters_.end());
        for (auto& each : waiters_) each.came = false;
    }
    // What those before it in the line still need is not free.
    auto own = waiters_.begin();
    auto room = most_ - std::min(used_, most_);
    for (; own != waiters_.end() && own->ticket != ticket; ++own) room -= std::min(room, own->cost);
    const auto waited = own != waiters_.end();
    if (std::min(cost, most_) <= room)
    {
        used_ += std::min(cost, most_);
        if (waited) waiters_.erase(own);
        ticket = 0;
        return true;
    }
    if (waited)
    {
        own->cost = cost;
        own->came = true;
        return false;
    }
    try { waiters_.push_back({tickets_ + 1, cost, true}); }
    catch (const std::bad_alloc&) { return true; } // without a place in the line it might never run
    ticket = ++tickets_;
    return false;
}

auto FluidBudget::waits() noexcept -> bool
{
    const auto guard = std::lock_guard<std::mutex>(lock_);
    if (!waiters_.empty() && ++asked_ > kLbForgotten) waiters_.clear();
    return !waiters_.empty();
}

void FluidBudget::finished() noexcept
{
    const auto guard = std::lock_guard<std::mutex>(lock_);
    used_ = 0;
}

} // namespace liberafx::gpu

namespace liberafx::gpu_work {

namespace fluid_budget_detail {

// each: the cost of one step. stable: the step that a fluid takes when it has room.
template <typename Work>
auto pace(Work& work, double delta, std::uint64_t picture, gpu::FluidBudget& budget, std::uint32_t substeps, std::uint64_t each, double stable) noexcept
    -> FluidPace
{
    auto out = FluidPace{delta + work.owed, false};
    const auto most = std::max<std::uint64_t>(budget.most() / std::max<std::uint64_t>(each, 1), 1);
    if (substeps > most) // more than a picture has for all fluids together: the time is lost, as that of a frame that is too long
    {
        const auto fits = stable * static_cast<double>(most);
        work.discarded += out.delta - fits;
        out = {fits, true};
    }
    if (budget.take(picture, std::min<std::uint64_t>(substeps, most) * each, work.ticket))
    {
        work.owed = 0;
        return out;
    }
    work.owed = out.delta;
    return {0, true};
}

} // namespace fluid_budget_detail

// A Flow Map (model 4) stands still: it is made once for each of its readers.
auto paceFluid(Fluid2DWork& work, const gpu::Fluid2DSettings& settings, double delta, std::uint64_t picture, gpu::FluidBudget& budget) noexcept -> FluidPace
{
    auto frame = gpu::Fluid2DFrame{};
    auto plan = gpu::Fluid2DPlan{};
    if (!(delta > 0) || picture == 0 || settings.model == 4 || !gpu::makeFluid2DFrame(settings, delta + work.owed, frame) || !gpu::makeFluid2DPlan(settings, plan)) return {delta, false};
    return fluid_budget_detail::pace(work, delta, picture, budget, frame.substeps, std::uint64_t{settings.width} * settings.height * plan.count,
        gpu::maximumStableFluid2DStep(settings));
}

auto paceFluid(Fluid3DWork& work, const gpu::Fluid3DSettings& settings, double delta, std::uint64_t picture, gpu::FluidBudget& budget) noexcept -> FluidPace
{
    auto frame = gpu::Fluid3DFrame{};
    auto plan = gpu::Fluid3DPlan{};
    if (!(delta > 0) || picture == 0 || settings.still != 0 || !gpu::makeFluid3DFrame(settings, delta + work.owed, frame) || !gpu::makeFluid3DPlan(settings, plan)) return {delta, false};
    return fluid_budget_detail::pace(work, delta, picture, budget, frame.substeps, gpu::fluid3DCellCount(settings) * plan.count,
        gpu::maximumStableFluid3DStep(settings));
}

} // namespace liberafx::gpu_work
