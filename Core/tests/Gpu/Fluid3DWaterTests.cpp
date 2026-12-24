// #474: water of a Fluid 3D, the shaders' own text as C++ (LbFluid3DReference.h). Fluid3D.lsl: a jet that falls into a pool joins it, and
// still water keeps its place.

#include "../TestCheck.h"
#include "../../Source/Gpu/LbFluid3DReference.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fluid3d_water_tests
{
using namespace liberafx;
using namespace liberafx::gpu_reference;
using fluid3d_draw::bound;
using fluid3d_draw::look;

constexpr auto kLbCells = 32;
constexpr auto kLbThreads = 4;

// The water preset of the editor in a box of 2 m, with the source of the sample of the spray.
auto water(bool pour) -> gpu::Fluid3DSettings
{
    auto s = gpu::Fluid3DSettings{};
    s.model = 2;
    s.maximumSubsteps = 16;
    s.velocityDissipation = s.densityDissipation = s.buoyancy = 0;
    s.sourceAmount = 1;
    s.width = s.height = s.depth = kLbCells;
    s.domainWidth = s.domainHeight = s.domainDepth = 2;
    s.pressureIterations = 30;
    s.sourceEnabled = pour;
    s.sourceY = 0.8f;
    s.sourceRadius = 0.2f;
    s.sourceVelocityY = -3;
    return s;
}

auto start(fluid3d_simulation::Simulation& run) -> void
{
    const auto c = gpu::makeFluid3DConstants(run.settings, 0, 0);
    fluid3d_simulation::bound.Grid = fluid3d_simulation::Simulation::vector(c.grid);
    fluid3d_simulation::bound.Domain = fluid3d_simulation::Simulation::vector(c.domain);
    fluid3d_simulation::bound.Model = fluid3d_simulation::Simulation::vector(c.model);
    fluid3d_simulation::bound.Write0 = run.fields[std::size_t(gpu::Fluid3DField::State)].data();
    fluid3d_draw::dispatch(kLbCells, kLbCells, kLbCells, 1, fluid3d_simulation::InitializeWaterMain);
}

auto advance(fluid3d_simulation::Simulation& run) -> void
{
    auto plan = gpu::Fluid3DFrame{};
    LIBERAFX_CHECK(gpu::makeFluid3DFrame(run.settings, 1.0 / 60, plan));
    for (auto index = 0u; index < plan.substeps; ++index) run.step(plan.stepDelta);
}

// The fraction of water in a cell of the simulation's state.
auto fraction(const fluid3d_simulation::Simulation& run, int x, int y, int z) -> float
{
    return run.fields[std::size_t(gpu::Fluid3DField::State)][std::size_t(x + kLbCells * (y + kLbCells * z))].w;
}

auto volume(const fluid3d_simulation::Simulation& run) -> double
{
    auto sum = 0.0;
    for (const auto& cell : run.fields[std::size_t(gpu::Fluid3DField::State)]) sum += cell.w;
    return sum;
}

// The slot of air that stood around the foot of a jet: cells of the pool below its surface that are not full of water. It had 8 to 16 of them all the time.
auto foot() -> void
{
    auto jet = fluid3d_simulation::Simulation(water(true), kLbThreads);
    start(jet);
    auto most = 0;
    for (auto frame = 0; frame < 81; ++frame)
    {
        advance(jet);
        if (frame < 65 || frame % 5 != 0) continue; // the first splash may open the pool
        auto air = 0;
        for (auto z = 0; z < kLbCells; ++z)
            for (auto y = 0; y < 8; ++y)
                for (auto x = 0; x < kLbCells; ++x) air += fraction(jet, x, y, z) < 0.5f ? 1 : 0;
        most = std::max(most, air);
    }
    std::printf("a jet into a pool: at most %d cells of air at its foot; volume %.0f cells\n", most, volume(jet));
    LIBERAFX_CHECK(most < 3);
}

// Closing thin air must not lift still water, nor fill a gap that the grid can hold.
auto still() -> void
{
    // Ten full rows: a row that is half full is rounded up by the sharpening of the surface, today and before.
    auto settings = water(false);
    settings.initialWaterLevel = 10.0f / kLbCells;
    auto pool = fluid3d_simulation::Simulation(settings, kLbThreads);
    start(pool);
    const auto before = volume(pool);
    for (auto frame = 0; frame < 60; ++frame) advance(pool);
    const auto after = volume(pool);
    std::printf("a pool that stands for 2 s: %.0f, then %.0f cells of water\n", before, after);
    LIBERAFX_CHECK(std::fabs(after - before) < 0.01 * before);
    for (auto z = 1; z < kLbCells - 1; ++z)
        for (auto x = 1; x < kLbCells - 1; ++x) LIBERAFX_CHECK(fraction(pool, x, 12, z) < 0.05f && fraction(pool, x, 6, z) > 0.95f);
}
} // namespace fluid3d_water_tests

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0); // a check that fails ends the program: its numbers must be out before
    fluid3d_water_tests::still();
    fluid3d_water_tests::foot();
    return 0;
}
