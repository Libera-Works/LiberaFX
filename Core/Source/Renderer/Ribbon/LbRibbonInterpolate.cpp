#include "LbRibbonInterpolate.h"
#include <cmath>

namespace ribbon_interpolate_detail {

// Two points nearer than this are one place, as in the strip generator (LbRibbonDraw.cpp).
constexpr auto kLbSamePlace = 1e-6;

auto sameEnds(const LiberaRibbonPoint& a, const LiberaRibbonPoint& b) noexcept -> bool
{
    const auto x = static_cast<double>(a.x) - b.x, y = static_cast<double>(a.y) - b.y, z = static_cast<double>(a.z) - b.z;
    return !(std::sqrt(x * x + y * y + z * z) > kLbSamePlace);
}

auto mixEnds(float a, float b, double t) noexcept -> float
{
    return static_cast<float>(a + (static_cast<double>(b) - a) * t);
}

auto catmullRom(double a, double b, double c, double d, double t) noexcept -> double
{
    const auto t2 = t * t, t3 = t2 * t;
    return 0.5 * (2 * b + (-a + c) * t + (2 * a - 5 * b + 4 * c - d) * t2 + (-a + 3 * b - 3 * c + d) * t3);
}

auto bSpline(double a, double b, double c, double d, double t) noexcept -> double
{
    const auto u = 1 - t, t2 = t * t, t3 = t2 * t;
    return (a * u * u * u + b * (3 * t3 - 6 * t2 + 4) + c * (-3 * t3 + 3 * t2 + 3 * t + 1) + d * t3) / 6;
}

// The four points a link's curve looks at.
struct Link final {
    const LiberaRibbonPoint* p0;
    const LiberaRibbonPoint* p1;
    const LiberaRibbonPoint* p2;
    const LiberaRibbonPoint* p3;
    bool first = false, last = false; // no point before p1, none after p2: an open strip's ends
};

auto along(const Link& link, std::uint32_t curve, float LiberaRibbonPoint::*axis, double t) noexcept -> float
{
    const double b = link.p1->*axis, c = link.p2->*axis;
    if (curve == LIBERA_RIBBON_CURVE_LINEAR) return static_cast<float>(b + (c - b) * t);
    if (curve == LIBERA_RIBBON_CURVE_CATMULL_ROM)
        return static_cast<float>(catmullRom(link.p0->*axis, b, c, link.p3->*axis, t));
    // The mirrored end puts the curve exactly on the end point.
    return static_cast<float>(bSpline(link.first ? 2 * b - c : link.p0->*axis, b, c,
        link.last ? 2 * c - b : link.p3->*axis, t));
}

} // namespace ribbon_interpolate_detail

auto liberafx::ribbon_interpolate::canClose(const std::vector<LiberaRibbonStripPoint>& input) noexcept -> bool
{
    using namespace ribbon_interpolate_detail;
    auto places = std::size_t{};
    auto last = std::size_t{};
    for (auto index = std::size_t{}; index < input.size(); ++index)
    {
        if (index != 0 && sameEnds(input[last], input[index])) continue;
        last = index;
        ++places;
    }
    if (places >= 2 && sameEnds(input[last], input[0])) --places;
    return places >= 3;
}

auto liberafx::ribbon_interpolate::interpolate(const std::vector<LiberaRibbonStripPoint>& input, std::uint32_t curve,
    std::uint32_t pieces, bool ring) -> std::vector<LiberaRibbonStripPoint>
{
    using namespace ribbon_interpolate_detail;
    const auto n = input.size();
    // A last point on the first one is the ring's seam.
    const auto seam = ring && n > 3 && sameEnds(input.back(), input.front());
    const auto around = seam ? n - 1 : n;
    const auto links = ring ? around : n - 1;
    const auto linkAt = [&](std::size_t index) {
        if (ring)
            return Link{&input[(index + around - 1) % around], &input[index], &input[(index + 1) % around],
                &input[(index + 2) % around]};
        return Link{&input[index ? index - 1 : 0], &input[index], &input[index + 1],
            &input[index + 2 < n ? index + 2 : index + 1], index == 0, index + 2 == n};
    };
    auto points = std::vector<LiberaRibbonStripPoint>{};
    points.reserve(links * pieces + 1);
    for (auto index = std::size_t{}; index < links; ++index)
    {
        const auto link = linkAt(index);
        const auto &from = input[index], &to = input[(index + 1) % around];
        // Catmull-Rom would make a small loop between two points at one place (#301): all its points stay there.
        const auto still = curve == LIBERA_RIBBON_CURVE_CATMULL_ROM && sameEnds(from, to);
        for (auto step = 0u; step < pieces; ++step)
        {
            const auto t = static_cast<double>(step) / pieces;
            // The curves that go through the points, and an open strip's first point, have the point's own bits there.
            const auto exact = still || (step == 0 && (curve != LIBERA_RIBBON_CURVE_B_SPLINE || link.first));
            const auto place = [&](float LiberaRibbonPoint::*axis) { return exact ? from.*axis : along(link, curve, axis, t); };
            points.push_back({LiberaRibbonPoint{place(&LiberaRibbonPoint::x), place(&LiberaRibbonPoint::y),
                place(&LiberaRibbonPoint::z), mixEnds(from.width, to.width, t), mixEnds(from.r, to.r, t), mixEnds(from.g, to.g, t),
                mixEnds(from.b, to.b, t), mixEnds(from.a, to.a, t)},
                {from.source.a, to.source.a, static_cast<float>(t)}}); // the rule's points have a == b
        }
    }
    if (!ring || seam)
    {
        points.push_back(input.back());
        if (seam) // on the curve's own first point, which a B-spline moves
        {
            points.back().x = points.front().x;
            points.back().y = points.front().y;
            points.back().z = points.front().z;
        }
    }
    return points;
}
