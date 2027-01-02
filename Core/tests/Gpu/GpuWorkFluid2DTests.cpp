// #574 (docs/design/fluid-lists.md): the work of a Fluid 2D as a list, against Core's plan (makeFluid2DPlan), with the repeat written out as an
// executor runs it. What the kernels do is checked in the engines. GpuWorkFluidTests.cpp is the same for a Fluid 3D.
#include "../TestCheck.h"
#include "WorkListSlots.h"
#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Gpu/LbGpuWorkFluids.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

namespace gpu = liberafx::gpu;
namespace work = liberafx::gpu_work;
using gpu::Fluid2DField;
using gpu::Fluid2DPass;

namespace {

constexpr auto none = work::kLbUnbound;
constexpr auto slots = 8u;

struct Run {
    const work::Dispatch* dispatch = nullptr;
    std::array<std::uint32_t, slots> resources{}; // external, by slot
    gpu::Fluid2DUniforms constants{};
};

auto runsOf(const work::List& list) -> std::vector<Run>
{
    auto runs = std::vector<Run>{};
    const auto add = [&](std::uint32_t index, std::uint32_t further)
    {
        const auto& dispatch = list.dispatches[index];
        LIBERAFX_CHECK(dispatch.module == static_cast<std::uint32_t>(work::Module::Fluid2D) && dispatch.groups[2] == 1);
        LIBERAFX_CHECK(dispatch.bindings + slots <= list.bindingCount && dispatch.constantsSize == sizeof(gpu::Fluid2DUniforms));
        LIBERAFX_CHECK(dispatch.constants + further + dispatch.constantsSize <= list.dataSize);
        auto run = Run{&dispatch};
        std::memcpy(&run.constants, list.data + dispatch.constants + further, sizeof run.constants);
        for (auto slot = 0u; slot < slots; ++slot)
        {
            const auto resource = list.bindings[dispatch.bindings + slot];
            LIBERAFX_CHECK(resource == none || resource < list.resourceCount);
            run.resources[slot] = resource == none ? none : list.resources[resource].external;
            if (resource != none) LIBERAFX_CHECK((list.resources[resource].kind == work::kLbTexture) == (slot == 4 || slot == 7));
        }
        runs.push_back(run);
    };
    LIBERAFX_CHECK(list.repeatCount <= 1);
    for (auto index = 0u; index < list.dispatchCount;)
    {
        const auto repeat = list.repeatCount && list.repeats[0].first == index ? list.repeats[0] : work::Repeat{index, 1, 1, 0};
        LIBERAFX_CHECK(repeat.count > 0 && index + repeat.count <= list.dispatchCount);
        for (auto round = 0u; round < repeat.rounds; ++round)
            for (auto at = 0u; at < repeat.count; ++at) add(index + at, round * repeat.constantsStride);
        index += repeat.count;
    }
    for (auto index = 1u; index < list.dispatchCount; ++index) LIBERAFX_CHECK(list.dispatches[index].step > list.dispatches[index - 1].step);
    return runs;
}

auto settingsOf(std::uint32_t model) -> gpu::Fluid2DSettings
{
    auto s = gpu::Fluid2DSettings{};
    s.model = model;
    s.width = 300; // more than the grids for the readers take, and not a multiple of the 8 threads of a group
    s.height = 34;
    s.pressureIterations = 5;
    LIBERAFX_CHECK(gpu::validFluid2DSettings(s));
    return s;
}

// The resources of a test fluid: fields 10 to 16, textures 20 to 22, a Flow Map 23.
auto stepOf(double delta) -> work::Fluid2DStep
{
    auto step = work::Fluid2DStep{};
    step.delta = delta;
    for (auto index = 0u; index < work::kLbFluid2DFields; ++index) step.fields[index] = 10 + index;
    step.dye = 20;
    step.raw = 21;
    step.color = 22;
    return step;
}
auto bufferOf(Fluid2DField field) -> std::uint32_t { return field == Fluid2DField::None ? none : 10 + static_cast<std::uint32_t>(field); }

void checkPass(const Run& run, const gpu::Fluid2DDispatch& pass, std::uint32_t width, std::uint32_t height)
{
    LIBERAFX_CHECK(run.dispatch->kernel == static_cast<std::uint32_t>(pass.pass));
    LIBERAFX_CHECK(run.resources[0] == bufferOf(pass.read0) && run.resources[1] == bufferOf(pass.read1));
    LIBERAFX_CHECK(run.resources[2] == bufferOf(pass.write0) && run.resources[3] == bufferOf(pass.write1));
    const auto output = pass.pass == Fluid2DPass::RenderDye ? 20u : pass.pass == Fluid2DPass::RenderFields ? 21u : pass.pass == Fluid2DPass::RenderColor ? 22u : none;
    LIBERAFX_CHECK(run.resources[4] == output && run.resources[6] == none && run.resources[7] == (pass.pass == Fluid2DPass::FlowMap ? 23u : none));
    LIBERAFX_CHECK(run.dispatch->groups[0] == (width + 7) / 8 && run.dispatch->groups[1] == (height + 7) / 8);
}

auto sameConstants(const gpu::Fluid2DUniforms& a, const gpu::Fluid2DUniforms& b) -> bool { return std::memcmp(&a, &b, offsetof(gpu::Fluid2DUniforms, padding)) == 0; }

// The passes of the plan, `substeps` times, from runs[at]; the clock goes on with each.
void checkSteps(const std::vector<Run>& runs, std::size_t at, const gpu::Fluid2DSettings& s, const gpu::Fluid2DFrame& frame, double time)
{
    const double identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto plan = gpu::Fluid2DPlan{};
    LIBERAFX_CHECK(gpu::makeFluid2DPlan(s, plan));
    LIBERAFX_CHECK(runs.size() == at + std::size_t(plan.count) * frame.substeps);
    for (auto substep = 0u; substep < frame.substeps; ++substep, time += frame.stepDelta)
    {
        auto expected = gpu::makeFluid2DUniforms(s, frame.stepDelta, time);
        gpu::setFluid2DDomainToEffect(expected, identity);
        for (auto index = 0u; index < plan.count; ++index, ++at)
        {
            checkPass(runs[at], plan.passes[index], s.width, s.height);
            LIBERAFX_CHECK(sameConstants(runs[at].constants, expected));
        }
    }
}

// The first frame and the second, for every model that has a simulation.
void frames()
{
    auto builder = work::Builder{};
    for (auto model = 0u; model < 4; ++model)
    {
        const auto s = settingsOf(model);
        auto fluid = work::Fluid2DWork{};
        const auto delta = gpu::longestFluid2DStep(s) * 2.5;
        auto frame = gpu::Fluid2DFrame{};
        LIBERAFX_CHECK(gpu::makeFluid2DFrame(s, delta, frame) && frame.substeps > 1);

        // Every field starts as zeros, water stands, and all three textures are written before the first step.
        builder.reset();
        auto result = work::addFluid2DStep(builder, fluid, s, stepOf(delta));
        auto list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(result.valid == 1 && result.recorded == 1 && result.substeps == frame.substeps && list.readbackCount == 0);
        for (auto index = 0u; index < list.resourceCount; ++index)
            LIBERAFX_CHECK(list.resources[index].clear == (index < work::kLbFluid2DFields ? 1u : 0u));
        for (auto index = 0u; index < work::kLbFluid2DFields; ++index)
            LIBERAFX_CHECK(list.resources[index].stride == 16 && list.resources[index].count == s.width * s.height);
        auto runs = runsOf(list);
        const auto water = model == 1 || model == 2;
        auto at = std::size_t{};
        if (water) checkPass(runs[at++], {Fluid2DPass::InitializeWater, Fluid2DField::None, Fluid2DField::None, Fluid2DField::Dye}, 300, 34);
        checkPass(runs[at++], {Fluid2DPass::RenderDye, Fluid2DField::Dye}, 300, 34);
        checkPass(runs[at++], {Fluid2DPass::RenderFields, Fluid2DField::Velocity, Fluid2DField::Dye}, 300, 34);
        checkPass(runs[at++], {Fluid2DPass::RenderColor, Fluid2DField::Dye}, 300, 34);
        LIBERAFX_CHECK(runs[0].constants.grid[2] == 0);
        checkSteps(runs, at, s, frame, 0);
        LIBERAFX_CHECK(std::memcmp(list.data + result.constants, &runs.back().constants, sizeof(gpu::Fluid2DUniforms)) == 0);
        LIBERAFX_CHECK(list.repeatCount == 1); // the list does not grow with the substeps

        // The next frame goes on: nothing is cleared, and the clock too.
        const auto time = fluid.time;
        LIBERAFX_CHECK(time > 0);
        builder.reset();
        LIBERAFX_CHECK(work::addFluid2DStep(builder, fluid, s, stepOf(delta)).recorded == 1);
        list = liberafx::test::checkedSlots(builder.view());
        for (auto index = 0u; index < list.resourceCount; ++index) LIBERAFX_CHECK(list.resources[index].clear == 0);
        checkSteps(runsOf(list), 0, s, frame, time);
    }
}

void standsStillAndRefusals()
{
    const auto s = settingsOf(0);
    auto builder = work::Builder{};
    auto fluid = work::Fluid2DWork{};
    // No time passes: the first call shows how the fluid begins, the next ones add nothing, even if a grid is asked for.
    auto still = stepOf(0);
    LIBERAFX_CHECK(work::addFluid2DStep(builder, fluid, s, still).recorded == 1 && builder.view().dispatchCount == 3 && fluid.time == 0);
    still.cpuGrid = still.gpuGrid = 1;
    builder.reset();
    const auto result = work::addFluid2DStep(builder, fluid, s, still);
    LIBERAFX_CHECK(result.valid == 1 && result.recorded == 0 && builder.view().dispatchCount == 0 && builder.view().readbackCount == 0);
    LIBERAFX_CHECK(work::addFluid2DStep(builder, fluid, s, stepOf(100)).substeps == s.maximumSubsteps && fluid.discarded > 0);

    const auto refused = [&](const gpu::Fluid2DSettings& settings, const work::Fluid2DStep& step)
    {
        auto fresh = work::Fluid2DWork{};
        builder.reset();
        const auto answer = work::addFluid2DStep(builder, fresh, settings, step);
        LIBERAFX_CHECK(answer.valid == 0 && answer.recorded == 0 && fresh.started == 0 && fresh.discarded == 0);
        LIBERAFX_CHECK(builder.view().resourceCount == 0 && builder.view().dispatchCount == 0 && builder.view().dataSize == 0);
    };
    auto settings = s;
    settings.width = 0;
    refused(settings, stepOf(.01));
    refused(s, stepOf(-1));
    refused(s, stepOf(std::numeric_limits<double>::quiet_NaN()));
    auto step = stepOf(.01);
    step.domainToEffect[7] = std::numeric_limits<float>::infinity();
    refused(s, step);
    refused(settingsOf(4), stepOf(.01)); // a Flow Map without its texture
}

void readers()
{
    const auto s = settingsOf(1);
    auto builder = work::Builder{};
    auto fluid = work::Fluid2DWork{};
    work::addFluid2DStep(builder, fluid, s, stepOf(0));
    auto step = stepOf(gpu::maximumStableFluid2DStep(s) * .5);
    step.domainToEffect[3] = 5; // x
    step.worldFields = 30;
    step.worldFieldWords = 99;
    step.cpuGrid = step.gpuGrid = 1;
    step.cpuGridTag = 8;
    builder.reset();
    LIBERAFX_CHECK(work::addFluid2DStep(builder, fluid, s, step).substeps == 1);
    const auto list = liberafx::test::checkedSlots(builder.view());
    const auto runs = runsOf(list);
    auto plan = gpu::Fluid2DPlan{};
    LIBERAFX_CHECK(gpu::makeFluid2DPlan(s, plan));
    LIBERAFX_CHECK(list.repeatCount == 0 && runs.size() == plan.count + 2u);
    LIBERAFX_CHECK(runs[0].resources[5] == 30 && runs[0].constants.worldFieldWordCount == 99 && runs[0].constants.placement[0][3] == 5);

    // The CPU's grid is copied before the GPU's is written over it.
    const auto grid = gpu::kLbFluid2DFieldGrid(s), fine = gpu::kLbFluid2DFieldGrid(s, gpu::kLbFluidFieldGpuLimit);
    LIBERAFX_CHECK(grid.dims[0] != fine.dims[0]);
    checkPass(runs[plan.count], gpu::kLbFluid2DFieldGridDispatch, grid.dims[0], grid.dims[1]);
    checkPass(runs[plan.count + 1], gpu::kLbFluid2DFieldGridGpuDispatch, fine.dims[0], fine.dims[1]);
    LIBERAFX_CHECK(list.readbackCount == 1 && list.readbacks[0].tag == 8 && list.readbacks[0].after == plan.count + 1);
    LIBERAFX_CHECK(list.readbacks[0].bytes == grid.dims[0] * grid.dims[1] * 16);
    LIBERAFX_CHECK(list.resources[list.readbacks[0].resource].external == bufferOf(Fluid2DField::Divergence));

    // Without a Field that pushes, the kernel gets a word of the list.
    builder.reset();
    work::addFluid2DStep(builder, fluid, s, stepOf(.001));
    const auto calm = liberafx::test::checkedSlots(builder.view());
    const auto words = calm.bindings[calm.dispatches[0].bindings + 5];
    LIBERAFX_CHECK(words != none && calm.resources[words].external == none && calm.resources[words].dataSize == 4);
}

void flowMap()
{
    const auto s = settingsOf(4);
    auto builder = work::Builder{};
    auto fluid = work::Fluid2DWork{};
    constexpr auto cpu = gpu::kLbFluidReadByCpu, onGpu = gpu::kLbFluidReadByGpu;
    auto step = stepOf(.01);
    step.sourceMap = 23;
    step.cpuGrid = 1;
    LIBERAFX_CHECK(!work::fluid2DNeedsStep(fluid, s, 0, false)); // nobody reads it
    LIBERAFX_CHECK(work::fluid2DNeedsStep(fluid, s, cpu, false));
    // Some of the picture is still missing: it waits, so that each reader gets one grid, of the whole picture.
    LIBERAFX_CHECK(!work::fluid2DWaitsForMap(fluid, settingsOf(0), cpu, false));
    for (auto frame = 0u; frame < work::kLbFlowMapPatience; ++frame)
        LIBERAFX_CHECK(work::fluid2DNeedsStep(fluid, s, cpu, false) && work::fluid2DWaitsForMap(fluid, s, cpu, false));
    // The rest does not come: the reader gets once what there is, and a new or a lost one too.
    LIBERAFX_CHECK(work::fluid2DNeedsStep(fluid, s, cpu, false) && !work::fluid2DWaitsForMap(fluid, s, cpu, false));
    step.sourceMapWhole = 0;
    LIBERAFX_CHECK(work::addFluid2DStep(builder, fluid, s, step).recorded == 1);
    LIBERAFX_CHECK(work::fluid2DNeedsStep(fluid, s, cpu, false) && work::fluid2DWaitsForMap(fluid, s, cpu, false));
    LIBERAFX_CHECK(!work::fluid2DWaitsForMap(fluid, s, cpu | onGpu, false));
    LIBERAFX_CHECK(work::fluid2DNeedsStep(fluid, s, cpu, true) && !work::fluid2DWaitsForMap(fluid, s, cpu, false));
    // It comes after all.
    LIBERAFX_CHECK(!work::fluid2DWaitsForMap(fluid, s, cpu, true) && fluid.waited == 0);
    step.sourceMapWhole = step.sourceMapFromBottom = 1;
    builder.reset();
    LIBERAFX_CHECK(work::addFluid2DStep(builder, fluid, s, step).recorded == 1);
    const auto runs = runsOf(builder.view());
    LIBERAFX_CHECK(runs.size() == 2 && runs[0].constants.reaction[0] == 1);
    checkPass(runs[0], {Fluid2DPass::FlowMap, Fluid2DField::None, Fluid2DField::None, Fluid2DField::Velocity, Fluid2DField::Dye}, 300, 34);
    LIBERAFX_CHECK(!work::fluid2DNeedsStep(fluid, s, cpu, false));
    // A second reader, one that came back, and a copy that was lost.
    LIBERAFX_CHECK(work::fluid2DNeedsStep(fluid, s, cpu | onGpu, false));
    LIBERAFX_CHECK(!work::fluid2DNeedsStep(fluid, s, 0, false) && work::fluid2DNeedsStep(fluid, s, cpu, false));
    builder.reset();
    work::addFluid2DStep(builder, fluid, s, step);
    LIBERAFX_CHECK(!work::fluid2DNeedsStep(fluid, s, cpu, false) && work::fluid2DNeedsStep(fluid, s, cpu, true));
    // A simulation always goes on.
    LIBERAFX_CHECK(work::fluid2DNeedsStep(fluid, settingsOf(0), 0, false));
}

} // namespace

int main()
{
    frames();
    standsStillAndRefusals();
    readers();
    flowMap();
    std::printf("Fluid 2D work lists: ok\n");
    return 0;
}
