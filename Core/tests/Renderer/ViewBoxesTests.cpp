// #571 docs/design/culling-in-core.md: the box of every draw against every view. A draw in view is never left out.
#include "liberafx/engine/Renderer/LbViewBoxes.h"
#include "../TestCheck.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <thread>
#include <vector>

using namespace liberafx::views;
using liberafx::Result;
using Vector = std::array<double, 3>;

namespace {

struct Random
{
    std::uint64_t state = 88172645463325252ull;
    auto next() -> double // -1 to 1
    {
        state ^= state << 13; state ^= state >> 7; state ^= state << 17;
        return static_cast<double>(state >> 11) / 4503599627370496.0 - 1.0;
    }
};

auto dot(const Vector& a, const Vector& b) -> double { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
auto cross(const Vector& a, const Vector& b) -> Vector
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
auto unit(const Vector& a) -> Vector { const auto l = std::sqrt(dot(a, a)); return {a[0] / l, a[1] / l, a[2] / l}; }

// A camera, exact in double. slope: of the side planes, or the half size when it is orthographic. far <= 0: none.
struct Camera
{
    Vector place, forward, right, up;
    double slope, nearest, farthest;
    bool orthographic = false;

    auto holds(const Vector& p) const -> bool
    {
        const Vector to{p[0] - place[0], p[1] - place[1], p[2] - place[2]};
        const auto depth = dot(to, forward), side = orthographic ? slope : slope * depth;
        return depth >= nearest && (farthest <= 0 || depth <= farthest) && std::fabs(dot(to, right)) <= side && std::fabs(dot(to, up)) <= side;
    }
    // As an engine gives them: float, relative to origin.
    auto planes(const Vector& origin) const -> std::vector<float>
    {
        auto out = std::vector<float>{};
        const auto add = [&](const Vector& n, const Vector& through)
        {
            const Vector at{through[0] - origin[0], through[1] - origin[1], through[2] - origin[2]};
            for (const auto value : {n[0], n[1], n[2], -dot(n, at)}) out.push_back(static_cast<float>(value));
        };
        const auto along = [&](const Vector& d, double t) { return Vector{place[0] + d[0] * t, place[1] + d[1] * t, place[2] + d[2] * t}; };
        add(forward, along(forward, nearest));
        if (farthest > 0) add({-forward[0], -forward[1], -forward[2]}, along(forward, farthest));
        for (const auto& axis : {right, up})
            for (const auto sign : {-1.0, 1.0})
            {
                const auto lean = orthographic ? 0.0 : slope;
                const Vector n{axis[0] * sign + forward[0] * lean, axis[1] * sign + forward[1] * lean, axis[2] * sign + forward[2] * lean};
                add(n, orthographic ? along(axis, -sign * slope) : place);
            }
        return out;
    }
    auto view(const std::vector<float>& planes, const Vector& origin) const -> View
    {
        auto out = View{planes.data(), static_cast<std::uint32_t>(planes.size() / 4), {}};
        for (auto axis = std::size_t{}; axis < 3; ++axis) out.place[axis] = static_cast<float>(place[axis] - origin[axis]);
        return out;
    }
};

auto camera(Random& random, const Vector& place, bool orthographic, bool far) -> Camera
{
    const auto forward = unit({random.next(), random.next(), random.next()});
    const auto right = unit(cross(forward, std::fabs(forward[2]) < 0.9 ? Vector{0, 0, 1} : Vector{1, 0, 0}));
    return {place, forward, right, cross(right, forward), orthographic ? 20 + 10 * random.next() : 1 + 0.8 * random.next(), 0.1, far ? 300.0 : 0.0,
        orthographic};
}

auto boxAt(const Vector& low, const Vector& high, const Vector& origin) -> DrawBox
{
    auto out = DrawBox{};
    for (auto axis = std::size_t{}; axis < 3; ++axis)
    {
        out.min[axis] = static_cast<float>(low[axis] - origin[axis]);
        out.max[axis] = static_cast<float>(high[axis] - origin[axis]);
    }
    return out;
}

// A point of the box lies in the exact view: the box must be in view. shift: how far the camera and the boxes are from the world's
// origin; from: the origin of the call.
void neverMissing(double shift, bool nearOrigin, double unitsPerMetre)
{
    auto random = Random{};
    auto inside = 0, kept = 0;
    constexpr auto kTries = 200000;
    for (auto index = 0; index < kTries; ++index)
    {
        const Vector place{shift + random.next() * 50 * unitsPerMetre, -shift + random.next() * 50 * unitsPerMetre, random.next() * 50 * unitsPerMetre};
        const auto origin = nearOrigin ? Vector{shift, -shift, 0} : Vector{0, 0, 0};
        auto eye = camera(random, place, index % 3 == 0, index % 2 == 0);
        eye.nearest *= unitsPerMetre; eye.farthest *= unitsPerMetre;
        if (eye.orthographic) eye.slope *= unitsPerMetre;
        const auto planes = eye.planes(origin);
        // Boxes that only just touch: a point on the edge of the view, and a thin or a flat box from there outwards.
        const auto depth = (1 + 100 * (random.next() + 1)) * unitsPerMetre;
        const auto edge = (eye.orthographic ? eye.slope : eye.slope * depth) * (index % 4 == 0 ? random.next() : 1 - 1e-12);
        Vector p{}, low{}, high{};
        for (auto axis = std::size_t{}; axis < 3; ++axis)
        {
            p[axis] = place[axis] + eye.forward[axis] * depth + eye.right[axis] * edge;
            const auto grow = std::fabs(random.next()) * 2 * unitsPerMetre;
            low[axis] = eye.right[axis] >= 0 ? p[axis] : p[axis] - grow;
            high[axis] = eye.right[axis] >= 0 ? p[axis] + grow : p[axis];
        }
        const auto view = eye.view(planes, origin);
        const auto seen = inView(boxAt(low, high, origin), BoxState::Normal, view);
        if (eye.holds(p))
        {
            ++inside;
            LIBERAFX_CHECK(seen);
        }
        // And the other way: a box two metres outside of a plane near the camera goes, when the numbers can tell it.
        kept += seen;
    }
    std::printf("%.0f from the origin, %s: %d of %d touch the view, %d kept\n", shift, nearOrigin ? "relative to a near origin" : "relative to 0", inside,
        kTries, kept);
    LIBERAFX_CHECK(inside > kTries / 4);
}

} // namespace

int main()
{
    // Metres and centimetres; at the origin, at 100 km from it, and at 100 km with the call's origin at 0, where a float steps by 8 mm.
    for (const auto units : {1.0, 100.0})
    {
        neverMissing(0, true, units);
        neverMissing(100000 * units, true, units);
        neverMissing(100000 * units, false, units);
    }

    // What is clearly outside goes: also at 100 km, relative to a near origin, a hand's breadth from the edge.
    for (const auto shift : {0.0, 100000.0})
    {
        const Vector origin{shift, 0, 0};
        const auto eye = Camera{{shift, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 1, 0.1, 100, false};
        const auto planes = eye.planes(origin);
        const auto view = eye.view(planes, origin);
        const auto at = [&](double x, double y, double z) { return boxAt({shift + x - 0.5, y - 0.5, z - 0.5}, {shift + x + 0.5, y + 0.5, z + 0.5}, origin); };
        LIBERAFX_CHECK(inView(at(50, 0, 0), BoxState::Normal, view));
        for (const auto side : {-1.0, 1.0})
        {
            LIBERAFX_CHECK(inView(at(50, side * 50.9, 0), BoxState::Normal, view) && inView(at(50, 0, side * 50.9), BoxState::Normal, view));
            LIBERAFX_CHECK(!inView(at(50, side * 51.1, 0), BoxState::Normal, view) && !inView(at(50, 0, side * 51.1), BoxState::Normal, view));
        }
        LIBERAFX_CHECK(!inView(at(-0.5, 0, 0), BoxState::Normal, view) && inView(at(-0.3, 0, 0), BoxState::Normal, view)); // the near plane
        LIBERAFX_CHECK(!inView(at(100.6, 0, 0), BoxState::Normal, view) && inView(at(100.4, 0, 0), BoxState::Normal, view)); // the far one
        auto open = view;
        open.planes += 8; open.planeCount -= 2; // the side planes alone
        LIBERAFX_CHECK(inView(at(5000, 0, 0), BoxState::Normal, open) && !inView(at(50, 60, 0), BoxState::Normal, open));
        open.planeCount = 0;
        LIBERAFX_CHECK(inView(at(-50, 0, 0), BoxState::Normal, open));

        const auto behind = at(-50, 0, 0);
        LIBERAFX_CHECK(!inView(behind, BoxState::Normal, view));
        LIBERAFX_CHECK(inView(behind, BoxState::Unknown, view) && inView(behind, BoxState::Never, view));
        // Around the view: 5 m before the camera, wherever that is.
        LIBERAFX_CHECK(inView({{4, -1, -1}, {6, 1, 1}}, BoxState::AroundView, view) && !inView({{-6, -1, -1}, {-4, 1, 1}}, BoxState::AroundView, view));
        // In doubt: in view.
        const auto none = std::numeric_limits<float>::quiet_NaN(), endless = std::numeric_limits<float>::infinity();
        auto odd = behind;
        odd.min[0] = none;
        LIBERAFX_CHECK(inView(odd, BoxState::Normal, view));
        LIBERAFX_CHECK(inView({{1, 1, 1}, {-1, -1, -1}}, BoxState::Normal, view));
        LIBERAFX_CHECK(inView({{-endless, -endless, -endless}, {endless, endless, endless}}, BoxState::Normal, view));
        auto broken = planes;
        for (auto& value : broken) value = none;
        auto lost = view;
        lost.planes = broken.data();
        LIBERAFX_CHECK(inView(behind, BoxState::Normal, lost));
    }

    // Lists: 0 looks along +X, 1 along -X, 2 as 0 but draws less.
    const Vector zero{0, 0, 0};
    const auto ahead = Camera{zero, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 1, 0.1, 100, false}, back = Camera{zero, {-1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 1, 0.1, 100, false};
    const auto aheadPlanes = ahead.planes(zero), backPlanes = back.planes(zero);
    const View views[]{ahead.view(aheadPlanes, zero), back.view(backPlanes, zero), ahead.view(aheadPlanes, zero)};
    const auto box = [&](double x, double y) { return boxAt({x - 1, y - 1, -1}, {x + 1, y + 1, 1}, zero); };
    const DrawBox boxes[]{box(-20, 0), box(20, 0), box(0, 50), box(0, 50), box(30, 0), box(-30, 0)};
    const BoxState states[]{BoxState::Normal, BoxState::Normal, BoxState::Normal, BoxState::Unknown, BoxState::Normal, BoxState::Normal};
    std::uint32_t groupOf[3], first[3], count[3], draws[18];
    auto lists = Lists{groupOf, first, count, draws, 18, 0};
    auto request = Request{6, 3, boxes, states, nullptr, views};
    const auto is = [&](std::uint32_t group, std::vector<std::uint32_t> wanted)
    {
        return group < lists.groupCount && std::vector<std::uint32_t>(draws + first[group], draws + first[group] + count[group]) == wanted;
    };
    LIBERAFX_CHECK(select(request, lists) == Result::Ok && lists.groupCount == 1 && is(0, {0, 1, 3, 4, 5})); // what any of them sees, in order
    const std::uint64_t may[]{7, 3, 7, 7, 7, 7};
    request.mayDraw = may;
    LIBERAFX_CHECK(select(request, lists) == Result::Ok && lists.groupCount == 2 && groupOf[0] == 0 && groupOf[1] == 0 && groupOf[2] == 1);
    LIBERAFX_CHECK(is(0, {0, 1, 3, 4, 5}) && is(1, {3, 4}));
    const std::uint64_t nobody[]{0, 0, 0, 0, 0, 0}; // LOD says no, also to a draw that is never culled
    request.mayDraw = nobody;
    LIBERAFX_CHECK(select(request, lists) == Result::Ok && lists.groupCount == 1 && count[0] == 0);
    request.mayDraw = nullptr; request.states = nullptr;
    LIBERAFX_CHECK(select(request, lists) == Result::Ok && is(0, {0, 1, 4, 5}));
    lists.capacity = 3;
    LIBERAFX_CHECK(select(request, lists) == Result::InsufficientWork && lists.groupCount == 0);
    lists.capacity = 18;
    request.viewCount = 0;
    LIBERAFX_CHECK(select(request, lists) == Result::Ok && lists.groupCount == 0);
    request.viewCount = kLbMostViews + 1;
    LIBERAFX_CHECK(select(request, lists) == Result::InvalidArgument);
    request.viewCount = 3; request.boxes = nullptr;
    LIBERAFX_CHECK(select(request, lists) == Result::InvalidArgument);
    request.drawCount = 0;
    LIBERAFX_CHECK(select(request, lists) == Result::Ok && lists.groupCount == 1 && count[0] == 0);
    {
        // 64 views, each drawing its own.
        auto all = std::vector<View>(kLbMostViews, View{});
        auto own = std::vector<std::uint64_t>(kLbMostViews);
        auto many = std::vector<DrawBox>(kLbMostViews, box(0, 0));
        for (auto view = 0u; view < kLbMostViews; ++view) own[view] = std::uint64_t{1} << view;
        auto numbers = std::vector<std::uint32_t>(kLbMostViews * 4);
        auto wide = Lists{numbers.data(), numbers.data() + 64, numbers.data() + 128, numbers.data() + 192, 64, 0};
        LIBERAFX_CHECK(select({64, 64, many.data(), nullptr, own.data(), all.data()}, wide) == Result::Ok && wide.groupCount == 64);
        for (auto view = 0u; view < kLbMostViews; ++view)
            LIBERAFX_CHECK(wide.groupOfView[view] == view && wide.count[view] == 1 && wide.draws[wide.first[view]] == view);
    }

    // The same lists from several threads at once, against each box on its own; and the time (for the reader: a busy machine only makes it longer).
    auto random = Random{};
    for (const auto number : {500u, 5000u, 50000u})
    {
        auto some = std::vector<DrawBox>(number);
        for (auto& item : some) item = boxAt({random.next() * 200, random.next() * 200, random.next() * 200}, {201, 201, 201}, zero);
        for (auto& item : some) for (auto axis = 0; axis < 3; ++axis) item.max[axis] = item.min[axis] + 4;
        const auto play = [&](std::vector<std::uint32_t>& out) -> double
        {
            out.assign(6 + number * 2, 0);
            auto best = 1e9;
            for (auto turn = 0; turn < 20; ++turn)
            {
                auto to = Lists{out.data(), out.data() + 2, out.data() + 4, out.data() + 6, number * 2, 0};
                const auto begin = std::chrono::steady_clock::now();
                LIBERAFX_CHECK(select({number, 2, some.data(), nullptr, nullptr, views}, to) == Result::Ok);
                best = std::min(best, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin).count());
            }
            return best;
        };
        std::vector<std::uint32_t> alone, beside[3];
        const auto time = play(alone);
        auto threads = std::vector<std::thread>{};
        for (auto& out : beside) threads.emplace_back([&] { play(out); });
        for (auto& thread : threads) thread.join();
        for (const auto& out : beside) LIBERAFX_CHECK(out == alone);
        auto wanted = std::vector<std::uint32_t>{};
        for (auto draw = 0u; draw < number; ++draw)
            if (inView(some[draw], BoxState::Normal, views[0]) || inView(some[draw], BoxState::Normal, views[1])) wanted.push_back(draw);
        LIBERAFX_CHECK(alone[4] == wanted.size() && std::equal(wanted.begin(), wanted.end(), alone.begin() + 6));
        std::printf("%u boxes, 2 views: %.1f microseconds, %zu in view\n", number, time, wanted.size());
    }
    return 0;
}
