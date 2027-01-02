// #574 (docs/design/fluid-lists.md): the work of a Fluid 3D as a list. The passes, buffers, groups and constants of a frame against Core's plan
// (makeFluid3DPlan), with the repeat written out as an executor runs it. What the kernels do is checked in the engines.
#include "../TestCheck.h"
#include "WorkListSlots.h"
#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Gpu/LbGpuWorkFluids.h"

#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

namespace gpu = liberafx::gpu;
namespace work = liberafx::gpu_work;

namespace {

constexpr auto module3D = static_cast<std::uint32_t>(work::Module::Fluid3D);
constexpr auto moduleSpray = static_cast<std::uint32_t>(work::Module::Fluid3DSurfaceEvents);
constexpr auto moduleTexture = static_cast<std::uint32_t>(work::Module::Fluid3DVolumeTexture);
constexpr auto none = work::kLbUnbound;

// One dispatch as an executor runs it: the external buffers by slot, and where its constants are.
struct Run {
    const work::Dispatch* dispatch = nullptr;
    std::vector<std::uint32_t> buffers;
    const std::uint8_t* constants = nullptr;
    std::uint32_t index = 0; // of the dispatch in the list
};

auto runsOf(const work::List& list) -> std::vector<Run>
{
    auto runs = std::vector<Run>{};
    const auto add = [&](std::uint32_t index, std::uint32_t further)
    {
        const auto& dispatch = list.dispatches[index];
        const auto slots = dispatch.module == module3D ? 7u : dispatch.module == moduleSpray ? 2u : 3u;
        LIBERAFX_CHECK(dispatch.bindings + slots <= list.bindingCount);
        LIBERAFX_CHECK(dispatch.constants + further + dispatch.constantsSize <= list.dataSize);
        auto run = Run{&dispatch, {}, list.data + dispatch.constants + further, index};
        for (auto slot = 0u; slot < slots; ++slot)
        {
            const auto resource = list.bindings[dispatch.bindings + slot];
            LIBERAFX_CHECK(resource == none || resource < list.resourceCount);
            run.buffers.push_back(resource == none ? none : list.resources[resource].external);
        }
        runs.push_back(run);
    };
    for (auto index = 0u; index < list.dispatchCount;)
    {
        const work::Repeat* repeat = nullptr;
        for (auto at = 0u; at < list.repeatCount; ++at)
            if (list.repeats[at].first == index) repeat = &list.repeats[at];
        if (!repeat)
        {
            add(index++, 0);
            continue;
        }
        LIBERAFX_CHECK(repeat->count > 0 && repeat->rounds > 1 && index + repeat->count <= list.dispatchCount);
        for (auto round = 0u; round < repeat->rounds; ++round)
            for (auto at = 0u; at < repeat->count; ++at) add(index + at, round * repeat->constantsStride);
        index += repeat->count;
    }
    // Every pass reads what the one before wrote.
    for (auto index = 1u; index < list.dispatchCount; ++index) LIBERAFX_CHECK(list.dispatches[index].step > list.dispatches[index - 1].step);
    return runs;
}

auto floatAt(const Run& run, std::size_t index) -> float
{
    auto value = 0.0f;
    std::memcpy(&value, run.constants + index * 4, 4);
    return value;
}
auto wordAt(const Run& run, std::size_t index) -> std::uint32_t
{
    auto value = std::uint32_t{};
    std::memcpy(&value, run.constants + index * 4, 4);
    return value;
}

auto water() -> gpu::Fluid3DSettings
{
    auto s = gpu::Fluid3DSettings{};
    s.model = 2;
    s.width = 24;
    s.height = 32;
    s.depth = 18; // not a multiple of the 4 threads of a group
    s.maximumSubsteps = 4;
    LIBERAFX_CHECK(gpu::validFluid3DSettings(s));
    return s;
}

// The buffers of a test fluid: fields 10 to 17, nodes 20.
auto stepOf(double delta) -> work::Fluid3DStep
{
    auto step = work::Fluid3DStep{};
    step.delta = delta;
    for (auto index = 0u; index < work::kLbFluid3DFields; ++index) step.fields[index] = 10 + index;
    step.nodes = 20;
    return step;
}
auto bufferOf(gpu::Fluid3DField field) -> std::uint32_t { return field == gpu::Fluid3DField::None ? none : 10 + static_cast<std::uint32_t>(field); }

void checkPass(const Run& run, const gpu::Fluid3DDispatch& pass, std::uint32_t x, std::uint32_t y, std::uint32_t z)
{
    LIBERAFX_CHECK(run.dispatch->module == module3D && run.dispatch->kernel == static_cast<std::uint32_t>(pass.pass));
    LIBERAFX_CHECK(run.dispatch->constantsSize == 304);
    LIBERAFX_CHECK(run.buffers[0] == bufferOf(pass.read0) && run.buffers[1] == bufferOf(pass.read1));
    LIBERAFX_CHECK(run.buffers[2] == bufferOf(pass.write0) && run.buffers[3] == bufferOf(pass.write1));
    LIBERAFX_CHECK(run.buffers[4] == 20 && run.buffers[5] == none);
    LIBERAFX_CHECK(run.dispatch->groups[0] == (x + 3) / 4 && run.dispatch->groups[1] == (y + 3) / 4 && run.dispatch->groups[2] == (z + 3) / 4);
}

// The passes of the plan, `substeps` times, from runs[at]; the clock goes on with each.
void checkSteps(const std::vector<Run>& runs, std::size_t at, const gpu::Fluid3DSettings& s, const gpu::Fluid3DFrame& frame, double time)
{
    auto plan = gpu::Fluid3DPlan{};
    LIBERAFX_CHECK(gpu::makeFluid3DPlan(s, plan));
    LIBERAFX_CHECK(runs.size() >= at + std::size_t(plan.count) * frame.substeps);
    for (auto substep = 0u; substep < frame.substeps; ++substep, time += frame.stepDelta)
    {
        auto expected = gpu::makeFluid3DConstants(s, frame.stepDelta, time);
        gpu::setFluid3DDomainToEffect(expected, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
        for (auto index = 0u; index < plan.count; ++index, ++at)
        {
            checkPass(runs[at], plan.passes[index], s.width, s.height, s.depth);
            LIBERAFX_CHECK(std::memcmp(runs[at].constants, &expected, sizeof expected) == 0);
        }
    }
}

void frames()
{
    const auto s = water();
    auto builder = work::Builder{};
    auto fluid = work::Fluid3DWork{};
    const auto delta = gpu::longestFluid3DStep(s) * 2.5;
    auto frame = gpu::Fluid3DFrame{};
    LIBERAFX_CHECK(gpu::makeFluid3DFrame(s, delta, frame) && frame.substeps > 1);

    // The first frame: every buffer starts as zeros, the water stands, and the fields are out before the first step.
    auto result = work::addFluid3DStep(builder, fluid, s, stepOf(delta));
    auto list = liberafx::test::checkedSlots(builder.view());
    auto runs = runsOf(list);
    LIBERAFX_CHECK(result.valid == 1 && result.recorded == 1 && result.substeps == frame.substeps && list.readbackCount == 0);
    for (auto index = 0u; index < work::kLbFluid3DFields; ++index)
        LIBERAFX_CHECK(list.resources[index].external == 10 + index && list.resources[index].clear == 1 && list.resources[index].stride == 16 &&
            list.resources[index].count == gpu::fluid3DCellCount(s) * (index == static_cast<std::uint32_t>(gpu::Fluid3DField::Published) ? 2 : 1));
    checkPass(runs[0], {gpu::Fluid3DPass::InitializeWater, gpu::Fluid3DField::None, gpu::Fluid3DField::None, gpu::Fluid3DField::State}, 24, 32, 18);
    checkPass(runs[1], {gpu::Fluid3DPass::Output, gpu::Fluid3DField::Velocity, gpu::Fluid3DField::State, gpu::Fluid3DField::Published}, 24, 32, 18);
    LIBERAFX_CHECK(floatAt(runs[0], 3) == 0 && floatAt(runs[1], 3) == 0);
    checkSteps(runs, 2, s, frame, 0);
    auto plan = gpu::Fluid3DPlan{};
    LIBERAFX_CHECK(gpu::makeFluid3DPlan(s, plan));
    LIBERAFX_CHECK(runs.size() == 2 + std::size_t(plan.count) * frame.substeps);
    LIBERAFX_CHECK(list.repeatCount == 1 && list.dispatchCount == 2 + plan.count); // the list does not grow with the substeps

    // The next frame goes on: nothing is cleared, and the clock too.
    const auto time = fluid.time;
    LIBERAFX_CHECK(time > 0 && fluid.started == 1);
    builder.reset();
    LIBERAFX_CHECK(work::addFluid3DStep(builder, fluid, s, stepOf(delta)).recorded == 1);
    list = liberafx::test::checkedSlots(builder.view());
    for (auto index = 0u; index < list.resourceCount; ++index) LIBERAFX_CHECK(list.resources[index].clear == 0);
    runs = runsOf(list);
    checkSteps(runs, 0, s, frame, time);
    LIBERAFX_CHECK(runs.size() == std::size_t(plan.count) * frame.substeps);

    // One step needs no repeat.
    builder.reset();
    LIBERAFX_CHECK(work::addFluid3DStep(builder, fluid, s, stepOf(gpu::maximumStableFluid3DStep(s) * .5)).substeps == 1);
    LIBERAFX_CHECK(builder.view().repeatCount == 0 && builder.view().dispatchCount == plan.count);

    // No time passes: a fluid that runs does nothing, even if a grid is asked for. One that has not started makes its first fields.
    auto still = stepOf(0);
    still.cpuGrid = still.gpuGrid = 1;
    builder.reset();
    result = work::addFluid3DStep(builder, fluid, s, still);
    LIBERAFX_CHECK(result.valid == 1 && result.recorded == 0 && builder.view().dispatchCount == 0 && builder.view().readbackCount == 0);
    auto fresh = work::Fluid3DWork{};
    builder.reset();
    result = work::addFluid3DStep(builder, fresh, s, stepOf(0));
    LIBERAFX_CHECK(result.recorded == 1 && result.substeps == 0 && builder.view().dispatchCount == 2 && fresh.started == 1 && fresh.time == 0);
    // Only water stands at the start.
    auto smoke = s;
    smoke.model = 0;
    fresh = {};
    builder.reset();
    work::addFluid3DStep(builder, fresh, smoke, stepOf(0));
    LIBERAFX_CHECK(builder.view().dispatchCount == 1 && builder.view().dispatches[0].kernel == static_cast<std::uint32_t>(gpu::Fluid3DPass::Output));

    // What is longer than the steps of a frame may take is counted.
    fresh = {};
    builder.reset();
    LIBERAFX_CHECK(work::addFluid3DStep(builder, fresh, s, stepOf(100)).substeps == s.maximumSubsteps && fresh.discarded > 0);
}

void refusals()
{
    const auto s = water();
    auto builder = work::Builder{};
    const auto refused = [&](const gpu::Fluid3DSettings& settings, const work::Fluid3DStep& step)
    {
        auto fluid = work::Fluid3DWork{};
        const auto result = work::addFluid3DStep(builder, fluid, settings, step);
        LIBERAFX_CHECK(result.valid == 0 && result.recorded == 0 && fluid.started == 0 && fluid.discarded == 0);
        LIBERAFX_CHECK(builder.view().resourceCount == 0 && builder.view().dispatchCount == 0 && builder.view().dataSize == 0);
    };
    auto settings = s;
    settings.width = 0;
    refused(settings, stepOf(.01));
    refused(s, stepOf(-1));
    refused(s, stepOf(std::numeric_limits<double>::quiet_NaN()));
    auto step = stepOf(.01);
    step.domainToEffect[3] = std::numeric_limits<float>::infinity();
    refused(s, step);
    step = stepOf(.01);
    step.sprayCount = 1; // and no sprays
    refused(s, step);
}

void readers()
{
    const auto s = water();
    auto builder = work::Builder{};
    auto fluid = work::Fluid3DWork{};
    work::addFluid3DStep(builder, fluid, s, stepOf(0));
    builder.reset();
    auto step = stepOf(gpu::maximumStableFluid3DStep(s) * .5);
    step.domainToEffect[3] = 5; // x
    step.worldFields = 30;
    step.worldFieldWords = 99;
    step.cells = 31;
    step.cellSlots = 512;
    step.cellSize = .25f;
    step.cellsTag = 7;
    step.cpuGrid = step.gpuGrid = 1;
    step.cpuGridTag = 8;
    step.volumeFields = 40;
    step.volumeHeat = 41;
    LIBERAFX_CHECK(work::addFluid3DStep(builder, fluid, s, step).recorded == 1);
    const auto list = liberafx::test::checkedSlots(builder.view());
    const auto runs = runsOf(list);
    auto plan = gpu::Fluid3DPlan{};
    LIBERAFX_CHECK(gpu::makeFluid3DPlan(s, plan));
    LIBERAFX_CHECK(runs.size() == plan.count + 4u);
    // Column-major in the constants, and the way back.
    LIBERAFX_CHECK(runs[0].buffers[6] == 30 && wordAt(runs[0], 75) == 99 && floatAt(runs[0], 40 + 12) == 5 && floatAt(runs[0], 56 + 12) == -5);

    // Collect into a table that starts as zeros, all of which is read back.
    const auto& collect = runs[plan.count];
    LIBERAFX_CHECK(collect.dispatch->kernel == 10 && collect.buffers[0] == bufferOf(gpu::Fluid3DField::Published));
    LIBERAFX_CHECK(collect.buffers[2] == none && collect.buffers[5] == 31 && collect.dispatch->groups[2] == 5);
    LIBERAFX_CHECK(wordAt(collect, 72) == 512 && floatAt(collect, 73) == .25f && floatAt(collect, 74) == s.publishThreshold && floatAt(collect, 3) == 0);
    LIBERAFX_CHECK(list.readbackCount == 2);
    LIBERAFX_CHECK(list.readbacks[0].tag == 7 && list.readbacks[0].after == plan.count + 1 && list.readbacks[0].bytes == 0);
    LIBERAFX_CHECK(list.resources[list.readbacks[0].resource].external == 31 && list.resources[list.readbacks[0].resource].clear == 1 &&
        list.resources[list.readbacks[0].resource].stride * list.resources[list.readbacks[0].resource].count == (4 + 5 * 512) * 4);

    // The CPU's grid is copied before the GPU's is written over it.
    const auto grid = gpu::kLbFluid3DFieldGrid(s);
    const auto fine = gpu::kLbFluid3DFieldGrid(s, gpu::kLbFluidFieldGpuLimit);
    checkPass(runs[plan.count + 2], gpu::kLbFluid3DFieldGridGpuDispatch, fine.dims[0], fine.dims[1], fine.dims[2]);
    LIBERAFX_CHECK(runs[plan.count + 1].dispatch->kernel == static_cast<std::uint32_t>(gpu::Fluid3DPass::FieldGrid));
    LIBERAFX_CHECK(runs[plan.count + 1].dispatch->groups[0] == (grid.dims[0] + 3) / 4);
    LIBERAFX_CHECK(list.readbacks[1].tag == 8 && list.readbacks[1].after == plan.count + 2);
    LIBERAFX_CHECK(list.readbacks[1].bytes == grid.dims[0] * grid.dims[1] * grid.dims[2] * 16);
    LIBERAFX_CHECK(list.resources[list.readbacks[1].resource].external == bufferOf(gpu::Fluid3DField::Divergence));

    const auto& copy = runs[plan.count + 3];
    LIBERAFX_CHECK(copy.dispatch->module == moduleTexture && copy.dispatch->constantsSize == 16 && wordAt(copy, 0) == 24 && wordAt(copy, 2) == 18);
    LIBERAFX_CHECK(copy.buffers == (std::vector<std::uint32_t>{bufferOf(gpu::Fluid3DField::Published), 40, 41}));
    for (auto index = 0u; index < list.resourceCount; ++index)
        LIBERAFX_CHECK((list.resources[index].kind == work::kLbTexture) == (list.resources[index].external == 40 || list.resources[index].external == 41));

    // A matrix without a volume gives no cells to World Fields (#590).
    step.domainToEffect[0] = 0;
    builder.reset();
    LIBERAFX_CHECK(work::addFluid3DStep(builder, fluid, s, step).valid == 1);
    LIBERAFX_CHECK(floatAt(runsOf(builder.view())[plan.count], 74) == std::numeric_limits<float>::max());
}

// #528 (docs/design/fluid-fill.md): a Field gives a smoke its shape, once before the first step; one that stands still is only that shape.
void shapes()
{
    auto s = gpu::Fluid3DSettings{};
    s.width = s.height = s.depth = 16;
    s.filledBy = 0;
    s.fillAmount = 2;
    s.fillErosion = .5f;
    s.fillErosionSize = .25f;
    LIBERAFX_CHECK(gpu::validFluid3DSettings(s));
    const auto fill = gpu::Fluid3DDispatch{gpu::Fluid3DPass::Fill, gpu::Fluid3DField::None, gpu::Fluid3DField::None, gpu::Fluid3DField::State};
    const auto output = gpu::Fluid3DDispatch{gpu::Fluid3DPass::Output, gpu::Fluid3DField::Velocity, gpu::Fluid3DField::State, gpu::Fluid3DField::Published};
    auto plan = gpu::Fluid3DPlan{};
    LIBERAFX_CHECK(gpu::makeFluid3DPlan(s, plan));
    auto builder = work::Builder{};
    auto fluid = work::Fluid3DWork{};
    auto step = stepOf(gpu::maximumStableFluid3DStep(s) * .5);

    // Without words there is no shape yet, and the smoke runs. The first frame that has them fills it, and no other.
    LIBERAFX_CHECK(work::addFluid3DStep(builder, fluid, s, step).recorded == 1 && builder.view().dispatchCount == 1 + plan.count && fluid.filled == 0);
    step.worldFields = 30;
    step.worldFieldWords = 99;
    builder.reset();
    LIBERAFX_CHECK(work::addFluid3DStep(builder, fluid, s, step).recorded == 1 && fluid.filled == 1);
    auto runs = runsOf(builder.view());
    LIBERAFX_CHECK(runs.size() == 2 + plan.count);
    checkPass(runs[0], fill, 16, 16, 16);
    checkPass(runs[1], output, 16, 16, 16);
    LIBERAFX_CHECK(runs[0].buffers[6] == 30 && wordAt(runs[0], 75) == 99);
    LIBERAFX_CHECK(floatAt(runs[0], 36) == 1 && floatAt(runs[0], 37) == 2 && floatAt(runs[0], 38) == .5f && floatAt(runs[0], 39) == .25f);
    builder.reset();
    work::addFluid3DStep(builder, fluid, s, step);
    LIBERAFX_CHECK(builder.view().dispatchCount == plan.count);

    // Still: the shape, and nothing moves, however long the frame is. The engine asks fluid3DNeedsStep before it makes another list.
    s.still = 1;
    LIBERAFX_CHECK(gpu::validFluid3DSettings(s));
    step.volumeFields = 40;
    step.volumeHeat = 41;
    step.delta = 100;
    fluid = {};
    for (auto frame = 0; frame < 2; ++frame)
    {
        builder.reset();
        const auto result = work::addFluid3DStep(builder, fluid, s, step);
        LIBERAFX_CHECK(result.valid == 1 && result.recorded == 1 && result.substeps == 0 && fluid.time == 0 && fluid.discarded == 0);
        runs = runsOf(builder.view());
        LIBERAFX_CHECK(runs.size() == 3 && runs[2].dispatch->module == moduleTexture);
        checkPass(runs[0], fill, 16, 16, 16);
        checkPass(runs[1], output, 16, 16, 16);
    }
}

void spray()
{
    const auto s = water();
    auto builder = work::Builder{};
    auto fluid = work::Fluid3DWork{};
    auto sprays = std::vector<work::Fluid3DSpray>(2);
    sprays[0].records = 50;
    sprays[1].records = 51;
    sprays[1].events.set = 3;
    const auto delta = gpu::longestFluid3DStep(s) * 2.5;
    auto step = stepOf(delta);
    step.seed = 77;
    step.sprays = sprays.data();
    step.sprayCount = 2;
    auto frame = gpu::Fluid3DFrame{};
    LIBERAFX_CHECK(gpu::makeFluid3DFrame(s, delta, frame));
    const auto blocks = gpu::fluid3DEventBlocks(s);
    // The last two runs are the sprays, for the time of the frame's steps; seconds 0 clears.
    const auto checkSprays = [&](double seconds, std::uint32_t stepped)
    {
        const auto runs = runsOf(builder.view());
        LIBERAFX_CHECK(runs.size() >= 2);
        for (auto index = 0u; index < 2; ++index)
        {
            const auto& run = runs[runs.size() - 2 + index];
            auto expected = gpu::Fluid3DEventConstants{};
            LIBERAFX_CHECK(gpu::makeFluid3DEvents(s, sprays[index].events, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, seconds, 77, stepped, expected));
            LIBERAFX_CHECK(run.dispatch->module == moduleSpray && run.dispatch->constantsSize == 128 && std::memcmp(run.constants, &expected, 128) == 0);
            LIBERAFX_CHECK(run.buffers == (std::vector<std::uint32_t>{bufferOf(gpu::Fluid3DField::Published), 50 + index}));
            for (auto axis = 0; axis < 3; ++axis) LIBERAFX_CHECK(run.dispatch->groups[axis] == (blocks[std::size_t(axis)] + 3) / 4);
        }
        return runs.size();
    };
    const auto seconds = static_cast<double>(frame.stepDelta) * frame.substeps;
    work::addFluid3DStep(builder, fluid, s, step);
    checkSprays(seconds, 0);
    builder.reset();
    work::addFluid3DStep(builder, fluid, s, step);
    checkSprays(seconds, 1);

    // A pause clears the points once.
    step.delta = 0;
    builder.reset();
    LIBERAFX_CHECK(work::addFluid3DStep(builder, fluid, s, step).recorded == 0);
    LIBERAFX_CHECK(checkSprays(0, 2) == 2);
    builder.reset();
    work::addFluid3DStep(builder, fluid, s, step);
    LIBERAFX_CHECK(builder.view().dispatchCount == 0);

    // A stop clears too, and the next step starts anew.
    step.delta = delta;
    builder.reset();
    work::addFluid3DStep(builder, fluid, s, step);
    builder.reset();
    work::addFluid3DStop(builder, fluid, s, step);
    LIBERAFX_CHECK(checkSprays(0, 3) == 2 && fluid.started == 0 && fluid.time == 0);
    builder.reset();
    work::addFluid3DStop(builder, fluid, s, step);
    LIBERAFX_CHECK(builder.view().dispatchCount == 0);
}

// The light grid: Embers only for a fire that lights its smoke, and no texture that one dispatch reads and writes.
void light()
{
    auto s = gpu::Fluid3DSettings{};
    s.model = 1;
    s.light.source = 1;
    s.light.fireStrength = 1;
    const double box[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (const auto fire : {true, false})
    {
        if (!fire) s.light.fireStrength = 0;
        auto plan = gpu::Fluid3DLightPlan{};
        LIBERAFX_CHECK(gpu::updateFluid3DLight(s, gpu::Fluid3DSceneLight{}, box, plan) && (plan.embers != 0) == fire);
        for (const auto unwritten : {25u, none})
        {
            auto textures = work::Fluid3DLightTextures{};
            textures.fields = 20;
            textures.heat = 21;
            textures.embers = fire ? 22 : none;
            textures.grid = 23;
            textures.unread = 24;
            textures.unwritten = unwritten;
            auto builder = work::Builder{};
            LIBERAFX_CHECK(work::addFluid3DLight(builder, plan, textures));
            const auto list = liberafx::test::checkedSlots(builder.view());
            LIBERAFX_CHECK(list.dispatchCount == (fire ? 2u : 1u));
            for (auto index = 0u; index < list.resourceCount; ++index) LIBERAFX_CHECK(list.resources[index].kind == work::kLbTexture);
            for (auto index = 0u; index < list.dispatchCount; ++index)
            {
                const auto& dispatch = list.dispatches[index];
                const auto embers = fire && index == 0;
                LIBERAFX_CHECK(dispatch.module == static_cast<std::uint32_t>(work::Module::Fluid3DLight) && dispatch.kernel == (embers ? 0u : 1u));
                LIBERAFX_CHECK(index == 0 || dispatch.step != list.dispatches[index - 1].step); // Light reads what Embers wrote
                LIBERAFX_CHECK(dispatch.constantsSize == 112 && std::memcmp(list.data + dispatch.constants, plan.grid.data(), 112) == 0);
                for (auto axis = 0; axis < 3; ++axis) LIBERAFX_CHECK(dispatch.groups[axis] == (plan.cells[axis] + 3) / 4);
                auto bound = std::vector<std::uint32_t>{};
                for (auto slot = 0u; slot < 6; ++slot)
                {
                    const auto resource = list.bindings[dispatch.bindings + slot];
                    bound.push_back(resource == none ? none : list.resources[resource].external);
                }
                LIBERAFX_CHECK(bound == (embers ? std::vector<std::uint32_t>{20, 21, 24, none, 22, unwritten}
                    : std::vector<std::uint32_t>{20, 21, fire ? 22u : 24u, none, unwritten, 23}));
            }
        }
        // With lights of Light Renderers: the other module, the same textures, and the lights behind the constants.
        auto reach = liberafx::draw::BoxLights{};
        reach.count = 1;
        reach.places[0] = {1, 2, 3, 4};
        reach.colors[0] = {5, 6, 7, 0};
        s.light.effectLights = 1;
        LIBERAFX_CHECK(gpu::updateFluid3DLight(s, gpu::Fluid3DSceneLight{}, box, plan, &reach) && plan.lights == 1);
        s.light.effectLights = 0;
        auto lit = work::Builder{};
        auto given = work::Fluid3DLightTextures{};
        given.fields = 20;
        given.heat = 21;
        given.embers = fire ? 22 : none;
        given.grid = 23;
        given.unread = 24;
        LIBERAFX_CHECK(work::addFluid3DLight(lit, plan, given));
        const auto several = liberafx::test::checkedSlots(lit.view());
        LIBERAFX_CHECK(several.dispatchCount == (fire ? 2u : 1u));
        for (auto index = 0u; index < several.dispatchCount; ++index)
        {
            const auto& dispatch = several.dispatches[index];
            LIBERAFX_CHECK(dispatch.module == static_cast<std::uint32_t>(work::Module::Fluid3DLightPoints) && dispatch.constantsSize == 240);
            LIBERAFX_CHECK(std::memcmp(several.data + dispatch.constants, plan.grid.data(), 112) == 0);
            LIBERAFX_CHECK(std::memcmp(several.data + dispatch.constants + 112, plan.points.data(), 128) == 0);
        }
        if (!fire) continue;
        auto builder = work::Builder{};
        LIBERAFX_CHECK(!work::addFluid3DLight(builder, plan, {}) && builder.view().resourceCount == 0); // no texture for its embers
        LIBERAFX_CHECK(!work::addFluid3DLight(builder, {}, {}) && builder.view().resourceCount == 0);   // not lit
    }
}

} // namespace

int main()
{
    frames();
    refusals();
    readers();
    shapes();
    spray();
    light();
    std::printf("Fluid 3D work lists: ok\n");
    return 0;
}
