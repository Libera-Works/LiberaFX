// #565: the source of a Fluid 2D has a speed, as that of a Fluid 3D: what is inside it moves at this speed, whatever the radius and the length of a step.
// A source that does not set the speed only pours, and the force "Push at the source" acts inside its circle (docs/design/fluid-sources.md).
// #346: the source can be a ring, and a drain takes fluid away.

#include "../TestCheck.h"
#include "../../Source/Gpu/LbFluid2DReference.h"

#include <cmath>
#include <cstdio>

namespace fluid2d_source_tests
{
using namespace liberafx;
using namespace liberafx::gpu_reference;
using fluid2d_simulation::Cells;
using fluid2d_simulation::Simulation;

constexpr auto kLbCells = 48;
constexpr auto kLbMiddle = std::size_t(kLbCells / 2 + kLbCells * (kLbCells / 2));
constexpr auto kLbPush = 11u; // GpuForceKind SourcePush

// A box of 1 m with the source in its middle, and nothing else that moves the fluid.
auto settings(std::uint32_t model) -> gpu::Fluid2DSettings
{
    auto s = gpu::Fluid2DSettings{};
    s.model = model;
    s.width = s.height = kLbCells;
    s.maximumSubsteps = 64;
    s.buoyancy = 0;
    s.sourceX = s.sourceY = 0.5f;
    s.sourceRadius = 0.2f;
    s.sourceDensity = 0;
    s.sourceTemperature = 0;
    s.maximumWaterSpeed = 4;
    s.initialWaterDepth = model == 1 ? 0.7f : 0.25f;
    return s;
}

auto play(const gpu::Fluid2DSettings& s, int frames) -> Simulation
{
    auto run = Simulation(s);
    for (auto index = 0; index < frames; ++index)
    {
        auto frame = gpu::Fluid2DFrame{};
        LIBERAFX_CHECK(gpu::makeFluid2DFrame(run.settings, 1.0 / 60, frame));
        for (auto part = 0u; part < frame.substeps; ++part) run.step(frame.stepDelta);
    }
    return run;
}

auto velocity(const Simulation& run) -> const Cells& { return run.fields[std::size_t(gpu::Fluid2DField::Velocity)]; }

auto same(const Simulation& a, const Simulation& b) -> bool
{
    for (const auto field : {gpu::Fluid2DField::Velocity, gpu::Fluid2DField::Dye})
        for (auto index = std::size_t{0}; index < a.fields[std::size_t(field)].size(); ++index)
        {
            const auto& x = a.fields[std::size_t(field)][index];
            const auto& y = b.fields[std::size_t(field)][index];
            if (x.x != y.x || x.y != y.y || x.z != y.z || x.w != y.w) return false;
        }
    return true;
}

auto speeds() -> void
{
    auto wrong = 0;
    for (const auto model : {0u, 2u, 3u})
        for (const auto speed : {0.5f, 2.0f})
            for (const auto radius : {0.08f, 0.2f})
                for (const auto step : {1.0f / 60, 1.0f / 120})
                {
                    auto s = settings(model);
                    s.sourceRadius = radius;
                    s.sourceVelocityY = speed;
                    s.maximumStep = step;
                    const auto found = velocity(play(s, 60))[kLbMiddle].y;
                    const auto good = std::fabs(found - speed) < 0.2f * speed;
                    std::printf("model %u, %.1f m/s, radius %.2f, steps of %.4f s: %.3f m/s%s\n", model, speed, radius, step, found, good ? "" : "  WRONG");
                    wrong += good ? 0 : 1;
                }
    LIBERAFX_CHECK(wrong == 0);
}

// What only pours leaves the flow alone: with an amount of 0 it is no source at all, whatever speed is written beside the switch.
auto pours() -> void
{
    for (const auto model : {0u, 1u, 2u, 3u})
    {
        auto none = settings(model);
        none.forceCount = 1;
        none.forces[0].kind = 2; // curl noise: it does not come to rest in a closed box
        none.forces[0].frequency = 2;
        auto pouring = none, holding = none;
        none.sourceEnabled = false;
        pouring.sourceSetsSpeed = false;
        pouring.sourceVelocityY = 3;
        holding.sourceVelocityY = 0;
        const auto free = play(none, 30);
        const auto moved = velocity(free)[kLbMiddle], held = velocity(play(holding, 30))[kLbMiddle];
        std::printf("model %u: %.3f m/s without a source, %.3f m/s where it holds the flow\n", model, std::hypot(moved.x, moved.y), std::hypot(held.x, held.y));
        LIBERAFX_CHECK(same(free, play(pouring, 30)));
        LIBERAFX_CHECK(std::hypot(held.x, held.y) < 0.5f * std::hypot(moved.x, moved.y));
    }
}

auto pushes() -> void
{
    // Water from above has no pressure that carries a push on at once: after one step only the circle moves.
    auto s = settings(2);
    s.sourceSetsSpeed = false;
    s.forceCount = 1;
    s.forces[0].kind = kLbPush;
    s.forces[0].x = 3;
    s.forces[0].strength = 2;
    auto run = Simulation(s);
    run.step(0.001f);
    for (auto y = 0; y < kLbCells; ++y)
        for (auto x = 0; x < kLbCells; ++x)
        {
            const auto away = std::hypot((x + 0.5f) / kLbCells - 0.5f, (y + 0.5f) / kLbCells - 0.5f);
            const auto cell = velocity(run)[std::size_t(x + kLbCells * y)];
            LIBERAFX_CHECK(away < s.sourceRadius - 0.001f ? cell.x > 0 : cell.x == 0);
            LIBERAFX_CHECK(cell.y == 0);
        }
    const auto middle = velocity(run)[kLbMiddle].x;
    std::printf("a push of 3 m/s2 twice, for a millisecond: %.5f m/s\n", middle);
    LIBERAFX_CHECK(middle > 0.005f && middle <= 0.006f);
    s.sourceEnabled = false; // no source, no circle
    auto off = Simulation(s);
    off.step(0.001f);
    LIBERAFX_CHECK(velocity(off)[kLbMiddle].x == 0);
}

auto away(int x, int y) -> float { return std::hypot((x + 0.5f) / kLbCells - 0.5f, (y + 0.5f) / kLbCells - 0.5f); }
auto dye(const Simulation& run, int x, int y) -> float4 { return run.fields[std::size_t(gpu::Fluid2DField::Dye)][std::size_t(x + kLbCells * y)]; }
// Smoke and side-view water keep their amount in w, water from above its depth in x.
auto amount(const Simulation& run, int x, int y) -> float { return run.settings.model == 2 ? dye(run, x, y).x : dye(run, x, y).w; }
auto total(const Simulation& run) -> double
{
    auto sum = 0.0;
    for (auto y = 0; y < kLbCells; ++y)
        for (auto x = 0; x < kLbCells; ++x) sum += amount(run, x, y);
    return sum / (kLbCells * kLbCells);
}

// A ring pours on its line and nowhere else, as much as its soft edge holds: length of the line times two thirds of the radius.
auto rings() -> void
{
    for (const auto model : {0u, 1u, 2u})
    {
        auto s = settings(model);
        s.sourceSetsSpeed = false;
        s.sourceDensity = 10;
        s.sourceRadius = 0.08f;
        s.sourceRing = 0.3f;
        if (model == 1) s.initialWaterDepth = 0.0001f;
        auto before = Simulation(s), run = Simulation(s);
        run.step(0.001f);
        for (auto y = 0; y < kLbCells; ++y)
            for (auto x = 0; x < kLbCells; ++x)
            {
                const auto line = std::fabs(away(x, y) - s.sourceRing);
                const auto more = amount(run, x, y) - amount(before, x, y);
                if (line > s.sourceRadius + 0.03f) LIBERAFX_CHECK(std::fabs(more) < 1e-5f);
                if (line < 0.01f) LIBERAFX_CHECK(more > 1e-3f);
            }
        const auto poured = total(run) - total(before), wanted = 0.001 * 10 * 2 * 3.14159265 * 0.3 * 2 * 0.08 / 3;
        std::printf("model %u: a ring pours %.7f in a millisecond, its soft edge holds %.7f\n", model, poured, wanted);
        LIBERAFX_CHECK(std::fabs(poured - wanted) < 0.1 * wanted);
    }
}

// Without a strength there is no drain, whatever is written beside it.
auto noDrain() -> void
{
    for (const auto model : {0u, 1u, 2u, 3u})
    {
        auto s = settings(model);
        s.sourceDensity = 5;
        s.sourceVelocityY = 1;
        auto placed = s;
        placed.drainX = 0.2f;
        placed.drainRadius = 1;
        LIBERAFX_CHECK(same(play(s, 20), play(placed, 20)));
    }
}

auto drains() -> void
{
    // Smoke at rest: what the drain takes in a second, strength * pi * radius^2 / 6, comes through every circle around it. The box is closed, so the
    // rest of it gives way evenly: the part outside the circle comes through.
    auto s = settings(0);
    s.sourceEnabled = false;
    s.drainRadius = 0.2f;
    s.drainStrength = 4;
    const auto still = play(s, 60);
    auto inwards = 0.0, least = 1.0;
    auto cells = 0;
    for (auto y = 0; y < kLbCells; ++y)
        for (auto x = 0; x < kLbCells; ++x)
        {
            const auto distance = away(x, y);
            if (std::fabs(distance - 0.25f) > 0.01f) continue;
            const auto v = velocity(still)[std::size_t(x + kLbCells * y)];
            const auto in = -(v.x * ((x + 0.5f) / kLbCells - 0.5f) + v.y * ((y + 0.5f) / kLbCells - 0.5f)) / distance;
            inwards += in;
            least = std::fmin(least, in);
            ++cells;
        }
    const auto wanted = 4 * 3.14159265 * 0.04 / 6 * (1 - 3.14159265 * 0.0625) / (2 * 3.14159265 * 0.25);
    std::printf("towards the drain: %.4f m/s, at least %.4f; %.4f is right\n", inwards / cells, least, wanted);
    LIBERAFX_CHECK(cells > 20 && least > 0 && std::fabs(inwards / cells - wanted) < 0.1 * wanted);

    // The smoke of a ring gets to the middle only with a drain there.
    s.sourceEnabled = true;
    s.sourceSetsSpeed = false;
    s.sourceDensity = 10;
    s.sourceRadius = 0.08f;
    s.sourceRing = 0.3f;
    s.drainStrength = 20;
    const auto drawn = amount(play(s, 120), kLbCells / 2, kLbCells / 2);
    s.drainStrength = 0;
    const auto left = amount(play(s, 120), kLbCells / 2, kLbCells / 2);
    std::printf("smoke in the middle of the ring: %.3f with a drain, %.3f without\n", drawn, left);
    LIBERAFX_CHECK(drawn > 1 && left < 0.01f);

    // Water gets less, by no more than the drain can take, and no cell gets less than none.
    for (const auto model : {1u, 2u})
    {
        auto water = settings(model);
        water.sourceEnabled = false;
        water.drainY = model == 1 ? 0.3f : 0.5f;
        water.drainRadius = 0.2f;
        water.drainStrength = 4;
        const auto before = total(Simulation(water));
        const auto run = play(water, 60);
        const auto most = 4 * 3.14159265 * 0.04 / 6 * (model == 1 ? 1 : 0.25);
        std::printf("model %u: %.4f water, %.4f after a second; the drain can take %.4f\n", model, before, total(run), most);
        LIBERAFX_CHECK(before - total(run) > 0.3 * most && before - total(run) < 1.1 * most);
        for (auto y = 0; y < kLbCells; ++y)
            for (auto x = 0; x < kLbCells; ++x) LIBERAFX_CHECK(amount(run, x, y) >= 0);
    }
}
} // namespace fluid2d_source_tests

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0); // a check that fails ends the program: its numbers must be out before
    fluid2d_source_tests::speeds();
    fluid2d_source_tests::pours();
    fluid2d_source_tests::pushes();
    fluid2d_source_tests::rings();
    fluid2d_source_tests::noDrain();
    fluid2d_source_tests::drains();
    return 0;
}
