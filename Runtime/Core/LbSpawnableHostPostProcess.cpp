#include "LbSpawnableHostInternal.h"
#include "liberafx/LbRenderGraph.h"

#include <algorithm>
#include <array>
#include <cmath>

// #112 Post Process Screens as seen by one drawing camera (docs/design/post-process.md §1.1, §2).
namespace liberafx
{
namespace
{
constexpr auto kMaxScreens = std::size_t{16};

double dot(const double *a, const double *b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
} // namespace

auto SpawnableHost::postProcessEntries(const double hostCameraToWorld[16], double fovY, double aspect,
    post_process::Entry *out, std::size_t capacity, std::size_t &count) const -> Result
{
    count = 0;
    if (!hostCameraToWorld || (capacity && !out) || !std::isfinite(fovY) || fovY <= 0 || fovY >= 3.14159 ||
        !std::isfinite(aspect) || aspect <= 0)
        return Result::InvalidArgument;
    if (!impl_->gameIo) return Result::Ok;
    auto rows = std::array<double, kMaxScreens * 32>{};
    auto screens = std::size_t{};
    auto status = impl_->gameIo->postProcessScreens(rows.data(), kMaxScreens, screens);
    if (status != Result::Ok) return status;
    if (screens > kMaxScreens) return Result::InvalidBinary;
    if (screens > capacity)
    {
        count = screens;
        return capacity == 0 && !out ? Result::Ok : Result::InsufficientWork;
    }

    // The camera in effect space: columns Right, Up, Forward and Position (renderViewFromHost).
    auto view = std::array<double, 16>{};
    status = renderViewFromHost(impl_->coordinateBasis, hostCameraToWorld, view.data());
    if (status != Result::Ok) return status;
    const double right[3]{view[0], view[4], view[8]}, up[3]{view[1], view[5], view[9]},
        forward[3]{view[2], view[6], view[10]};
    const auto &owner = impl_->ownerMatrix;
    const double offset[3]{owner[3] - view[3], owner[7] - view[7], owner[11] - view[11]};
    const auto distance = std::sqrt(dot(offset, offset));
    const auto depth = dot(offset, forward);
    const auto halfHeight = std::tan(fovY * .5);
    const auto onScreen = depth > 1e-6;
    const auto x = onScreen ? dot(offset, right) / (depth * halfHeight * aspect) : 0.0;
    const auto y = onScreen ? dot(offset, up) / (depth * halfHeight) : 0.0;
    const auto inside = onScreen && std::abs(x) <= 1 && std::abs(y) <= 1;

    for (auto index = std::size_t{}; index < screens; ++index)
    {
        const auto *values = rows.data() + index * 32;
        const auto *control = values + 16;
        auto &entry = out[index];
        entry = {};
        for (auto lane = std::size_t{}; lane < post_process::kParameters; ++lane)
            entry.values[lane] = std::isfinite(values[lane]) ? static_cast<float>(values[lane]) : 0.0f;
        auto weight = std::isfinite(control[0]) ? std::clamp(control[0], 0.0, 1.0) : 0.0;
        const auto start = control[1], end = control[2];
        if (std::isfinite(start) && std::isfinite(end) && end > 0)
            weight *= end <= start ? (distance <= end ? 1.0 : 0.0) : std::clamp((end - distance) / (end - start), 0.0, 1.0);
        if (control[3] >= .5 && !inside) weight = 0;
        // The blur centre at the effect: its projection, in screen UV (0, 0 top left).
        if (control[6] >= .5 && onScreen)
        {
            entry.values[post_process::BlurCentreU] = static_cast<float>(.5 + .5 * x);
            entry.values[post_process::BlurCentreV] = static_cast<float>(.5 - .5 * y);
        }
        entry.weight = static_cast<float>(weight);
        entry.priority = std::isfinite(control[4]) ? static_cast<std::int32_t>(std::clamp(control[4], -1e6, 1e6)) : 0;
        entry.mode = control[5] >= .5 ? post_process::Mode::Override : post_process::Mode::Blend;
    }
    count = screens;
    return Result::Ok;
}
} // namespace liberafx
