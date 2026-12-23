#include "LbLineVelocity.h"

#include <algorithm>
#include <cmath>

namespace liberafx::topology
{
namespace line_velocity_detail
{
auto length(const float v[3]) noexcept -> double
{
    return std::sqrt(static_cast<double>(v[0]) * v[0] + static_cast<double>(v[1]) * v[1] + static_cast<double>(v[2]) * v[2]);
}

auto finite(const float v[3]) noexcept -> bool { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
} // namespace line_velocity_detail
using namespace line_velocity_detail;

void LineVelocity::reset() noexcept
{
    before_.clear();
    now_.clear();
    values_.clear();
    born_.clear();
    bornAt_.clear();
    time_ = 0;
    started_ = false;
}

void LineVelocity::update(double time, const CpuParticleSnapshot *points, std::size_t count)
{
    if (started_ && time < time_) reset();
    before_.swap(now_);
    now_.resize(count);
    values_.assign(count * kStride, 0.0f);
    born_.clear();
    bornAt_.clear();
    for (std::size_t index = 0; index < count; ++index)
    {
        auto &point = now_[index];
        point = {};
        point.id = points[index].id;
        std::copy_n(points[index].position, 3, point.position);
        point.index = static_cast<std::uint32_t>(index);
    }
    const auto byId = [](const Point &a, const Point &b) { return a.id < b.id; };
    if (!std::is_sorted(now_.begin(), now_.end(), byId)) std::sort(now_.begin(), now_.end(), byId);
    const auto dt = started_ ? time - time_ : 0.0;
    auto old = before_.begin();
    for (auto &point : now_)
    {
        while (old != before_.end() && old->id < point.id) ++old;
        if (old == before_.end() || old->id != point.id)
        {
            born_.push_back(point.index);
            bornAt_.push_back(static_cast<std::uint32_t>(&point - now_.data()));
            continue;
        }
        std::copy_n(old->velocity, 3, point.velocity);
        point.speed = old->speed;
        if (dt > 0)
        {
            float measured[3];
            for (auto axis = 0; axis < 3; ++axis)
                measured[axis] = static_cast<float>((static_cast<double>(point.position[axis]) - old->position[axis]) / dt);
            if (finite(measured))
            {
                // A jump keeps the velocity from before it. The next step is compared with the jump, so it counts again; a
                // point that starts from rest is therefore one step late.
                const auto speed = length(measured);
                if (old->speed < 0 || speed <= kJump * old->speed) std::copy_n(measured, 3, point.velocity);
                point.speed = static_cast<float>(std::min(speed, 1e30));
            }
        }
        std::copy_n(point.velocity, 3, values_.begin() + static_cast<std::ptrdiff_t>(std::size_t{point.index} * kStride));
    }
    time_ = time;
    started_ = true;
}

void LineVelocity::setBorn(std::size_t place, const double velocity[3]) noexcept
{
    const float given[3] = {static_cast<float>(velocity[0]), static_cast<float>(velocity[1]), static_cast<float>(velocity[2])};
    // 0: a particle that is moved by its Position says nothing about its speed.
    if (!finite(given) || !(length(given) > 0)) return;
    auto &point = now_[bornAt_[place]];
    std::copy_n(given, 3, point.velocity);
    point.speed = static_cast<float>(std::min(length(given), 1e30));
    std::copy_n(given, 3, values_.begin() + static_cast<std::ptrdiff_t>(std::size_t{point.index} * kStride));
}
} // namespace liberafx::topology
