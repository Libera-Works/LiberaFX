// #474: water of a Fluid 3D, the shaders' own text as C++ (LbFluid3DReference.h). Fluid3D.lsl: a jet that falls into a pool joins it, and
// still water keeps its place. Fluid3DVolume.lsl: water has a thickness, and what stands behind clear water is seen through it.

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
    dispatch(kLbCells, kLbCells, kLbCells, 1, fluid3d_simulation::InitializeWaterMain);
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

// #484: water that is thrown about is the same amount after 2.5 s, to the last bit, and it has a surface instead of a haze. It kept 57 % of it in 4 s, and
// lost 6 % where it stood.
auto rocked() -> void
{
    auto settings = water(false);
    settings.pressureIterations = 20;
    // Pushed to one side for 1 s, then to the other: the sine of the time, times 5 m/s^2.
    const auto card = [&](std::uint32_t index, std::uint32_t kind, float x, float strength, std::uint32_t a, std::uint32_t b) {
        settings.forces[index].kind = kind;
        settings.forces[index].x = x;
        settings.forces[index].strength = strength;
        settings.forces[index].inputA = a;
        settings.forces[index].inputB = b;
        settings.forceCount = index + 1;
    };
    card(0, 4, 0, 1, 0, 0);
    card(1, 0, 3, 1, 0, 0);
    card(2, 8, 0, 1, 1, 2);
    card(3, 9, 0, 1, 3, 0);
    card(4, 0, 5, 1, 0, 0);
    card(5, 8, 0, 1, 4, 5);
    auto run = fluid3d_simulation::Simulation(settings, kLbThreads);
    start(run);
    const auto before = volume(run);
    for (auto frame = 0; frame < 150; ++frame) advance(run);
    auto mixed = 0, least = kLbCells, most = 0;
    for (auto z = 0; z < kLbCells; ++z)
        for (auto x = 0; x < kLbCells; ++x)
        {
            auto full = 0;
            for (auto y = 0; y < kLbCells; ++y)
            {
                const auto f = fraction(run, x, y, z);
                mixed += f > 0.05f && f < 0.95f ? 1 : 0;
                full += f > 0.5f ? 1 : 0;
            }
            least = std::min(least, full);
            most = std::max(most, full);
        }
    const auto edge = float(mixed) / (kLbCells * kLbCells);
    std::printf("a tank that is pushed from side to side: %.6f, then %.6f cells of water; %.2f cells of edge in a column; %d to %d cells high\n", before,
        volume(run), edge, least, most);
    LIBERAFX_CHECK(volume(run) == before);
    LIBERAFX_CHECK(edge < 3.5f && most - least > 5);
}

// Closing thin air must not lift still water, nor fill a gap that the grid can hold.
auto still() -> void
{
    // The surface stands inside a cell.
    auto settings = water(false);
    settings.initialWaterLevel = 10.4f / kLbCells;
    auto pool = fluid3d_simulation::Simulation(settings, kLbThreads);
    start(pool);
    const auto before = volume(pool);
    for (auto frame = 0; frame < 60; ++frame) advance(pool);
    const auto after = volume(pool);
    auto speed = 0.0f;
    for (auto& cell : pool.fields[std::size_t(gpu::Fluid3DField::Velocity)]) speed = std::max(speed, length(cell.xyz()));
    std::printf("a pool that stands for 1 s: %.6f, then %.6f cells of water; at most %.4f m/s\n", before, after, speed);
    LIBERAFX_CHECK(after == before && speed < 0.02f);
    for (auto z = 1; z < kLbCells - 1; ++z)
        for (auto x = 1; x < kLbCells - 1; ++x) LIBERAFX_CHECK(fraction(pool, x, 12, z) < 0.05f && fraction(pool, x, 6, z) > 0.95f);
}

// A box of 2 m with walls of water between these depths along z, seen from the front.
auto walls(std::initializer_list<std::array<int, 2>> depths) -> float4
{
    bound = fluid3d_draw::DrawInput{};
    bound.Fields.resize(64, 64, 64);
    bound.Heat.resize(64, 64, 64);
    for (const auto& wall : depths)
        for (auto z = wall[0]; z < wall[1]; ++z)
            for (auto xy = 0; xy < 64 * 64; ++xy) bound.Heat.texels[std::size_t(xy) + 64 * 64 * std::size_t(z)].z = 1;
    bound.Grid = float4(64, 64, 64, 128);
    bound.Domain = float4(2, 2, 2, 5);
    bound.Look = float4(2, 2, 1, 0);
    bound.Color = float4(0.1f, 0.4f, 0.8f, 1);
    bound.Light = float4(0.35f, 1.0f, 0.25f, 0.0f);
    bound.Camera = float4(1, 1, -3, 1);
    return look(float3(0, 0, 1));
}

