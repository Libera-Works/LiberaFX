#include "liberafx/engine/Renderer/LbRadialBlur.h"
#include "../Math/LbDeterministicMath.h"

#include <algorithm>
#include <cmath>

// #556 The places of the radial blur (docs/design/post-process.md §10.4).
namespace liberafx::post_process
{
namespace radial_blur_detail
{
constexpr double kLbNearestFade = 0.5; // metres: a camera that flies through a centre does not see it jump
constexpr double kLbLargest = 1e6;     // of a place on the screen: far outside, and still a number for a shader

double dot(const std::array<double, 3>& a, const std::array<double, 3>& b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
double smooth(double part) noexcept
{
    const auto t = std::clamp(part, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}
float number(float value, float low, float high, float without) noexcept { return std::isfinite(value) ? std::clamp(value, low, high) : without; }

// Each value within its range of Modules.json.
std::array<double, kLbPointValues> ranged(const std::array<double, kLbPointValues>& values) noexcept
{
    auto result = values;
    for (auto index = std::size_t{}; index < kLbPointValues; ++index)
    {
        const auto& item = kLbPointPropertyTable[index];
        result[index] = std::isfinite(values[index]) ? std::clamp(values[index], static_cast<double>(item.low), static_cast<double>(item.high))
            : static_cast<double>(item.without);
    }
    return result;
}
} // namespace radial_blur_detail
using namespace radial_blur_detail;

RadialBlurSource::RadialBlurSource() noexcept
{
    for (auto index = std::size_t{}; index < kLbPointValues; ++index) values[index] = kLbPointPropertyTable[index].without;
}

bool seeRadialBlur(const RadialBlurSource& source, const RadialBlurCamera& camera, double weight, std::int32_t priority, Mode mode,
    RadialBlurPoint& out) noexcept
{
    const auto values = ranged(source.values);
    const auto of = [&](PointValue value) { return values[static_cast<std::size_t>(value)]; };
    const auto replaces = mode == Mode::Override && weight > 0;
    auto strength = std::isfinite(source.strength) && std::isfinite(weight) ? std::clamp(source.strength, 0.0, 1.0) * std::clamp(weight, 0.0, 1.0) : 0.0;
    out = {};
    out.priority = priority;
    out.mode = mode;
    out.length = static_cast<float>(of(PointValue::Length));
    out.falloff = static_cast<float>(of(PointValue::Falloff));
    out.inner = static_cast<float>(of(PointValue::InnerRadius));
    out.softness = static_cast<float>(of(PointValue::Softness));
    out.spin = static_cast<float>(of(PointValue::Spin) * 3.14159265358979323846 / 180);
    out.opacity = static_cast<float>(of(PointValue::Opacity));
    if (of(PointValue::AtScreenCenter) < .5)
    {
        const auto& m = camera.matrix;
        const auto& projection = camera.projection;
        const auto offset = std::array<double, 3>{source.place[0] - m[3], source.place[1] - m[7], source.place[2] - m[11]};
        const auto depth = dot(offset, {m[2], m[6], m[10]});
        if (!(depth > 1e-6)) return replaces; // behind the camera, or no number
        const auto reach = of(PointValue::Reach);
        const auto near = std::max(kLbNearestFade, reach / 4);
        const auto orthographic = projection[0] == 1;
        const auto slope = orthographic ? projection[1] * .5 : liberafx::math::deterministic::tan(projection[1] * .5);
        const auto half = orthographic ? slope : depth * slope; // of the view, at the place's depth
        if (!(half > 0) || !(projection[2] > 0)) return replaces;
        const auto x = dot(offset, {m[0], m[4], m[8]}) / half, y = dot(offset, {m[1], m[5], m[9]}) / half; // in half heights
        if (orthographic) strength *= smooth(depth / near);
        else
        {
            const auto corner = 1 / std::sqrt(1 + slope * slope * (1 + projection[2] * projection[2]));
            strength *= smooth(depth / std::sqrt(dot(offset, offset) + near * near) / corner);
        }
        out.u = static_cast<float>(std::clamp(.5 + .5 * x / projection[2], -kLbLargest, kLbLargest));
        out.v = static_cast<float>(std::clamp(.5 - .5 * y, -kLbLargest, kLbLargest));
        if (reach > 0)
        {
            const auto heights = reach / (2 * half);
            const auto besideX = std::max(std::abs(x) - projection[2], 0.0) * .5, besideY = std::max(std::abs(y) - 1, 0.0) * .5;
            if (besideX * besideX + besideY * besideY >= heights * heights) strength = 0;
            out.reach = static_cast<float>(std::min(heights, kLbLargest));
            if (of(PointValue::DepthTest) >= .5) out.depth = static_cast<float>(std::max(depth - of(PointValue::DepthMargin), 0.0));
        }
    }
    out.strength = static_cast<float>(strength);
    return out.strength > 0 || replaces;
}

RadialBlurSummary mergeRadialBlur(std::vector<RadialBlurPoint>& points, float weight) noexcept
{
    auto replaces = false;
    auto floor = std::int32_t{};
    for (const auto& point : points)
        if (point.mode == Mode::Override)
        {
            floor = replaces ? std::max(floor, point.priority) : point.priority;
            replaces = true;
        }
    const auto controller = number(weight, 0, 1, 0);
    auto kept = std::size_t{};
    auto total = 0.0f;
    auto all = RadialBlurSummary{0, 0, 0, 0};
    for (const auto& item : points)
    {
        auto point = item;
        if (replaces && point.priority < floor) continue;
        point.strength = number(point.strength, 0, 1, 0) * controller;
        if (!(point.strength > 0) || !std::isfinite(point.u) || !std::isfinite(point.v)) continue;
        point.reach = number(point.reach, 0, static_cast<float>(kLbLargest), 0);
        point.length = number(point.length, -1, 1, 0);
        point.falloff = number(point.falloff, .25f, 8, 1);
        point.inner = number(point.inner, 0, 1, 0);
        point.softness = number(point.softness, .05f, 1, .5f);
        point.spin = number(point.spin, -.7853982f, .7853982f, 0);
        point.opacity = number(point.opacity, 0, 1, 1);
        point.depth = std::isfinite(point.depth) ? std::max(point.depth, 0.0f) : 0;
        total += point.strength;
        all.opacity += point.strength * point.opacity;
        all.strength = std::max(all.strength, point.strength);
        all.u += point.strength * point.u;
        all.v += point.strength * point.v;
        points[kept++] = point;
    }
    points.resize(kept);
    if (!(total > 0)) return {};
    return {all.opacity / total, all.strength, all.u / total, all.v / total};
}

RadialBlurRow radialBlurRow(const RadialBlurPoint& point) noexcept
{
    const auto turn = static_cast<double>(point.spin) * point.strength;
    return {point.u, point.v, point.reach, point.strength, point.length, point.falloff, point.inner, point.softness, point.depth,
        static_cast<float>(liberafx::math::deterministic::sin(turn)), static_cast<float>(1 - liberafx::math::deterministic::cos(turn)), 0};
}
} // namespace liberafx::post_process
