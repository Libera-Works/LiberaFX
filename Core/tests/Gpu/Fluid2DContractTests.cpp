#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Fields/LbFluidField.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace liberafx::tests {

auto requireFluid(bool condition, const char* message) -> void
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

auto verifyFluidContract(const char* fixture) -> void
{
    using namespace gpu;
    auto settings = Fluid2DSettings{};
    settings.width = 24;
    settings.height = 40;
    settings.pressureIterations = 39;
    auto plan = Fluid2DPlan{};
    requireFluid(makeFluid2DPlan(settings, plan), "Valid fluid plan rejected.");
    for (auto index = std::uint32_t{0}; index < plan.count; index++)
    {
        const auto& pass = plan.passes[index];
        for (const auto input : {pass.read0, pass.read1})
        {
            requireFluid(input == Fluid2DField::None ||
                (input != pass.write0 && input != pass.write1), "Fluid read/write resource alias.");
        }
    }
    const auto* projection = std::find_if(plan.passes.data(), plan.passes.data() + plan.count,
        [](const auto& pass) { return pass.pass == Fluid2DPass::ProjectVelocity; });
    requireFluid(projection != plan.passes.data() + plan.count && projection->read1 == Fluid2DField::PressureScratch,
        "Odd pressure iteration projection uses the wrong ping-pong field.");
    // Side-view water moves as amounts (docs/design/fluid-water.md): its passes stand between the projection and Publish, alias nothing, and the
    // longest plan fits.
    auto water = settings;
    water.model = 1;
    water.pressureIterations = 128;
    auto waterPlan = Fluid2DPlan{};
    requireFluid(makeFluid2DPlan(water, waterPlan) && waterPlan.count == 139, "The longest plan of water has another length.");
    const Fluid2DPass order[] = {Fluid2DPass::ProjectVelocity, Fluid2DPass::MoveWater, Fluid2DPass::WaterNormal, Fluid2DPass::SharpenWater, Fluid2DPass::Publish};
    for (auto index = 0u; index < std::size(order); ++index)
        requireFluid(waterPlan.passes[3 + 128 + index].pass == order[index], "The passes of water are in another order.");
    for (auto index = 0u; index < waterPlan.count; ++index)
    {
        const auto& pass = waterPlan.passes[index];
        requireFluid(pass.pass != Fluid2DPass::AdvectDye, "Water is not carried like dye.");
        for (const auto input : {pass.read0, pass.read1})
            requireFluid(input == Fluid2DField::None || (input != pass.write0 && input != pass.write1), "A pass of water reads what it writes.");
    }
    auto frame = Fluid2DFrame{};
    requireFluid(makeFluid2DFrame(settings, 0, frame) && frame.substeps == 0,
        "Zero delta must not dispatch the fluid source.");
    // #144 stage 5: a tick-grid frame delta one tick (1/705,600,000 s) above the maximum step is one substep.
    requireFluid(makeFluid2DFrame(settings, maximumStableFluid2DStep(settings) + 1.0 / 705600000.0, frame) &&
        frame.substeps == 1, "A delta one tick above the maximum step adds a substep.");
    requireFluid(makeFluid2DFrame(settings, 2, frame) && frame.substeps == settings.maximumSubsteps &&
        frame.stepDelta <= settings.maximumStep &&
        std::abs(frame.discardedDelta + frame.stepDelta * frame.substeps - 2) < 0.000001,
        "Fluid frame budget mismatch.");
    // Water loses no time while its steps can get longer. The side-view preset: 128 x 128 cells on 1 m, 4 m/s, so the wanted step is 0.39 ms and
    // 32 of them are 12.5 ms; the longest is 1.38 ms. Shallow water: 256 x 256 cells on 10 m, twice its 0.76 ms.
    auto pool = Fluid2DSettings{};
    pool.maximumSubsteps = 32;
    pool.maximumWaterSpeed = 4;
    pool.gravity = 9.81f;
    for (const auto model : {1u, 2u})
    {
        pool.model = model;
        pool.width = pool.height = model == 1 ? 128 : 256;
        pool.initialWaterDepth = model == 1 ? .35f : .25f;
        pool.domainWidth = pool.domainHeight = model == 1 ? 1.0f : 10.0f;
        const auto cells = static_cast<double>(pool.width) / pool.domainWidth;
        const auto speed = model == 1 ? 4 * std::sqrt(2.0) : 2 * (4 + std::sqrt(9.81 * .25 * 16));
        for (const auto rate : {120, 60, 30, 24})
        {
            const auto delta = 1.0 / rate;
            requireFluid(makeFluid2DFrame(pool, delta, frame) && frame.discardedDelta == 0 && frame.substeps <= pool.maximumSubsteps &&
                std::abs(frame.substeps * static_cast<double>(frame.stepDelta) - delta) < 1e-8,
                ("Water of model " + std::to_string(model) + " loses time at " + std::to_string(rate) + " frames per second.").c_str());
            requireFluid(rate < 120 || frame.stepDelta <= maximumStableFluid2DStep(pool) * 1.000001, "Water steps are longer than the frame needs.");
            requireFluid(frame.stepDelta * speed * cells <= 1.000001, "More water leaves a cell in one step than it has.");
        }
        requireFluid(makeFluid2DFrame(pool, 1, frame) && frame.substeps == 32 && frame.discardedDelta > .9 && frame.stepDelta * speed * cells <= 1.000001,
            "A hitch still has a budget.");
    }
    requireFluid(!makeFluid2DFrame(settings, -1, frame) &&
        !makeFluid2DFrame(settings, std::numeric_limits<double>::quiet_NaN(), frame),
        "Invalid fluid delta accepted.");
    auto invalid = settings;
    invalid.width = 0;
    const auto previousCount = plan.count;
    requireFluid(!makeFluid2DPlan(invalid, plan) && plan.count == previousCount,
        "Failed fluid plan must not replace the previous plan.");
    auto confined = settings;
    confined.vorticity = 12.5f;
    requireFluid(validFluid2DSettings(confined) &&
        makeFluid2DUniforms(confined, confined.maximumStep).grid[3] == 12.5f,
        "Vorticity must use the reserved grid.w uniform lane.");
    confined.vorticity = std::numeric_limits<float>::quiet_NaN();
    requireFluid(!validFluid2DSettings(confined), "Nonfinite vorticity accepted.");
    confined.vorticity = -1;
    requireFluid(!validFluid2DSettings(confined), "Negative vorticity accepted.");
    // #416: a noise with another pattern at each play starts from its Seed and the seed of the effect instance; any other noise only from its Seed.
    auto noise = settings;
    noise.forceCount = 1;
    noise.forces[0].kind = 1;
    noise.forces[0].seed = 16777215;
    const auto start = [&noise](std::uint32_t seed, std::uint32_t eachPlay) {
        noise.instanceSeed = seed;
        noise.forces[0].eachPlay = eachPlay;
        return makeFluid2DUniforms(noise, noise.maximumStep).forceNodes[2][1];
    };
    requireFluid(start(0, 0) == 16777215 && start(5, 0) == 16777215, "A noise with a fixed pattern follows the play.");
    requireFluid(start(0, 1) == 16777215 && start(5, 1) == start(5, 1) && start(5, 1) != start(0, 1) && start(5, 1) != start(6, 1),
        "A noise with a pattern of its own at each play must follow the seed of the instance.");
    for (auto seed = 0u; seed < 1000; ++seed) requireFluid(start(seed, 1) >= 0 && start(seed, 1) <= 16777215, "The seed of a noise does not fit in a float.");
    requireFluid(validFluid2DSettings(noise) && (start(0, 2), !validFluid2DSettings(noise)), "eachPlay is 0 or 1.");
    // #455: a Flow Map is one pass, the texture into the velocity, and rests when each reader has its grid.
    auto map = Fluid2DSettings{};
    map.model = 4;
    auto mapPlan = Fluid2DPlan{};
    requireFluid(validFluid2DSettings(map) && makeFluid2DPlan(map, mapPlan) && mapPlan.count == 1 &&
        mapPlan.passes[0].pass == Fluid2DPass::FlowMap && mapPlan.passes[0].write0 == Fluid2DField::Velocity,
        "A Flow Map must write its velocity in one pass.");
    requireFluid(makeFluid2DUniforms(map, 0).reaction == decltype(Fluid2DUniforms::reaction){}, "A Flow Map turns the picture only when the engine asks.");
    requireFluid(!fluid2DStandsStill(map, 3, 1) && fluid2DStandsStill(map, 3, 3) && !fluid2DStandsStill(settings, 1, 1),
        "A Flow Map rests once every reader was served; another fluid never does.");
    auto served = 3u;
    updateFluidServed(2, false, served);
    requireFluid(served == 2 && !fluid2DStandsStill(map, 3, served), "A reader that went away and comes back is served again.");
    served = 3;
    updateFluidServed(3, true, served);
    requireFluid(served == 2, "A lost read-back is made again, and only that.");
    map.model = 5;
    requireFluid(!validFluid2DSettings(map), "An unknown fluid model was accepted.");
    if (fixture == nullptr || *fixture == '\0')
    {
        return;
    }
    auto stream = std::ifstream(fixture, std::ios::binary);
    requireFluid(stream.good(), "Cannot read compiler-produced fluid contract fixture.");
    const auto read = [&]() {
        auto bytes = std::array<unsigned char, 4>{};
        stream.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
        requireFluid(stream.good(), "Truncated compiler-produced fluid contract fixture.");
        return static_cast<std::uint32_t>(bytes[0]) |
            (static_cast<std::uint32_t>(bytes[1]) << 8u) |
            (static_cast<std::uint32_t>(bytes[2]) << 16u) |
            (static_cast<std::uint32_t>(bytes[3]) << 24u);
    };
    requireFluid(read() == settings.width && read() == settings.height &&
        read() == settings.pressureIterations, "Compiler fluid dimensions differ from native planning.");
    const auto uniforms = makeFluid2DUniforms(settings, settings.maximumStep);
    auto bits = std::array<std::uint32_t, sizeof(Fluid2DUniforms) / sizeof(std::uint32_t)>{};
    std::memcpy(bits.data(), &uniforms, sizeof(uniforms));
    for (const auto value : bits)
    {
        requireFluid(read() == value, "Compiler/native fluid uniform ABI mismatch.");
    }
    requireFluid(read() == plan.count, "Compiler/native fluid dispatch counts differ.");
    for (auto index = std::uint32_t{0}; index < plan.count; index++)
    {
        const auto& pass = plan.passes[index];
        requireFluid(read() == static_cast<std::uint32_t>(pass.pass) &&
            read() == static_cast<std::uint32_t>(pass.read0) &&
            read() == static_cast<std::uint32_t>(pass.read1) &&
            read() == static_cast<std::uint32_t>(pass.write0) &&
            read() == static_cast<std::uint32_t>(pass.write1),
            "Compiler/native fluid dependency or ping-pong plan mismatch.");
    }
    requireFluid(stream.peek() == std::char_traits<char>::eof(), "Unexpected fluid contract fixture tail.");
}

}

auto main() -> int
{
    try
    {
        liberafx::tests::verifyFluidContract(std::getenv("LIBERAFX_FLUID_CONTRACT_FIXTURE"));
        std::cout << "Portable fluid settings, field dependencies and compiler/native ABI passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