auto thickness() -> void
{
    // Thin water is clear, deep water is not, and the channel that the colour lacks goes first.
    const auto thin = walls({{20, 23}}), half = walls({{20, 30}}), deep = walls({{10, 54}});
    std::printf("cover of 0.09, 0.3 and 1.4 m of water: %.2f %.2f %.2f; blue over red in the deep: %.1f\n", thin.w, half.w, deep.w, deep.z / deep.x);
    LIBERAFX_CHECK(thin.w < 0.35f && half.w > thin.w + 0.1f && deep.w > half.w + 0.1f && deep.w > 0.5f);
    LIBERAFX_CHECK(deep.z > deep.x * 1.5f);
    // A second wall behind clear water, with air between them: it is drawn through the first one, and only if it is there.
    const auto both = walls({{10, 13}, {30, 60}});
    const auto front = walls({{10, 13}});
    std::printf("one thin wall covers %.2f, with a thick one behind it %.2f\n", front.w, both.w);
    LIBERAFX_CHECK(both.w > front.w + 0.2f && both.z > front.z + 0.02f);
    // Behind deep water it changes nothing.
    const auto hidden = walls({{4, 50}, {56, 60}}), alone = walls({{4, 50}});
    LIBERAFX_CHECK(std::fabs(hidden.z - alone.z) < 0.05f);
}

// A thin stream of clear water is seen by its edge: it bends the light there, so a white ground behind it looks darker than through its middle.
auto rim() -> void
{
    (void)walls({});
    for (auto z = 0; z < 64; ++z)
        for (auto x = 0; x < 64; ++x)
        {
            const auto way = std::hypot(float(x) - 31.5f, float(z) - 31.5f);
            for (auto y = 0; y < 64; ++y) bound.Heat.texels[std::size_t(x) + 64 * std::size_t(y) + 64 * 64 * std::size_t(z)].z = std::clamp(5.5f - way, 0.0f, 1.0f);
        }
    auto darkest = 1.0f, middle = 0.0f;
    for (auto step = 0; step <= 40; ++step)
    {
        const auto side = 0.18f * float(step) / 40; // metres beside the axis; the stream is 0.16 m thick to each side
        const auto seen = look(normalize(float3(side, 0, 4)));
        const auto white = seen.y + 1 - seen.w;
        if (step == 0) middle = white;
        darkest = std::min(darkest, white);
    }
    std::printf("a white ground through a stream: %.2f in the middle, %.2f at the rim\n", middle, darkest);
    LIBERAFX_CHECK(middle > 0.6f && darkest < 0.6f * middle);
}

// Smoke and fire share the shader with water, and nothing of it changed them: these are their results from before #484, bit for bit. Another change of
// theirs on purpose prints the new numbers here.
auto others() -> void
{
    constexpr std::uint32_t expected[] = {0xf0bc5dd9, 0x17f286aa};
    for (auto model = 0u; model < 2; ++model)
    {
        auto s = gpu::Fluid3DSettings{};
        s.model = model;
        s.width = s.height = s.depth = 16;
        s.pressureIterations = 11;
        s.vorticity = 3;
        auto run = fluid3d_simulation::Simulation(s, kLbThreads);
        for (auto step = 0; step < 40; ++step) run.step(1.0f / 120);
        auto hash = std::uint32_t{2166136261u};
        for (const auto field : {gpu::Fluid3DField::Velocity, gpu::Fluid3DField::State, gpu::Fluid3DField::Published})
            for (const auto& cell : run.fields[std::size_t(field)])
                for (const auto value : {cell.x, cell.y, cell.z, cell.w}) hash = (hash ^ asuint(value + 0.0f)) * 16777619u; // + 0: both zeros are one
        std::printf("model %u: 0x%08x\n", model, hash);
        LIBERAFX_CHECK(hash == expected[model]);
    }
}
} // namespace fluid3d_water_tests

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0); // a check that fails ends the program: its numbers must be out before
    fluid3d_water_tests::thickness();
    fluid3d_water_tests::rim();
    fluid3d_water_tests::still();
    fluid3d_water_tests::rocked();
    fluid3d_water_tests::foot();
    fluid3d_water_tests::others();
    return 0;
}
