// #498: the side-view water of Fluid 2D, the shader's own text as C++ (LbFluid2DReference.h). Water keeps its amount to the last bit and has a surface
// instead of a haze, still water rests, and a jet that falls straight down is a jet, the same on both sides.

#include "../TestCheck.h"
#include "../../Source/Gpu/LbFluid2DReference.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace fluid2d_water_tests
{
using namespace liberafx;
using namespace liberafx::gpu_reference;
using fluid2d_simulation::Simulation;

constexpr auto kLbCells = 48;

auto water() -> gpu::Fluid2DSettings
{
    auto s = gpu::Fluid2DSettings{};
    s.model = 1;
    s.width = s.height = kLbCells;
    s.pressureIterations = 40;
    s.maximumSubsteps = 32;
    s.velocityDissipation = s.densityDissipation = s.buoyancy = 0;
    s.initialWaterDepth = 0.36f; // the surface stands inside a cell
    s.maximumWaterSpeed = 3;
    s.sourceEnabled = false;
    return s;
}

auto advance(Simulation& run) -> void
{
    auto frame = gpu::Fluid2DFrame{};
    LIBERAFX_CHECK(gpu::makeFluid2DFrame(run.settings, 1.0 / 60, frame));
    for (auto index = 0u; index < frame.substeps; ++index) run.step(frame.stepDelta);
}

auto fraction(const Simulation& run, int x, int y) -> float
{
    return run.fields[std::size_t(gpu::Fluid2DField::Dye)][std::size_t(x + kLbCells * y)].w;
}

auto amount(const Simulation& run) -> double
{
    auto sum = 0.0;
    for (const auto& cell : run.fields[std::size_t(gpu::Fluid2DField::Dye)]) sum += cell.w;
    return sum;
}

// The cells of a column, on average, that are neither water nor air.
auto edge(const Simulation& run) -> float
{
    auto mixed = 0;
    for (const auto& cell : run.fields[std::size_t(gpu::Fluid2DField::Dye)]) mixed += cell.w > 0.05f && cell.w < 0.95f ? 1 : 0;
    return float(mixed) / kLbCells;
}

auto still() -> void
{
    auto pool = Simulation(water());
    const auto before = amount(pool);
    for (auto frame = 0; frame < 60; ++frame) advance(pool);
    auto speed = 0.0f;
    for (const auto& cell : pool.fields[std::size_t(gpu::Fluid2DField::Velocity)]) speed = std::max(speed, std::hypot(cell.x, cell.y));
    std::printf("a pool that stands for 1 s: %.6f, then %.6f cells of water; %.2f cells of edge; at most %.4f m/s\n", before, amount(pool), edge(pool), speed);
    LIBERAFX_CHECK(amount(pool) == before && edge(pool) < 1.5f && speed < 0.02f);
}

// It spread over all of the tank within seconds.
auto rocked() -> void
{
    auto settings = water();
    const auto card = [&](std::uint32_t index, std::uint32_t kind, float x, std::uint32_t a, std::uint32_t b) {
        settings.forces[index].kind = kind;
        settings.forces[index].x = x;
        settings.forces[index].inputA = a;
        settings.forces[index].inputB = b;
        settings.forceCount = index + 1;
    };
    // The sine of the time, times 6 m/s^2 along x.
    card(0, 4, 0, 0, 0);
    card(1, 0, 4, 0, 0);
    card(2, 8, 0, 1, 2);
    card(3, 9, 0, 3, 0);
    card(4, 0, 6, 0, 0);
    card(5, 8, 0, 4, 5);
    auto tank = Simulation(settings);
    const auto before = amount(tank);
    auto fullest = 0.0f, tilt = 0.0f, drawn = 0.0f;
    for (auto frame = 0; frame < 240; ++frame)
    {
        advance(tank);
        auto left = 0.0f, right = 0.0f;
        for (auto y = 0; y < kLbCells; ++y)
        {
            left += fraction(tank, 0, y);
            right += fraction(tank, kLbCells - 1, y);
        }
        tilt = std::max(tilt, std::fabs(left - right));
    }
    for (const auto& cell : tank.fields[std::size_t(gpu::Fluid2DField::Dye)]) fullest = std::max(fullest, cell.w);
    for (const auto& cell : tank.pictures[1]) drawn = std::max(drawn, cell.z);
    std::printf("a tank that is pushed from side to side for 4 s: %.6f, then %.6f cells of water; %.2f cells of edge; the fullest %.2f; the sides differ by %.1f cells\n",
        before, amount(tank), edge(tank), fullest, tilt);
    LIBERAFX_CHECK(amount(tank) == before);
    LIBERAFX_CHECK(edge(tank) < 4 && fullest > 0.95f && fullest < 1.3f && tilt > 5);
    LIBERAFX_CHECK(drawn <= 1.0f); // others read a fraction
}

auto jet() -> void
{
    auto settings = water();
    settings.sourceEnabled = true;
    settings.sourceY = 0.8f;
    settings.sourceRadius = 0.12f;
    settings.sourceDensity = 20;
    settings.sourceVelocityY = -1.5f;
    auto run = Simulation(settings);
    const auto before = amount(run);
    // It falls straight: until it meets the pool its two sides are the same.
    for (auto frame = 0; frame < 8; ++frame) advance(run);
    auto odd = 0.0f;
    for (auto y = 0; y < kLbCells; ++y)
        for (auto x = 0; x < kLbCells; ++x) odd += std::fabs(fraction(run, x, y) - fraction(run, kLbCells - 1 - x, y));
    // Later, from below the source to above the pool: one stream of water in the middle, which nothing interrupts.
    for (auto frame = 8; frame < 45; ++frame) advance(run);
    auto thinnest = 100.0f, beside = 0.0f;
    for (auto y = 26; y < 36; ++y)
    {
        auto middle = 0.0f;
        for (auto x = 0; x < kLbCells; ++x) (x > kLbCells / 2 - 6 && x < kLbCells / 2 + 5 ? middle : beside) += fraction(run, x, y);
        thinnest = std::min(thinnest, middle);
    }
    const auto poured = amount(run);
    std::printf("a jet: %.1f, then %.1f cells of water; at least %.2f cells wide; %.2f beside it; its two sides differ by %.6f before it lands\n", before, poured,
        thinnest, beside, odd);
    LIBERAFX_CHECK(poured > before + 20 && thinnest > 1 && beside < 1 && odd < 0.001f);
    // When it has ended, the amount stays, and no air stays in the pool.
    run.settings.sourceEnabled = false;
    const auto ended = amount(run);
    for (auto frame = 0; frame < 150; ++frame) advance(run);
    auto air = 0;
    for (auto y = 0; y < 12; ++y)
        for (auto x = 0; x < kLbCells; ++x) air += fraction(run, x, y) < 0.5f ? 1 : 0;
    std::printf("after the jet: %.6f, then %.6f cells of water; %d cells of air in the pool; %.2f cells of edge\n", ended, amount(run), air, edge(run));
    LIBERAFX_CHECK(amount(run) == ended && air == 0 && edge(run) < 2.5f);
}

// Smoke, shallow water and fire share the shader with side-view water, and a change of it does not change them: these are their results, bit for bit.
// Another change of theirs on purpose prints the new numbers here.
auto others() -> void
{
    constexpr std::uint32_t models[] = {0, 2, 3}, expected[] = {0xecdfd93d, 0xeeb51941, 0x7d0952a1};
    auto wrong = 0;
    for (auto index = 0; index < 3; ++index)
    {
        auto s = gpu::Fluid2DSettings{};
        s.model = models[index];
        s.width = s.height = 32;
        s.pressureIterations = 15;
        s.vorticity = 3;
        auto run = Simulation(s);
        for (auto step = 0; step < 60; ++step) run.step(float(std::min(1.0 / 120, gpu::maximumStableFluid2DStep(s))));
        auto hash = std::uint32_t{2166136261u};
        for (const auto field : {gpu::Fluid2DField::Velocity, gpu::Fluid2DField::Dye})
            for (const auto& cell : run.fields[std::size_t(field)])
                for (const auto value : {cell.x, cell.y, cell.z, cell.w}) hash = (hash ^ asuint(value + 0.0f)) * 16777619u; // + 0: both zeros are one
        std::printf("model %u: 0x%08x\n", models[index], hash);
        wrong += hash == expected[index] ? 0 : 1;
    }
    LIBERAFX_CHECK(wrong == 0);
}
} // namespace fluid2d_water_tests

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0); // a check that fails ends the program: its numbers must be out before
    fluid2d_water_tests::still();
    fluid2d_water_tests::rocked();
    fluid2d_water_tests::jet();
    fluid2d_water_tests::others();
    return 0;
}
