#include "liberafx/engine/Fields/LbFluid3D.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

// Fluid 3D (docs/design/fluid-3d.md): LbFluid3D.h on its own, and against the fixture the
// C# compiler writes (Tests --fluid-3d-fixtures, LIBERAFX_FLUID3D_CONTRACT_FIXTURE).
namespace liberafx::tests {

auto requireFluid3D(bool condition, const char* message) -> void
{
    if (!condition) throw std::runtime_error(message);
}

// Mirrors Fluid3DTests.ContractSettings (pushing Field "Wind" lowered to Field index 6).
auto makeContractSettings() -> gpu::Fluid3DSettings
{
    auto s = gpu::Fluid3DSettings{};
    s.model = 1;
    s.width = 24;
    s.height = 40;
    s.depth = 16;
    s.pressureIterations = 39;
    s.vorticity = 2.5f;
    s.forceCount = 3;
    s.forces[0].kind = 3;
    s.forces[1].kind = 2;
    s.forces[1].inputA = 1;
    s.forces[1].strength = 3;
    s.forces[1].frequency = 2;
    s.forces[1].seed = 7;
    s.forces[1].octaves = 2;
    s.forces[2].kind = 0;
    s.forces[2].x = 1;
    s.forces[2].y = -2;
    s.forces[2].z = 0.5f;
    s.pushedBy = 6;
    return s;
}

auto verifyFluid3DContract(const char* fixture) -> void
{
    using namespace gpu;
    const auto settings = makeContractSettings();
    requireFluid3D(validFluid3DSettings(settings), "Valid 3D fluid settings rejected.");
    auto plan = Fluid3DPlan{};
    requireFluid3D(makeFluid3DPlan(settings, plan), "Valid 3D fluid plan rejected.");
    for (auto index = 0u; index < plan.count; ++index)
    {
        const auto& pass = plan.passes[index];
        for (const auto input : {pass.read0, pass.read1})
            requireFluid3D(input == Fluid3DField::None || (input != pass.write0 && input != pass.write1), "3D fluid read/write alias.");
    }
    // #416: as in Fluid 2D, and with the same number.
    auto noise = settings;
    noise.instanceSeed = 5;
    requireFluid3D(makeFluid3DNodes(noise) == makeFluid3DNodes(settings), "A noise with a fixed pattern follows the play.");
    noise.forces[1].eachPlay = 1;
    requireFluid3D(validFluid3DSettings(noise) && makeFluid3DNodes(noise)[1 * 4 + 1][1] == static_cast<float>(fluidNoiseSeed(noise.forces[1], 5)) &&
        makeFluid3DNodes(noise)[1 * 4 + 1][1] != 7, "A noise with a pattern of its own at each play must follow the seed of the instance.");
    noise.forces[1].eachPlay = 2;
    requireFluid3D(!validFluid3DSettings(noise), "eachPlay is 0 or 1.");
    auto water = settings;
    water.model = 2;
    auto waterPlan = Fluid3DPlan{};
    requireFluid3D(makeFluid3DPlan(water, waterPlan), "Water plan rejected.");
    const auto jacobi = std::count_if(waterPlan.passes.data(), waterPlan.passes.data() + waterPlan.count,
        [](const auto& pass) { return pass.pass == Fluid3DPass::Jacobi; });
    requireFluid3D(jacobi == 40, "Water must round its Jacobi count up to end in Pressure.");
    // Water moves as amounts (docs/design/fluid-water.md): nothing aliases, and the longest plan fits.
    water.pressureIterations = 128;
    requireFluid3D(makeFluid3DPlan(water, waterPlan) && waterPlan.count == 138, "The longest plan of water has another length.");
    for (auto index = 0u; index < waterPlan.count; ++index)
    {
        const auto& pass = waterPlan.passes[index];
        requireFluid3D(pass.pass != Fluid3DPass::AdvectState, "Water is not carried like smoke.");
        for (const auto input : {pass.read0, pass.read1})
            requireFluid3D(input == Fluid3DField::None || (input != pass.write0 && input != pass.write1), "A pass of water reads what it writes.");
    }
    auto largest = settings;
    largest.pressureIterations = 128;
    requireFluid3D(makeFluid3DPlan(largest, plan) && plan.count <= plan.passes.size(), "Largest plan fits.");
    auto invalid = settings;
    invalid.depth = 300;
    requireFluid3D(!validFluid3DSettings(invalid), "Oversized depth accepted.");
    invalid = settings;
    invalid.width = invalid.height = 256;
    invalid.depth = 128;
    requireFluid3D(!validFluid3DSettings(invalid), "Too many cells accepted.");
    invalid = settings;
    invalid.forces[0].inputA = 1;
    requireFluid3D(!validFluid3DSettings(invalid), "A force reading itself accepted.");
    invalid = settings;
    invalid.pushedBy = 256;
    requireFluid3D(!validFluid3DSettings(invalid), "A Field beyond the table accepted.");
    // #528: only smoke takes the shape of a Field.
    for (const auto model : {0u, 1u, 2u})
    {
        auto shaped = settings;
        shaped.model = model;
        shaped.filledBy = 0;
        requireFluid3D(validFluid3DSettings(shaped) == (model == 0), "A Field fills smoke, and nothing else.");
        shaped.filledBy = -1;
        shaped.still = 1;
        requireFluid3D(validFluid3DSettings(shaped) == (model == 0), "Smoke can stand still, and nothing else.");
    }
    auto shaped = settings;
    shaped.model = 0;
    for (const auto& change : {std::array<float, 3>{-1, 0, 1}, {1001, 0, 1}, {1, -.1f, 1}, {1, 1.1f, 1}, {1, 0, 0}})
    {
        invalid = shaped;
        invalid.fillAmount = change[0];
        invalid.fillErosion = change[1];
        invalid.fillErosionSize = change[2];
        requireFluid3D(!validFluid3DSettings(invalid), "A density, noise or size outside its limits accepted.");
    }
    invalid = shaped;
    invalid.filledBy = 256;
    requireFluid3D(!validFluid3DSettings(invalid), "A Field beyond the table that fills accepted.");
    invalid = settings;
    invalid.vorticity = std::numeric_limits<float>::quiet_NaN();
    requireFluid3D(!validFluid3DSettings(invalid), "NaN vorticity accepted.");
    invalid = settings;
    invalid.exposureCompensation = 1.01f;
    requireFluid3D(!validFluid3DSettings(invalid), "More than all of the exposure taken out accepted.");
    auto puff = settings;
    puff.sourceSeconds = 0.1f;
    requireFluid3D(makeFluid3DConstants(puff, 0.01f, 5.0 / 60).motion[3] == 1 && makeFluid3DConstants(puff, 0.01f, 6.0 / 60).motion[3] == 0 &&
        makeFluid3DConstants(settings, 0.01f, 1000).motion[3] == 1, "The source stops after its seconds, and without them never.");
    auto frame = Fluid3DFrame{};
    requireFluid3D(makeFluid3DFrame(settings, 0, frame) && frame.substeps == 0, "Zero delta dispatches.");
    requireFluid3D(makeFluid3DFrame(settings, 2, frame) && frame.substeps == settings.maximumSubsteps &&
        std::abs(frame.discardedDelta + frame.stepDelta * frame.substeps - 2) < 0.000001, "3D fluid frame budget.");
    requireFluid3D(!makeFluid3DFrame(settings, -1, frame), "Negative delta accepted.");
    // #144 stage 5: a tick-grid frame delta one tick (1/705,600,000 s) above the maximum step is one substep.
    requireFluid3D(makeFluid3DFrame(settings, maximumStableFluid3DStep(settings) + 1.0 / 705600000.0, frame) &&
        frame.substeps == 1, "A delta one tick above the maximum step adds a substep.");
    // #477: water loses no time while its steps can get longer. The 4 m/s cross 96 cells a metre (3 x 32), so the wanted step is
    // 1.04 ms, and 16 of them are 16.7 ms.
    auto pool = Fluid3DSettings{};
    pool.model = 2;
    pool.width = pool.height = pool.depth = 32;
    pool.maximumSubsteps = 16;
    for (const auto rate : {120, 60, 30, 20, 10})
    {
        const auto delta = 1.0 / rate;
        requireFluid3D(makeFluid3DFrame(pool, delta, frame) && frame.discardedDelta == 0 && frame.substeps <= pool.maximumSubsteps &&
            std::abs(frame.substeps * static_cast<double>(frame.stepDelta) - delta) < 1e-8, ("Water at " + std::to_string(rate) + " frames per second loses time.").c_str());
        // Not longer than needed, and never more than one cell a step.
        requireFluid3D(rate < 60 || frame.stepDelta <= maximumStableFluid3DStep(pool) * 1.000001, "Water steps are longer than the frame needs.");
        requireFluid3D(frame.stepDelta * pool.maximumWaterSpeed * 32 <= 1.000001, "Water crosses more than a cell in one step.");
    }
    requireFluid3D(makeFluid3DFrame(pool, 1, frame) && std::abs(frame.discardedDelta - (1 - 16.0 / 128)) < 1e-6, "A hitch still has a budget.");
    if (fixture == nullptr || *fixture == '\0') return;

    auto stream = std::ifstream(fixture, std::ios::binary);
    requireFluid3D(stream.good(), "Cannot read the 3D fluid contract fixture.");
    const auto read = [&]() {
        auto bytes = std::array<unsigned char, 4>{};
        stream.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
        requireFluid3D(stream.good(), "Truncated 3D fluid contract fixture.");
        return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8u) |
            (static_cast<std::uint32_t>(bytes[2]) << 16u) | (static_cast<std::uint32_t>(bytes[3]) << 24u);
    };
    requireFluid3D(read() == settings.width && read() == settings.height && read() == settings.depth &&
        read() == settings.pressureIterations, "Compiler/native 3D fluid dimensions differ.");
    const auto constants = makeFluid3DConstants(settings, settings.maximumStep);
    auto constantBits = std::array<std::uint32_t, sizeof(Fluid3DConstants) / 4>{};
    std::memcpy(constantBits.data(), &constants, sizeof(constants));
    for (const auto value : constantBits) requireFluid3D(read() == value, "Compiler/native 3D fluid constant ABI mismatch.");
    const auto nodes = makeFluid3DNodes(settings);
    auto nodeBits = std::array<std::uint32_t, sizeof(Fluid3DNodes) / 4>{};
    std::memcpy(nodeBits.data(), nodes.data(), sizeof(nodes));
    for (const auto value : nodeBits) requireFluid3D(read() == value, "Compiler/native 3D fluid node layout mismatch.");
    requireFluid3D(makeFluid3DPlan(settings, plan) && read() == plan.count, "Compiler/native 3D fluid pass counts differ.");
    for (auto index = 0u; index < plan.count; ++index)
    {
        const auto& pass = plan.passes[index];
        requireFluid3D(read() == static_cast<std::uint32_t>(pass.pass) &&
            read() == static_cast<std::uint32_t>(pass.read0) && read() == static_cast<std::uint32_t>(pass.read1) &&
            read() == static_cast<std::uint32_t>(pass.write0) && read() == static_cast<std::uint32_t>(pass.write1),
            "Compiler/native 3D fluid pass plan mismatch.");
    }
    requireFluid3D(stream.peek() == std::char_traits<char>::eof(), "Unexpected 3D fluid fixture tail.");
}

}

auto main() -> int
{
    try
    {
        liberafx::tests::verifyFluid3DContract(std::getenv("LIBERAFX_FLUID3D_CONTRACT_FIXTURE"));
        std::cout << "Fluid 3D settings, pass plan and compiler/native ABI passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
