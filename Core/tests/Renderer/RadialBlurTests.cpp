// #556 (docs/design/post-process.md §10): where a camera sees the places of the radial blur, their merge, and the shader's numbers as C++:
// the buffer changes smoothly wherever two blasts meet.
#include "../TestCheck.h"
#include "../../Source/Gpu/LbLslCpp.h"
#include "liberafx/engine/Renderer/LbRadialBlur.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <vector>

namespace liberafx::gpu_reference
{
#define LIBERA_DECLARATIONS
#define LIBERA_LOOP
#include "RadialBlurMath.lsl.inl"
#undef LIBERA_DECLARATIONS
#undef LIBERA_LOOP
} // namespace liberafx::gpu_reference

namespace radial_blur_tests
{
namespace pp = liberafx::post_process;
namespace gpu = liberafx::gpu_reference;
using pp::PointValue;
using Points = std::vector<pp::RadialBlurPoint>;
constexpr auto kLbAspect = 16.0f / 9;

bool near(double a, double b, double allowed = 1e-5) { return std::abs(a - b) < allowed; }

// A camera at the origin that looks along +Z with 90 degrees, so half the view's height at 1 m is 1 m.
pp::RadialBlurCamera camera(bool orthographic = false)
{
    auto result = pp::RadialBlurCamera{};
    result.matrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    result.projection = {orthographic ? 1.0 : 0.0, orthographic ? 4.0 : 1.5707963267948966, 2, .1};
    return result;
}
pp::RadialBlurSource source(double x, double y, double z, double reach = 0)
{
    auto result = pp::RadialBlurSource{};
    result.place = {x, y, z};
    result.strength = 1;
    result.values[static_cast<std::size_t>(PointValue::Reach)] = reach;
    return result;
}
float strengthAt(const pp::RadialBlurSource& item, const pp::RadialBlurCamera& view)
{
    auto point = pp::RadialBlurPoint{};
    return pp::seeRadialBlur(item, view, 1, 0, pp::Mode::Blend, point) ? point.strength : 0;
}

void places()
{
    auto point = pp::RadialBlurPoint{};
    // Without any of the new values it is the blur of #526: the whole screen, a quarter of the way, no depth.
    LIBERAFX_CHECK(pp::seeRadialBlur(source(5, 2.5, 10), camera(), .5, 3, pp::Mode::Blend, point));
    LIBERAFX_CHECK(near(point.u, .625) && near(point.v, .375) && near(point.strength, .5) && point.priority == 3);
    LIBERAFX_CHECK(point.reach == 0 && point.length == .25f && point.falloff == 1 && point.inner == 0 && point.spin == 0 && point.opacity == 1 && point.depth == 0);
    // The reach is metres: half as large at twice the distance. The depth is that of the blast.
    LIBERAFX_CHECK(pp::seeRadialBlur(source(0, 0, 10, 4), camera(), 1, 0, pp::Mode::Blend, point) && near(point.reach, .2) && near(point.depth, 10));
    LIBERAFX_CHECK(pp::seeRadialBlur(source(0, 0, 20, 4), camera(), 1, 0, pp::Mode::Blend, point) && near(point.reach, .1));
    // An orthographic view is 4 m high at every depth.
    LIBERAFX_CHECK(pp::seeRadialBlur(source(0, 1, 20, 4), camera(true), 1, 0, pp::Mode::Blend, point) && near(point.reach, 1) && near(point.v, .25));
    // Beside the view it stays at its true place, until its reach no longer touches the view.
    LIBERAFX_CHECK(pp::seeRadialBlur(source(24, 0, 10, 8), camera(), 1, 0, pp::Mode::Blend, point) && near(point.u, 1.1));
    LIBERAFX_CHECK(!pp::seeRadialBlur(source(24, 0, 10, 3.9), camera(), 1, 0, pp::Mode::Blend, point));
    // In the middle of the screen, wherever the camera looks.
    auto fixed = source(0, 0, -5, 4);
    fixed.values[static_cast<std::size_t>(PointValue::AtScreenCenter)] = 1;
    LIBERAFX_CHECK(pp::seeRadialBlur(fixed, camera(), 1, 0, pp::Mode::Blend, point) && point.u == .5f && point.reach == 0 && point.depth == 0 && point.strength == 1);
    auto untested = source(0, 0, 10, 4);
    // Metres in front of the centre that the blur still reaches: the edge comes nearer, and past the camera nothing is tested.
    auto debris = untested;
    debris.values[static_cast<std::size_t>(PointValue::DepthMargin)] = 2;
    LIBERAFX_CHECK(pp::seeRadialBlur(debris, camera(), 1, 0, pp::Mode::Blend, point) && near(point.depth, 8) && near(point.reach, .2));
    debris.values[static_cast<std::size_t>(PointValue::DepthMargin)] = 50;
    LIBERAFX_CHECK(pp::seeRadialBlur(debris, camera(), 1, 0, pp::Mode::Blend, point) && point.depth == 0);
    untested.values[static_cast<std::size_t>(PointValue::DepthTest)] = 0;
    LIBERAFX_CHECK(pp::seeRadialBlur(untested, camera(), 1, 0, pp::Mode::Blend, point) && point.depth == 0);
    // Junk and values out of their range.
    auto junk = source(0, 0, 10);
    junk.values = {NAN, 99, INFINITY, 900, -1, 0, NAN, 1, 0};
    LIBERAFX_CHECK(pp::seeRadialBlur(junk, camera(), 1, 0, pp::Mode::Blend, point) && point.reach == 0 && point.falloff == 8 && point.length == .25f &&
        near(point.spin, .7853982) && point.inner == 0 && point.softness == .05f && point.opacity == 1);
    LIBERAFX_CHECK(!pp::seeRadialBlur(source(NAN, 0, 10), camera(), 1, 0, pp::Mode::Blend, point));
}

// A turn of the camera and a flight through the blast: from full strength in view to nothing behind, without a jump.
void behind()
{
    LIBERAFX_CHECK(strengthAt(source(0, 0, 10), camera()) == 1 && strengthAt(source(0, 0, -10), camera()) == 0 && strengthAt(source(10, 0, 0), camera()) == 0);
    for (const auto orthographic : {false, true})
        for (const auto reach : {0.0, 6.0})
        {
            auto turned = 0.0f, flown = 0.0f, last = strengthAt(source(0, 0, 4, reach), camera(orthographic)), first = last;
            for (auto step = 1; step <= 3600; ++step)
            {
                const auto angle = step * 3.14159265358979 / 3600;
                const auto now = strengthAt(source(4 * std::sin(angle), 0, 4 * std::cos(angle), 0), camera(orthographic));
                turned = std::max(turned, std::abs(now - last));
                last = now;
            }
            LIBERAFX_CHECK(last == 0 && first > .9f);
            last = strengthAt(source(0, 0, 2, reach), camera(orthographic));
            for (auto step = 1; step <= 4000; ++step)
            {
                const auto now = strengthAt(source(0, 0, 2 - step * .001, reach), camera(orthographic));
                flown = std::max(flown, std::abs(now - last));
                last = now;
            }
            LIBERAFX_CHECK(turned < .02f && flown < .01f);
        }
}

void merge()
{
    const auto give = [](float strength, std::int32_t priority = 0, pp::Mode mode = pp::Mode::Blend, float opacity = 1) {
        auto point = pp::RadialBlurPoint{};
        point.strength = strength;
        point.priority = priority;
        point.mode = mode;
        point.opacity = opacity;
        return point;
    };
    auto list = Points{};
    LIBERAFX_CHECK(pp::mergeRadialBlur(list, 1).opacity == 0 && list.empty());
    list = {give(.5f, 0, pp::Mode::Blend, .2f), give(0), give(1), give(NAN)};
    LIBERAFX_CHECK(near(pp::mergeRadialBlur(list, .5f).opacity, 1.1 / 1.5) && list.size() == 2 && list[0].strength == .25f && list[1].strength == .5f);
    list = {give(.5f), give(.25f)};
    list[0].u = .2f;
    list[1].u = .8f;
    const auto both = pp::mergeRadialBlur(list, 1);
    LIBERAFX_CHECK(both.strength == .5f && near(both.u, .4) && near(both.v, .5));
    // An Override takes away what is below it, also when it has no strength itself.
    list = {give(.5f), give(.4f, 5, pp::Mode::Override), give(.3f, 5), give(.2f, 9)};
    pp::mergeRadialBlur(list, 1);
    LIBERAFX_CHECK(list.size() == 3 && list[0].strength == .4f);
    list = {give(.5f), give(0, 1, pp::Mode::Override)};
    LIBERAFX_CHECK(pp::mergeRadialBlur(list, 1).opacity == 0 && list.empty());
    auto point = pp::RadialBlurPoint{};
    auto off = source(0, 0, 10);
    off.strength = 0;
    LIBERAFX_CHECK(!pp::seeRadialBlur(off, camera(), 1, 0, pp::Mode::Blend, point) && pp::seeRadialBlur(off, camera(), 1, 0, pp::Mode::Override, point) &&
        !pp::seeRadialBlur(off, camera(), 0, 0, pp::Mode::Override, point));
    // No limit.
    list.assign(3000, give(.5f));
    LIBERAFX_CHECK(near(pp::mergeRadialBlur(list, 1).opacity, 1) && list.size() == 3000);
    list = {give(1)};
    LIBERAFX_CHECK(pp::mergeRadialBlur(list, 0).strength == 0 && list.empty());
}

gpu::float4 write(const pp::RadialBlurPoint& p, gpu::float2 uv, float seen = 1)
{
    const auto r = pp::radialBlurRow(p);
    return gpu::LiberaRadialBlurPlace(uv, {r[0], r[1], r[2], r[3]}, {r[4], r[5], r[6], r[7]}, {r[8], r[9], r[10]}, kLbAspect, seen);
}

struct Vector { float x = 0, y = 0; }; // in heights of the view
using Mix = std::function<Vector(const Points&, gpu::float2)>;
Vector shader(const Points& points, gpu::float2 uv)
{
    auto sum = gpu::float4{};
    for (const auto& point : points) sum += write(point, uv);
    const auto read = gpu::LiberaRadialBlurRead(sum);
    return {read.x * kLbAspect, read.y};
}
// Two ways that were tried and refused; they show that the limit below catches what the eye sees.
Vector longest(const Points& points, gpu::float2 uv)
{
    auto best = Vector{};
    for (const auto& point : points)
    {
        const auto one = shader({point}, uv);
        if (std::hypot(one.x, one.y) > std::hypot(best.x, best.y)) best = one;
    }
    return best;
}
Vector nearestOnScreen(const Points& points, gpu::float2 uv) // tears streaks where a small blast ends in a large one
{
    auto x = 0.0f, y = 0.0f, total = 0.0f;
    for (const auto& point : points)
    {
        const auto r = std::hypot((point.u - uv.x) * kLbAspect, point.v - uv.y);
        const auto w = point.strength * gpu::LiberaRadialBlurFall(r, point.reach, point.falloff, point.inner, point.softness) * 9e-4f / (r * r + 9e-4f);
        const auto one = shader({point}, uv);
        x += one.x * w;
        y += one.y * w;
        total += w;
    }
    return total > 0 ? Vector{x / total, y / total} : Vector{};
}

// The largest change of the vector from one pixel to its neighbour.
float step(const Points& points, const Mix& mix, int lines)
{
    const auto columns = lines * 16 / 9;
    auto above = std::vector<Vector>(static_cast<std::size_t>(columns));
    auto largest = 0.0f;
    for (auto y = 0; y < lines; ++y)
    {
        auto left = Vector{};
        for (auto x = 0; x < columns; ++x)
        {
            const auto now = mix(points, {(x + .5f) / columns, (y + .5f) / lines});
            auto& up = above[static_cast<std::size_t>(x)];
            if (x) largest = std::max(largest, std::hypot(now.x - left.x, now.y - left.y));
            if (y) largest = std::max(largest, std::hypot(now.x - up.x, now.y - up.y));
            left = up = now;
        }
    }
    return largest;
}

pp::RadialBlurPoint at(float u, float v, float reach, float strength, float length = .5f)
{
    auto point = pp::RadialBlurPoint{};
    point.u = u;
    point.v = v;
    point.reach = reach;
    point.strength = strength;
    point.length = length;
    return point;
}

// Where places overlap, the vector may change by a limited amount for each height of the view: kLbSteepest. A blur that tears a streak
// or shows the round edge of a blast is steeper, whatever the number of pixels.
void smooth()
{
    constexpr auto kLbSteepest = 5.0f;
    const struct { const char* name; Points points; bool longestJumps, screenTears; } scenes[] = {
        {"a small one in a large one", {at(.4f, .5f, 1.2f, 1), at(.6f, .55f, .25f, 1)}, false, true},
        {"a small one near the middle of a large one", {at(.4f, .5f, 1.2f, 1), at(.5f, .55f, .3f, 1, .9f)}, true, false},
        {"side by side", {at(.3f, .5f, 0, 1, .25f), at(.7f, .5f, 0, 1, .25f)}, true, false},
        {"near and far", {at(.35f, .5f, .8f, 1), at(.55f, .4f, .15f, 1)}, false, true},
        {"at the edge of a reach", {at(.3f, .5f, .5f, 1), at(.52f, .5f, .15f, .8f)}, false, true},
        {"one that begins", {at(.4f, .5f, 0, 1), at(.6f, .5f, .3f, .02f)}, false, false}};
    for (const auto& scene : scenes)
    {
        const auto measure = [&](const Mix& mix) { return step(scene.points, mix, 360) * 360; };
        const auto now = measure(shader), first = measure(longest), second = measure(nearestOnScreen);
        std::printf("radial blur, %s: %.2f of %.2f for each height (longest wins %.2f, nearest on the screen %.2f)\n", scene.name, now, kLbSteepest, first, second);
        LIBERAFX_CHECK(now < kLbSteepest);

        if (scene.longestJumps) LIBERAFX_CHECK(first > kLbSteepest);
        if (scene.screenTears) LIBERAFX_CHECK(second > kLbSteepest);
    }
}

// A blast that begins beside another one takes its surroundings over step by step: shorter steps in time make smaller changes.
void begins()
{
    const auto change = [](int steps) {
        auto largest = 0.0f;
        auto last = Vector{};
        for (auto index = 0; index <= steps; ++index)
        {
            const auto now = shader({at(.4f, .5f, 0, 1), at(.6f, .5f, .3f, static_cast<float>(index) / steps)}, {.62f, .5f});
            if (index) largest = std::max(largest, std::hypot(now.x - last.x, now.y - last.y));
            last = now;
        }
        return largest;
    };
    LIBERAFX_CHECK(change(400) < change(100) * .35f && change(1600) < change(400) * .3f);
}

void numbers()
{
    // One place is the blur of #526: a quarter of the way to the centre.
    const auto one = shader({at(.7f, .5f, 0, .8f, .25f)}, {.3f, .3f});
    LIBERAFX_CHECK(near(one.x, .4 * kLbAspect * .2) && near(one.y, .2 * .2));
    // The reach ends it, the sharp middle holds it off, and both are round.
    LIBERAFX_CHECK(write(at(.5f, .5f, .2f, 1), {.5f, .71f}).w == 0 && write(at(.5f, .5f, .2f, 1), {.5f + .21f / kLbAspect, .5f}).w == 0);
    LIBERAFX_CHECK(gpu::LiberaRadialBlurFall(.05f, .2f, 1, .5f, .5f) == 0 && gpu::LiberaRadialBlurFall(.05f, 0, 1, .1f, .5f) == 0);
    LIBERAFX_CHECK(near(gpu::LiberaRadialBlurFall(.1f, .2f, 2, 0, .5f), .6));
    // A turn of 30 degrees ends on the same circle.
    auto turn = at(.5f, .5f, 0, 1, 0);
    turn.spin = .5235988f;
    const auto way = shader({turn}, {.5f, .7f});
    LIBERAFX_CHECK(near(std::hypot(way.x, .2 + way.y), .2) && near(std::abs(way.x), .1));
    // Beside the view the length stops at the diagonal.
    const auto far = shader({at(40, .5f, 0, 1, .5f)}, {.5f, .5f});
    LIBERAFX_CHECK(near(std::hypot(far.x, far.y), .5 * std::sqrt(1 + kLbAspect * kLbAspect), 1e-3));
    // In front of the blast nothing, behind it all, and a soft edge between them; 0 tests nothing.
    LIBERAFX_CHECK(gpu::LiberaRadialBlurSeen(5, 10) == 0 && gpu::LiberaRadialBlurSeen(10, 10) == 1 && gpu::LiberaRadialBlurSeen(1, 0) == 1);
    LIBERAFX_CHECK(gpu::LiberaRadialBlurSeen(9.2f, 10) > .1f && gpu::LiberaRadialBlurSeen(9.2f, 10) < .9f);
    // The depth of the blast comes back out of the buffer, also where it is only partly seen.
    auto deep = at(.5f, .5f, .4f, 1);
    deep.depth = 12;
    LIBERAFX_CHECK(near(gpu::LiberaRadialBlurRead(write(deep, {.55f, .5f}, .3f)).z, 12, 1e-3));
    LIBERAFX_CHECK(gpu::LiberaRadialBlurRead({}).x == 0);
    for (auto x = 0; x < 64; ++x)
    {
        const auto grain = gpu::LiberaRadialBlurGrain({x + .5f, x * 31 + .5f});
        LIBERAFX_CHECK(grain >= 0 && grain < 1);
    }
}
} // namespace radial_blur_tests

int main()
{
    using namespace radial_blur_tests;
    places();
    behind();
    merge();
    numbers();
    smooth();
    begins();
    std::puts("Radial blur: places, behind the camera, merge, the shader's numbers and smooth changes passed.");
    return 0;
}
