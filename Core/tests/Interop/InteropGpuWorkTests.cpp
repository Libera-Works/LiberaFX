// #574 the GPU work lists through the C ABI (liberafx/GpuWork.h): one call for several systems, the owner of each buffer, no allocation in a
// steady frame, and the errors. What a sort's list holds is checked in tests/Gpu/GpuWorkTests.cpp.
#include "../TestCheck.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Fields/LbFluid3D.h"
#include "liberafx/engine/Fields/LbFluid3DEvents.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

auto sortOf(uint32_t owner, uint32_t count) -> LiberaGpuWorkSort
{
    auto sort = LiberaGpuWorkSort{};
    sort.structSize = sizeof sort;
    sort.owner = owner;
    sort.particles = owner * 2;
    sort.outputs = owner * 2 + 1;
    sort.count = count;
    sort.particleLayout = 67;
    sort.outputStride = 9;
    sort.mode = 1;
    sort.view[0] = sort.view[5] = sort.view[10] = sort.view[15] = 1;
    return sort;
}

// Every external buffer is one of the first `given`, which the caller has.
auto externalsKnown(const LiberaGpuWorkList& list, uint32_t given) -> bool
{
    for (auto index = 0u; index < list.resourceCount; ++index)
        if (list.resources[index].external != LIBERA_GPU_WORK_UNBOUND && list.resources[index].external >= given) return false;
    return true;
}

template <class C, class Core>
auto settingsOf(const Core& core) -> C
{
    auto out = C{};
    out.structSize = sizeof out;
    std::memcpy(&out.version, &core, sizeof core); // LbInteropFluid.cpp checks the layout
    std::memset(out.reserved0, 0, sizeof out.reserved0); // padding in Core
    return out;
}

// The passes of a step, in every round, with Core's constants for its time.
template <class Plan, class Constants>
void checkRounds(const LiberaGpuWorkList& list, const Plan& plan, uint32_t substeps, float stepDelta, std::size_t compared, Constants constantsAt)
{
    LIBERAFX_CHECK(list.repeatCount == 1 && list.repeats[0].rounds == substeps && list.repeats[0].count == plan.count);
    auto time = 0.0;
    for (auto round = 0u; round < substeps; ++round, time += stepDelta)
    {
        const auto expected = constantsAt(time);
        for (auto index = 0u; index < plan.count; ++index)
        {
            const auto& dispatch = list.dispatches[list.repeats[0].first + index];
            LIBERAFX_CHECK(dispatch.kernel == static_cast<uint32_t>(plan.passes[index].pass));
            LIBERAFX_CHECK(std::memcmp(list.data + dispatch.constants + round * list.repeats[0].constantsStride, &expected, compared) == 0);
        }
    }
}

// The settings of a fluid, with its forces, give through C the passes, substeps and constants that Core plans, and what Core refuses is refused.
void fluid3DAsCore(LiberaGpuWorkHandle work)
{
    namespace gpu = liberafx::gpu;
    auto native = gpu::Fluid3DSettings{};
    native.model = 2; // water
    native.forceCount = 2;
    native.forces[1].inputA = 1;
    auto settings = settingsOf<LiberaFluid3DSettings>(native);
    auto state = LiberaGpuWorkFluid3DState{};
    const LiberaGpuWorkFluid3DSpray sprays[2] = {{2, 5000, 1.25f, 1, 9}, {3, 5000, 0, 0, 10}}; // the second: From speed 0, which nobody can use
    auto fluid = LiberaGpuWorkFluid3D{};
    fluid.structSize = sizeof fluid;
    fluid.settings = &settings;
    fluid.state = &state;
    fluid.sprays = sprays;
    fluid.sprayCount = 2;
    fluid.seed = 7;
    fluid.delta = 1.0 / 30;
    for (auto axis = 0; axis < 4; ++axis) fluid.domainToEffect[axis * 5] = 1;
    for (auto axis = 0; axis < 3; ++axis) fluid.domainToEffect[axis * 4 + 3] = 3.0f + axis;
    const auto columns = std::array<float, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 3, 4, 5, 1};
    for (auto field = 0u; field < 8; ++field) fluid.fields[field] = field;
    fluid.nodes = 8;
    fluid.worldFields = fluid.cells = fluid.volumeFields = fluid.volumeHeat = LIBERA_GPU_WORK_UNBOUND;
    auto inputs = LiberaGpuWorkInputs{};
    inputs.structSize = sizeof inputs;
    inputs.fluid3DCount = 1;
    inputs.fluid3Ds = &fluid;
    auto list = LiberaGpuWorkList{};
    list.structSize = sizeof list;

    auto plan = gpu::Fluid3DPlan{};
    auto frame = gpu::Fluid3DFrame{};
    LIBERAFX_CHECK(gpu::makeFluid3DPlan(native, plan) && gpu::makeFluid3DFrame(native, fluid.delta, frame) && frame.substeps > 1);
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && fluid.valid == 1);
    LIBERAFX_CHECK(fluid.substeps == frame.substeps && state.discarded == frame.discardedDelta);
    checkRounds(list, plan, frame.substeps, frame.stepDelta, sizeof(gpu::Fluid3DConstants), [&](double time) {
        auto constants = gpu::makeFluid3DConstants(native, frame.stepDelta, time);
        gpu::setFluid3DDomainToEffect(constants, columns);
        return constants;
    });

    // #399: the spray, one thread for each block of cells. No time clears it. GpuWorkFluidTests.cpp compares every byte.
    const auto checkSpray = [&](bool throws) {
        const auto& spray = list.dispatches[list.dispatchCount - 1];
        auto constants = gpu::Fluid3DEventConstants{};
        LIBERAFX_CHECK(spray.module == LIBERA_GPU_WORK_MODULE_FLUID3D_SURFACE_EVENTS && spray.constantsSize == sizeof constants);
        std::memcpy(&constants, list.data + spray.constants, sizeof constants);
        LIBERAFX_CHECK(std::memcmp(&constants, columns.data(), sizeof columns) == 0 && (constants.rule[0] > 0) == throws && constants.rule[2] == 1);
        LIBERAFX_CHECK(constants.cells[0] == native.width && constants.cells[1] == native.height && constants.cells[2] == native.depth);
        const auto blocks = gpu::fluid3DEventBlocks(native);
        for (auto axis = 0u; axis < 3; ++axis) LIBERAFX_CHECK(spray.groups[axis] == (blocks[axis] + 3) / 4 && blocks[axis] > 0);
    };
    LIBERAFX_CHECK(list.dispatchCount == list.repeats[0].first + plan.count + 1); // one spray, not two
    checkSpray(true);
    fluid.delta = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 1);
    checkSpray(false);

    const auto refused = [&](const LiberaFluid3DSettings& bad) {
        fluid.settings = &bad;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && fluid.valid == 0 && list.dispatchCount == 0 && list.resourceCount == 0);
    };
    fluid.delta = 0.03;
    auto bad = settings;
    bad.sourceEnabled = 2;
    refused(bad);
    bad = settings;
    bad.sourceSetsSpeed = 2;
    refused(bad);
    bad = settings;
    bad.structSize = 8;
    refused(bad);
}

void fluid2DAsCore(LiberaGpuWorkHandle work)
{
    namespace gpu = liberafx::gpu;
    auto native = gpu::Fluid2DSettings{};
    native.forceCount = 1;
    native.forces[0].kind = 1;
    native.pushedBy = 2;
    auto settings = settingsOf<LiberaFluid2DSettings>(native);
    auto state = LiberaGpuWorkFluid2DState{};
    auto fluid = LiberaGpuWorkFluid2D{};
    fluid.structSize = sizeof fluid;
    fluid.settings = &settings;
    fluid.state = &state;
    fluid.delta = 0.1;
    for (auto axis = 0; axis < 4; ++axis) fluid.domainToEffect[axis * 5] = 1;
    for (auto axis = 0; axis < 3; ++axis) fluid.domainToEffect[axis * 4 + 3] = 2.0f + axis;
    for (auto field = 0u; field < 7; ++field) fluid.fields[field] = field;
    fluid.dye = 7;
    fluid.raw = 8;
    fluid.color = 9;
    fluid.worldFields = fluid.sourceMap = LIBERA_GPU_WORK_UNBOUND;
    auto inputs = LiberaGpuWorkInputs{};
    inputs.structSize = sizeof inputs;
    inputs.fluid2DCount = 1;
    inputs.fluid2Ds = &fluid;
    auto list = LiberaGpuWorkList{};
    list.structSize = sizeof list;

    auto plan = gpu::Fluid2DPlan{};
    auto frame = gpu::Fluid2DFrame{};
    LIBERAFX_CHECK(gpu::makeFluid2DPlan(native, plan) && gpu::makeFluid2DFrame(native, fluid.delta, frame) && frame.substeps > 1);
    LIBERAFX_CHECK(plan.passes[0].pass == gpu::Fluid2DPass::AdvectVelocity && plan.passes[plan.count - 1].pass == gpu::Fluid2DPass::RenderColor);
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && fluid.valid == 1);
    LIBERAFX_CHECK(fluid.substeps == frame.substeps && state.discarded == frame.discardedDelta);
    checkRounds(list, plan, frame.substeps, frame.stepDelta, offsetof(gpu::Fluid2DUniforms, padding), [&](double time) {
        auto constants = gpu::makeFluid2DUniforms(native, frame.stepDelta, time);
        const double columns[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 2, 3, 4, 1};
        LIBERAFX_CHECK(gpu::setFluid2DDomainToEffect(constants, columns) && constants.placement[0][3] == 2);
        LIBERAFX_CHECK(constants.forceNodes[0][2] == 3); // the node of the Field that pushes it
        return constants;
    });

    const auto refused = [&](const LiberaFluid2DSettings& bad) {
        fluid.settings = &bad;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && fluid.valid == 0 && list.dispatchCount == 0 && list.resourceCount == 0);
    };
    auto bad = settings;
    bad.width = 4;
    refused(bad);
    bad = settings;
    bad.sourceEnabled = 2;
    refused(bad);
    bad = settings;
    bad.sourceSetsSpeed = 2;
    refused(bad);
    bad = settings;
    bad.structSize = 8;
    refused(bad);
}

} // namespace

// liberafx/GpuPool.h; the rules themselves are in GpuPoolTests.cpp.
// #574 the births of a system through the C ABI: a record of zeros is one that has not stepped.
static void births()
{
    auto clock = LiberaGpuSpawnClock{};
    auto step = LiberaGpuSpawnStep{};
    LIBERAFX_CHECK(libera_gpu_spawn_clock_runs(&clock, 0) == 1);
    LIBERAFX_CHECK(libera_gpu_spawn_clock_add_burst(&clock, 2, 4) == LIBERA_OK);
    LIBERAFX_CHECK(libera_gpu_spawn_clock_step(&clock, 4, 1.5, 1, &step) == LIBERA_OK);
    LIBERAFX_CHECK(step.start == 0 && step.count == 3 && step.bornBefore == 0 && step.frame == 0 && step.constraintTotal == 3);
    LIBERAFX_CHECK(libera_gpu_spawn_clock_runs(&clock, 0) == 0 && libera_gpu_spawn_clock_runs(&clock, 0.01) == 1);
    LIBERAFX_CHECK(libera_gpu_spawn_clock_step(&clock, 4, -1, 1, &step) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_gpu_spawn_clock_step(&clock, 4, 1.5, 1, &step) == LIBERA_OK);
    LIBERAFX_CHECK(step.start == 3 && step.count == 2 && step.bornBefore == 3 && step.frame == 1); // the fraction was kept
    LIBERAFX_CHECK(libera_gpu_spawn_clock_place(&clock, 4, 5, 1, &step) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_gpu_spawn_clock_place(&clock, 4, 2, 1, &step) == LIBERA_OK && step.start == 2 && step.bornBefore == 5);
    LIBERAFX_CHECK(libera_gpu_spawn_clock_add_burst(&clock, 1, 4) == LIBERA_OK && libera_gpu_spawn_clock_clear_burst(&clock) == LIBERA_OK);
    LIBERAFX_CHECK(libera_gpu_spawn_clock_stop(&clock) == LIBERA_OK && libera_gpu_spawn_clock_runs(&clock, 0) == 0);
    LIBERAFX_CHECK(libera_gpu_spawn_clock_step(&clock, 4, 0, 1, &step) == LIBERA_OK && step.start == 0 && step.count == 0 && step.bornBefore == 6);
    LIBERAFX_CHECK(libera_gpu_spawn_clock_stop(nullptr) == LIBERA_INVALID_ARGUMENT);
}

static void pools()
{
    auto handle = LiberaGpuPoolsHandle{};
    LIBERAFX_CHECK(libera_gpu_pools_create(&handle) == LIBERA_OK && libera_gpu_pools_create(nullptr) == LIBERA_INVALID_ARGUMENT);
    const std::uint32_t kernel[] = {1, 2, 3}, changed[] = {1, 2, 4};
    auto packets = LiberaGpuPoolPacket{kernel, sizeof(kernel)};
    auto program = LiberaGpuPoolProgram{sizeof(LiberaGpuPoolProgram), 256, 67, 8, &packets, 1};
    LiberaGpuPoolSlot first{}, second{}, other{}, none{};
    LIBERAFX_CHECK(libera_gpu_pools_take(handle, &program, &first) == LIBERA_OK && first.newChunk == 1 && first.slot == 0 && first.slots > 1);
    LIBERAFX_CHECK(libera_gpu_pools_take(handle, &program, &second) == LIBERA_OK && second.newChunk == 0 && second.slot == 1 &&
        second.chunk == first.chunk && second.slots == first.slots);
    packets.data = changed;
    LIBERAFX_CHECK(libera_gpu_pools_take(handle, &program, &other) == LIBERA_OK && other.pool != first.pool && other.chunk != first.chunk);
    auto totals = LiberaGpuPoolTotals{sizeof(LiberaGpuPoolTotals)};
    LIBERAFX_CHECK(libera_gpu_pools_totals(handle, &totals) == LIBERA_OK && totals.pools == 2 && totals.chunks == 2 && totals.usedSlots == 3 &&
        totals.slots == 2u * first.slots && totals.allocations == 2 && totals.waiting == 0 && totals.usedBytes == 3 * (totals.bytes / totals.slots));
    LIBERAFX_CHECK(libera_gpu_pools_drop(handle, &second) == LIBERA_OK && libera_gpu_pools_drop(handle, &other) == LIBERA_OK);
    LIBERAFX_CHECK(libera_gpu_pools_totals(handle, &totals) == LIBERA_OK && totals.pools == 1 && totals.usedSlots == 2 && totals.allocations == 1);

    const uint32_t* freed = nullptr;
    auto count = 0u;
    LIBERAFX_CHECK(libera_gpu_pools_give_back(handle, &first, 1) == LIBERA_OK && libera_gpu_pools_give_back(handle, &first, 1) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_gpu_pools_give_back(handle, &second, 1) == LIBERA_OK && libera_gpu_pools_totals(handle, &totals) == LIBERA_OK && totals.waiting == 1);
    LIBERAFX_CHECK(libera_gpu_pools_trim(handle, 2.9, -1, &freed, &count) == LIBERA_OK && count == 0);
    LIBERAFX_CHECK(libera_gpu_pools_trim(handle, 2.9, 0, &freed, &count) == LIBERA_OK && count == 1 && freed[0] == first.chunk);
    LIBERAFX_CHECK(libera_gpu_pools_totals(handle, &totals) == LIBERA_OK && totals.pools == 0 && totals.bytes == 0 && totals.waiting == 0);

    program.capacity = 0;
    LIBERAFX_CHECK(libera_gpu_pools_take(handle, &program, &none) == LIBERA_OK && none.chunk == LIBERA_GPU_POOL_NONE && none.newChunk == 0);
    LIBERAFX_CHECK(libera_gpu_pools_give_back(handle, &none, 1) == LIBERA_INVALID_ARGUMENT);
    program.structSize = 4;
    LIBERAFX_CHECK(libera_gpu_pools_take(handle, &program, &none) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_gpu_pools_release(handle) == LIBERA_OK && libera_gpu_pools_release(handle) == LIBERA_INVALID_HANDLE);
    LIBERAFX_CHECK(libera_gpu_pools_give_back(handle, &first, 1) == LIBERA_INVALID_HANDLE);
}

int main()
{
    LIBERAFX_CHECK(libera_gpu_work_create(nullptr) == LIBERA_INVALID_ARGUMENT);
    auto work = LiberaGpuWorkHandle{};
    LIBERAFX_CHECK(libera_gpu_work_create(&work) == LIBERA_OK && work != 0);
    fluid3DAsCore(work);
    fluid2DAsCore(work);

    // An exact sort, nothing to sort, and one by cells.
    LiberaGpuWorkSort sorts[3] = {sortOf(0, 200), sortOf(1, 1), sortOf(2, 1000)};
    sorts[2].method = 1;
    sorts[2].resolution = 4;
    sorts[2].hasBox = 1;
    for (auto& half : sorts[2].boxExtent) half = 2;
    auto inputs = LiberaGpuWorkInputs{};
    inputs.structSize = sizeof inputs;
    inputs.sortCount = 3;
    inputs.sorts = sorts;
    auto list = LiberaGpuWorkList{};
    list.structSize = sizeof list;
    for (const auto layout : {0u, 33u, 66u, 195u, 256u, 512u + 67u}) // no particle has these rows
    {
        sorts[1].particleLayout = layout;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT && list.dispatchCount == 0);
    }
    sorts[1].particleLayout = 256 + 131; // uploaded CPU particles
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK);
    LIBERAFX_CHECK(list.dispatchCount == 37 + 5 && list.resourceCount == 3 + 6);
    LIBERAFX_CHECK(sorts[1].order == LIBERA_GPU_WORK_UNBOUND);
    for (auto index = 0u; index < list.resourceCount; ++index)
    {
        const auto& resource = list.resources[index];
        const auto owner = index < 3 ? 0u : 2u;
        LIBERAFX_CHECK(resource.owner == owner && resource.module == LIBERA_GPU_WORK_MODULE_PARTICLE_SORT);
        LIBERAFX_CHECK(resource.external == LIBERA_GPU_WORK_UNBOUND || resource.external / 2 == owner);
        for (auto other = 0u; other < index; ++other) // one buffer for each name
            LIBERAFX_CHECK(list.resources[other].owner != owner || list.resources[other].slot != resource.slot);
    }
    LIBERAFX_CHECK(list.resources[sorts[0].order].count == 256 && list.resources[sorts[2].order].count == 1024);
    for (auto index = 0u; index < list.dispatchCount; ++index)
    {
        const auto& dispatch = list.dispatches[index];
        LIBERAFX_CHECK(dispatch.step == (index < 37 ? index : index - 37));
        for (auto slot = 0u; slot < 6; ++slot)
        {
            const auto resource = list.bindings[dispatch.bindings + slot];
            LIBERAFX_CHECK(resource == LIBERA_GPU_WORK_UNBOUND || list.resources[resource].owner == (index < 37 ? 0u : 2u));
        }
    }

    // The same frame again: the same memory, so nothing was allocated.
    const auto before = list;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK);
    LIBERAFX_CHECK(std::memcmp(&before, &list, sizeof list) == 0);

    // A sprite and a model on those sorts, and the parameters of the sprite: all in one list, after the sorts.
    LiberaGpuWorkInstances instances[2] = {};
    for (auto index = 0u; index < 2; ++index)
    {
        auto& item = instances[index];
        item.structSize = sizeof item;
        item.owner = index;
        item.model = index;
        item.sort = index;
        item.particles = index * 2;
        item.outputs = index * 2 + 1;
        item.instances = 6 + index;
        item.timeline = item.groups = LIBERA_GPU_WORK_UNBOUND;
        item.count = index == 0 ? 200 : 1;
        item.outputStride = 9;
        item.particleLayout = 67;
        item.size = 3;
        item.parts = 2 - index;
    }
    auto block = LiberaMaterialParameterBlock{};
    block.channel = 40;
    block.offset = 5;
    auto parameters = LiberaGpuWorkParameters{};
    parameters.structSize = sizeof parameters;
    parameters.outputs = 1;
    parameters.groups = LIBERA_GPU_WORK_UNBOUND;
    parameters.blockCount = 1;
    parameters.blocks = &block;
    parameters.pass.structSize = sizeof parameters.pass;
    parameters.pass.particles = 200;
    parameters.pass.outputStride = 9;
    parameters.pass.parts = 2;
    parameters.pass.colorOffset = -1;
    inputs.instancesCount = 2;
    inputs.instances = instances;
    inputs.parametersCount = 1;
    inputs.parameters = &parameters;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 42 + 3);
    LIBERAFX_CHECK(list.repeatCount == 0 && list.readbackCount == 0);
    const auto& sprite = list.dispatches[42];
    const auto& model = list.dispatches[43];
    const auto& values = list.dispatches[44];
    LIBERAFX_CHECK(sprite.module == LIBERA_GPU_WORK_MODULE_SPRITE_INSTANCES && model.module == LIBERA_GPU_WORK_MODULE_MODEL_INSTANCES &&
        values.module == LIBERA_GPU_WORK_MODULE_INSTANCE_PARAMETERS);
    LIBERAFX_CHECK(sprite.groups[0] == 7 && model.groups[0] == 1 && values.groups[0] == 7);
    LIBERAFX_CHECK(list.bindings[sprite.bindings + 5] == sorts[0].order && list.bindings[values.bindings + 1] == sorts[0].order);
    LIBERAFX_CHECK(list.bindings[sprite.bindings + 4] == instances[0].channels && list.resources[instances[0].channels].count == 1600);
    LIBERAFX_CHECK(list.bindings[sprite.bindings + 6] == instances[0].drawnSlots && list.resources[instances[0].drawnSlots].count == 400);
    LIBERAFX_CHECK(list.resources[parameters.channels].count == 400 && list.resources[parameters.channels].owner == 0);
    // The sort of the model had nothing to do: a table of one entry, which the kernel is told not to read.
    const auto& table = list.resources[list.bindings[model.bindings + 3]];
    LIBERAFX_CHECK(table.external == LIBERA_GPU_WORK_UNBOUND && table.count == 1 && table.owner == 1);
    LIBERAFX_CHECK(instances[1].channels == LIBERA_GPU_WORK_UNBOUND);
    const auto word = [&](const LiberaGpuWorkDispatch& dispatch, std::uint32_t index) {
        auto value = std::uint32_t{};
        std::memcpy(&value, list.data + dispatch.constants + index * 4, 4);
        return value;
    };
    LIBERAFX_CHECK(word(sprite, 15) == 1 && word(model, 10) == 0); // sorted
    const auto full = list;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && std::memcmp(&full, &list, sizeof list) == 0);
    instances[0].sort = 3;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT && list.dispatchCount == 0);
    instances[0].sort = LIBERA_GPU_WORK_UNBOUND;
    parameters.blockCount = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT && list.dispatchCount == 0);
    inputs.instancesCount = inputs.parametersCount = 0;

    // The Render Graphs of two renderers, one of them a batch, before a sort and instances that read their rows.
    LiberaGpuWorkGraph graphs[2] = {};
    for (auto index = 0u; index < 2; ++index)
    {
        auto& graph = graphs[index];
        graph.structSize = sizeof graph;
        graph.owner = index;
        graph.particles = index * 2;
        graph.program = 8;
        graph.segments = graph.segmentOf = LIBERA_GPU_WORK_UNBOUND;
        graph.count = 200;
        graph.particleLayout = 67;
        graph.outputStride = 9;
        graph.registers = 5;
        graph.qualityTier = 3;
        graph.time = 2;
    }
    graphs[1].segments = 9;
    graphs[1].segmentOf = 10;
    inputs.graphCount = 2;
    inputs.graphs = graphs;
    inputs.sortCount = inputs.instancesCount = 1;
    sorts[0].outputs = instances[0].outputs = LIBERA_GPU_WORK_ROWS_OF | 0u;
    instances[0].sort = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 2 + 37 + 1);
    const auto& alone = list.dispatches[0];
    const auto& batch = list.dispatches[1];
    LIBERAFX_CHECK(alone.module == LIBERA_GPU_WORK_MODULE_RENDER_GRAPH && batch.module == LIBERA_GPU_WORK_MODULE_RENDER_GRAPH_BATCH);
    LIBERAFX_CHECK(alone.groups[0] == 4 && alone.constantsSize == 208 && batch.constantsSize == 48);
    LIBERAFX_CHECK(list.bindings[alone.bindings + 3] == graphs[0].rows && list.bindings[batch.bindings + 3] == graphs[1].rows);
    LIBERAFX_CHECK(list.resources[graphs[0].rows].count == 1800 && list.resources[graphs[1].rows].owner == 1);
    LIBERAFX_CHECK(list.resources[list.bindings[alone.bindings + 2]].count == 1000);
    LIBERAFX_CHECK(list.resources[list.bindings[batch.bindings + 5]].external == 10);
    LIBERAFX_CHECK(externalsKnown(list, 11));
    for (auto index = 2u; index < 40; ++index) // each pass of the sort, and the instances
        LIBERAFX_CHECK(list.bindings[list.dispatches[index].bindings + 1] == graphs[0].rows);
    LIBERAFX_CHECK(word(alone, 0) == 200 && word(alone, 1) == 9 && word(alone, 36) == 3);
    const auto graphed = list;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && std::memcmp(&graphed, &list, sizeof list) == 0);
    // Rows of a graph that is not there, or that wrote none; half a batch; a program without registers.
    instances[0].outputs = LIBERA_GPU_WORK_ROWS_OF | 2u;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    instances[0].outputs = LIBERA_GPU_WORK_UNBOUND;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    instances[0].outputs = LIBERA_GPU_WORK_ROWS_OF | 0u;
    graphs[0].registers = 0xffffffffu;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT && graphs[0].rows == LIBERA_GPU_WORK_UNBOUND);
    graphs[0].registers = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    graphs[0].registers = 5;
    graphs[1].segmentOf = LIBERA_GPU_WORK_UNBOUND;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT && list.dispatchCount == 0);
    graphs[1].segmentOf = 10;
    inputs.instancesCount = inputs.sortCount = 0;

    // A blend before the graphs; metaballs from a graph's rows, a box of instances and one of strips, and a reach with World Offset after them.
    auto blend = LiberaGpuWorkBlend{sizeof(LiberaGpuWorkBlend), 0, 1, 2, 3, 200, 64, 196, 0.25f};
    auto metaballs = LiberaGpuWorkMetaballs{};
    metaballs.structSize = sizeof metaballs;
    metaballs.particles = 3;
    metaballs.particleLayout = 67;
    metaballs.outputs = LIBERA_GPU_WORK_ROWS_OF | 0u;
    metaballs.triangleTable = 4;
    metaballs.count = 200;
    metaballs.outputStride = 9;
    metaballs.maxGridResolution = 16;
    metaballs.maxVertices = 300;
    LiberaGpuWorkBox boxes[2] = {};
    for (auto& box : boxes)
    {
        box.structSize = sizeof box;
        box.instances = 5;
        box.count = 100;
    }
    boxes[1].owner = 1;
    boxes[1].instances = LIBERA_GPU_WORK_UNBOUND;
    boxes[1].halfWidth = 2;
    auto reach = LiberaGpuWorkReach{};
    reach.structSize = sizeof reach;
    reach.instances = 5;
    reach.outputs = LIBERA_GPU_WORK_ROWS_OF | 1u;
    reach.count = 400;
    reach.particles = 200;
    inputs.blendCount = inputs.metaballsCount = inputs.reachCount = 1;
    inputs.boxCount = 2;
    inputs.blends = &blend;
    inputs.metaballs = &metaballs;
    inputs.boxes = boxes;
    inputs.reaches = &reach;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 1 + 2 + 7 + 2 + 2);
    LIBERAFX_CHECK(externalsKnown(list, 11));
    LIBERAFX_CHECK(list.dispatches[0].module == LIBERA_GPU_WORK_MODULE_PARTICLE_BLEND && word(list.dispatches[0], 0) == 200 && word(list.dispatches[0], 2) == 64);
    LIBERAFX_CHECK(list.dispatches[3].module == LIBERA_GPU_WORK_MODULE_METABALL && list.bindings[list.dispatches[3].bindings + 1] == graphs[0].rows);
    LIBERAFX_CHECK(list.resources[metaballs.vertices].stride == 64 && list.resources[metaballs.vertices].count == 300 && list.resources[metaballs.drawArgs].count == 4);
    LIBERAFX_CHECK(list.dispatches[10].module == LIBERA_GPU_WORK_MODULE_DRAW_BOX && list.dispatches[11].module == LIBERA_GPU_WORK_MODULE_STRIP_BOX);
    LIBERAFX_CHECK(list.resources[boxes[0].words].clear == 1 && list.resources[boxes[0].words].count == 6 && list.resources[boxes[1].words].owner == 1);
    LIBERAFX_CHECK(list.dispatches[12].module == LIBERA_GPU_WORK_MODULE_REACH && list.dispatches[12].groups[0] == 7 && list.dispatches[13].groups[0] == 4);
    LIBERAFX_CHECK(list.bindings[list.dispatches[13].bindings + 2] == graphs[1].rows && list.resources[reach.words].count == 2);
    LIBERAFX_CHECK(list.dispatches[4].kernel == 1 && list.dispatches[7].kernel == 4);
    metaballs.shape = 9; // #489: boxes, capsules and rings
    metaballs.outputStride = 23;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatches[4].kernel == 7 && list.dispatches[7].kernel == 8);
    LIBERAFX_CHECK(word(list.dispatches[7], 24) == 9);
    metaballs.shape = 0;
    metaballs.outputStride = 9;
    reach.outputs = LIBERA_GPU_WORK_UNBOUND;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 13);
    reach.outputs = LIBERA_GPU_WORK_ROWS_OF | 2u;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    inputs.reachCount = 0;
    LiberaGpuWorkMirrored models[2] = {};
    for (auto& item : models)
    {
        item.structSize = sizeof item;
        item.instances = 5;
        item.mirrored = LIBERA_GPU_WORK_UNBOUND;
        item.count = 400;
        item.turn = 9; // does not look
        item.firstRow = 1;
    }
    models[1].owner = 1;
    models[1].mirrored = 6;
    inputs.mirroredCount = 2;
    inputs.mirrored = models;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 13 && models[0].seen == LIBERA_GPU_WORK_UNBOUND);
    LIBERAFX_CHECK(list.dispatches[12].module == LIBERA_GPU_WORK_MODULE_MIRRORED_MODELS && list.dispatches[12].kernel == 1 && list.dispatches[12].groups[0] == 7);
    LIBERAFX_CHECK(list.resources[models[1].seen].owner == 1 && list.resources[models[1].seen].clear == 1);
    models[0].structSize = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    inputs.mirroredCount = 0;
    boxes[1].structSize = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    inputs.boxCount = 0;
    metaballs.maxVertices = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT && list.dispatchCount == 0);
    inputs.metaballsCount = inputs.blendCount = inputs.graphCount = 0;
    sorts[0].outputs = 1;

    // What belongs to a step of the particles, before everything else: two point sets, an install, a Constraint's three passes, both Field sources.
    LiberaGpuWorkPointSet sets[2] = {};
    for (auto& set : sets)
    {
        set.structSize = sizeof set;
        set.region = 4;
        set.scratch = 5;
        set.slots = 5000;
        set.pointCapacity = 300;
        set.primitiveCapacity = 299;
        set.events = 7;
    }
    sets[1].particles = LIBERA_GPU_WORK_UNBOUND;
    sets[1].points = 1;
    const auto install = LiberaGpuWorkInstall{sizeof(LiberaGpuWorkInstall), 0, 4, 6, 3, 130};
    const LiberaGpuWorkLinks links[2] = {{10, 11, 12, 640, 65, 0}, {13, 14, 15, 64, 65, 1}};
    LiberaGpuWorkConstraint passes[3] = {};
    for (auto index = 0u; index < 3; ++index)
    {
        auto& pass = passes[index];
        pass.structSize = sizeof pass;
        pass.pass = index;
        pass.constraint = 2;
        pass.shapes = LIBERA_GPU_WORK_UNBOUND;
        pass.capacity = 200;
        pass.particleLayout = 67;
        pass.spawnTotal = 250;
        pass.spawnCount = 10;
        pass.iterations = 3;
        pass.substeps = 2;
        pass.linkOffset = 9;
        pass.damping = 0.5f;
        pass.deltaTime = 1;
    }
    passes[1].topologyCount = 2;
    passes[1].topologies = links;
    const auto reduce = LiberaGpuWorkFieldReduce{sizeof(LiberaGpuWorkFieldReduce), 0, 1, 2, 200, 1024, 0.5f, 67};
    auto gather = LiberaGpuWorkFieldGather{};
    gather.structSize = sizeof gather;
    gather.count = 200;
    gather.particleLayout = 67;
    gather.channel = 1;
    gather.dims[0] = gather.dims[1] = gather.dims[2] = 8;
    gather.cell = 0.25f;
    gather.gridRows[7] = 3;
    inputs.pointSetCount = 2;
    inputs.pointSets = sets;
    inputs.installCount = inputs.reduceCount = inputs.gatherCount = 1;
    inputs.installs = &install;
    inputs.constraintCount = 3;
    inputs.constraints = passes;
    inputs.reduces = &reduce;
    inputs.gathers = &gather;
    inputs.sortCount = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 3 + 3 + 1 + 1 + 4 + 7 + 1 + 2);
    LIBERAFX_CHECK(list.dispatches[0].module == LIBERA_GPU_WORK_MODULE_POINT_SET_PARTICLES && word(list.dispatches[0], 3) == 7 && list.dispatches[0].groups[0] == 2);
    LIBERAFX_CHECK(list.dispatches[3].module == LIBERA_GPU_WORK_MODULE_POINT_SET_TOPOLOGY && word(list.dispatches[3], 2) == 299);
    LIBERAFX_CHECK(list.dispatches[6].module == LIBERA_GPU_WORK_MODULE_POINT_SET_INSTALL && word(list.dispatches[6], 0) == 3 && word(list.dispatches[6], 1) == 130);
    const auto* solver = list.dispatches + 7;
    LIBERAFX_CHECK(solver[0].module == LIBERA_GPU_WORK_MODULE_CONSTRAINT && solver[0].kernel == 0 && word(solver[0], 1) == 250 && word(solver[0], 6) == 9 &&
        word(solver[0], 26) == 241 && word(solver[0], 27) == 2);
    LIBERAFX_CHECK(solver[1].kernel == 3 && solver[2].kernel == 4 && solver[2].groups[0] == 10 && solver[3].groups[0] == 1 && word(solver[3], 12) == 1 && solver[4].kernel == 5);
    LIBERAFX_CHECK(list.resources[list.bindings[solver[3].bindings + 4]].external == 14 && solver[10].kernel == 1 && word(solver[10], 9) == 5 && solver[11].kernel == 2);
    LIBERAFX_CHECK(list.dispatches[19].module == LIBERA_GPU_WORK_MODULE_FIELD_REDUCE && word(list.dispatches[19], 1) == 1024);
    LIBERAFX_CHECK(list.dispatches[20].module == LIBERA_GPU_WORK_MODULE_FIELD_GATHER && list.resources[gather.cells].count == 2048 && list.bindings[list.dispatches[21].bindings + 1] == gather.cells);
    passes[1].topologies = nullptr;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT && list.dispatchCount == 0);
    passes[1].topologies = links;
    passes[2].pass = 3;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    passes[2].pass = 2;
    gather.channel = 2;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    gather.channel = 1;
    gather.dims[1] = 65;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    gather.dims[1] = 8;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK);
    for (auto* layout : {&passes[2].particleLayout, &gather.particleLayout, &sets[0].particleLayout})
    {
        sets[0].events = layout == &sets[0].particleLayout ? 0 : 7; // copies of events have every row and say nothing
        *layout = 66;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
        *layout = 67;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK);
    }
    inputs.pointSetCount = inputs.installCount = inputs.constraintCount = inputs.reduceCount = inputs.gatherCount = 0;

    // A ribbon of two pieces a link, its Render Graph and its surface; then a Custom Topology without its program's registers.
    auto topology = LiberaGpuWorkTopology{};
    topology.structSize = sizeof topology;
    topology.capacity = 200;
    topology.particleLayout = 67;
    topology.builtCapacity = 1000;
    topology.rule = 1;
    topology.trailPoints = 4;
    topology.subdivisions = 2;
    topology.valueRows = 1;
    topology.width = 3;
    topology.toEffect[5] = 7;
    auto sizes = LiberaGpuWorkTopologySizes{sizeof(LiberaGpuWorkTopologySizes)};
    LIBERAFX_CHECK(libera_gpu_work_topology_sizes(&topology, &sizes) == LIBERA_OK && sizes.history == 200 * 4 * 4 && sizes.meta == 200 &&
        sizes.points == 4000 && sizes.drawnPoints == 8000 && sizes.drawnCounters == 8 && sizes.starts == 1000 && sizes.outputs == 0);
    auto evaluated = LiberaGpuWorkTopologyRender{};
    evaluated.structSize = sizeof evaluated;
    evaluated.program = 20;
    evaluated.registers = 6;
    evaluated.pointCapacity = 2000;
    evaluated.outputStride = 12;
    evaluated.view[6] = 5;
    evaluated.valueRows = 2;
    auto surface = LiberaGpuWorkTopologySurface{};
    surface.structSize = sizeof surface;
    surface.maxVertices = 1200;
    surface.simToHost[3] = 9;
    inputs.topologyCount = inputs.topologyRenderCount = inputs.topologySurfaceCount = 1;
    inputs.topologies = &topology;
    inputs.topologyRenders = &evaluated;
    inputs.topologySurfaces = &surface;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 3 + 4 + 3 + 1);
    const auto real = [&](const LiberaGpuWorkDispatch& dispatch, std::uint32_t index) {
        auto value = 0.0f;
        std::memcpy(&value, list.data + dispatch.constants + index * 4, 4);
        return value;
    };
    LIBERAFX_CHECK(list.dispatches[0].module == LIBERA_GPU_WORK_MODULE_TOPOLOGY && list.dispatches[2].kernel == LIBERA_TOPOLOGY_KERNEL_BUILD && real(list.dispatches[2], 14) == 3);
    LIBERAFX_CHECK(list.dispatches[3].module == LIBERA_GPU_WORK_MODULE_TOPOLOGY_INTERPOLATE && word(list.dispatches[3], 1) == 2000);
    LIBERAFX_CHECK(list.dispatches[7].module == LIBERA_GPU_WORK_MODULE_TOPOLOGY_RENDER && real(list.dispatches[7], 10) == 5 && word(list.dispatches[7], 27) == 2 &&
        list.resources[list.bindings[list.dispatches[7].bindings + 2]].external == 20 && list.resources[list.bindings[list.dispatches[7].bindings + 3]].count == 12000);
    LIBERAFX_CHECK(list.dispatches[10].module == LIBERA_GPU_WORK_MODULE_TOPOLOGY_SURFACE && real(list.dispatches[10], 12) == 9 && list.resources[surface.vertices].count == 1200);
    // #225: the particle's attributes that its points hold.
    const std::uint32_t lanes[] = {9, 13};
    topology.valueRows = 2;
    topology.pointValueCount = 2;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    topology.pointValues = lanes;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK);
    const auto* bound = list.bindings + list.dispatches[0].bindings;
    LIBERAFX_CHECK(list.resources[bound[8]].count == 4 &&
        std::memcmp(list.data + list.resources[bound[8]].dataOffset, lanes, sizeof lanes) == 0);
    surface.maxVertices = 7;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    inputs.topologyRenderCount = inputs.topologySurfaceCount = 0;
    topology.rule = 7;
    topology.valueRows = 0;
    topology.subdivisions = 1;
    topology.customProgram = 21;
    topology.customRegisters = 5;
    topology.customStride = 6;
    topology.stage = LIBERA_GPU_WORK_TOPOLOGY_STEP;
    LIBERAFX_CHECK(libera_gpu_work_topology_sizes(&topology, &sizes) == LIBERA_OK && sizes.ranks == 401 && sizes.outputs == 1200 && sizes.drawnPoints == 0);
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 2 && list.dispatches[1].module == LIBERA_GPU_WORK_MODULE_TOPOLOGY_CUSTOM &&
        list.resources[list.bindings[list.dispatches[1].bindings + 1]].external == 21 && list.resources[list.bindings[list.dispatches[1].bindings + 2]].count == 1000);
    topology.customInputCount = 1;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    inputs.topologyCount = 0;

    // The strips between CPU particles: every kernel gets all of its buffers, also the ones that a plugin does not name.
    {
        const LiberaTopologyComputeDispatch dispatches[] = {{LIBERA_TOPOLOGY_KERNEL_TRAIL, 5, 1}, {LIBERA_TOPOLOGY_KERNEL_BUILD, 6, 2}};
        auto frame = LiberaTopologyComputeFrame{};
        frame.structSize = sizeof frame;
        frame.version = LIBERA_TOPOLOGY_COMPUTE_VERSION;
        frame.constants.capacity = 130;
        frame.constants.particleLayout = 67;
        frame.dispatchCount = 2;
        frame.dispatches = dispatches;
        auto item = LiberaGpuWorkTopologyFrame{sizeof(LiberaGpuWorkTopologyFrame), 3, &frame, 30, 31, 32, 33, 34, 35, 36, 0};
        inputs.topologyFrameCount = 1;
        inputs.topologyFrames = &item;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 3);
        LIBERAFX_CHECK(list.dispatches[0].module == LIBERA_GPU_WORK_MODULE_TOPOLOGY && list.dispatches[2].kernel == LIBERA_TOPOLOGY_KERNEL_BUILD &&
            list.dispatches[2].groups[0] == 3 && word(list.dispatches[0], 1) == 5 && word(list.dispatches[2], 1) == 6);
        const auto* slots = list.bindings + list.dispatches[0].bindings;
        const std::uint32_t expected[] = {30, 32, 33, 34, 35, 36, 31, 30};
        for (auto slot = 0; slot < 8; ++slot) LIBERAFX_CHECK(list.resources[slots[slot]].external == expected[slot]);
        LIBERAFX_CHECK(slots[8] < list.resourceCount && list.resources[slots[8]].external == LIBERA_GPU_WORK_UNBOUND && list.resources[slots[8]].owner == 3);
        LIBERAFX_CHECK(list.resources[slots[9]].clear == 1 && list.resources[slots[9]].count == 130 + 2 * 9); // #634: Places is the list's own
        frame.version = 0;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
        frame.version = LIBERA_TOPOLOGY_COMPUTE_VERSION;
        item.frame = nullptr;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
        inputs.topologyFrameCount = 0;
    }

    // The steps of the particles: the records are the C++ ones, so it is enough that each arrives.
    {
        const auto none = LIBERA_GPU_WORK_UNBOUND;
        const auto cleared = LiberaGpuWorkEventsClear{sizeof(LiberaGpuWorkEventsClear), 1, 30, 128};
        float mappings[liberafx::gpu::kLbGpuFieldMappingRowCount * 4] = {};
        mappings[111] = 4;
        auto step = LiberaGpuWorkStep{};
        step.structSize = sizeof step;
        step.owner = 1;
        step.buffers = {0, 2, 3, 4, 5, 6, none, none, none};
        step.values.structSize = sizeof step.values;
        step.values.capacity = 200;
        step.values.spawnCount = 5;
        step.values.time = 6;
        step.values.fieldMappings = mappings;
        inputs.sortCount = 0;
        inputs.eventsClearCount = inputs.stepCount = 1;
        inputs.eventsClears = &cleared;
        inputs.steps = &step;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 1 + 2);
        for (auto index = 0u; index < list.dispatchCount; ++index) LIBERAFX_CHECK(list.dispatches[index].module == LIBERA_GPU_WORK_MODULE_PARTICLES);
        LIBERAFX_CHECK(list.dispatches[0].kernel == 1 && word(list.dispatches[1], 2) == 5 && real(list.dispatches[2], 4) == 6);
        const auto& rows = list.resources[list.bindings[list.dispatches[2].bindings + 5]];
        auto last = 0.0f;
        std::memcpy(&last, list.data + rows.dataOffset + 111 * 4, 4);
        LIBERAFX_CHECK(last == 4 && rows.owner == 1);
        step.buffers.registers = none; // only what is pooled may do without
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
        step.buffers.registers = 2;
        step.buffers.updateProgram = none;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
        inputs.eventsClearCount = inputs.stepCount = 0;
    }

    // What waits for the systems of a pool, in one list. System 1 copies, steps, steps again and mixes, system 0 only steps.
    {
        const auto none = LIBERA_GPU_WORK_UNBOUND;
        float mappings[liberafx::gpu::kLbGpuFieldMappingRowCount * 4] = {};
        mappings[0] = 5;
        LiberaGpuWorkPooled items[5]{};
        for (auto index = 0u; index < 5; ++index)
        {
            auto& item = items[index];
            item.structSize = sizeof item;
            item.owner = 6;
            item.kind = index == 0 ? LIBERA_GPU_WORK_POOLED_COPY : index == 4 ? LIBERA_GPU_WORK_POOLED_BLEND : LIBERA_GPU_WORK_POOLED_STEP;
            item.chunk = 3;
            item.slot = index == 2 ? 0 : 1;
            item.slots = 4;
            item.registerWords = 8;
            item.particleLayout = 67;
            item.alpha = 0.25f;
            item.previous = item.drawn = none;
            item.buffers = {10, none, 12, 13, 14, 15, none, none, none};
            item.step.structSize = sizeof item.step;
            item.step.capacity = 64;
            item.step.spawnCount = index;
            item.step.fieldMappings = mappings;
        }
        items[0].drawn = items[4].previous = 20;
        items[4].drawn = 21;
        inputs.pooledCount = 5;
        inputs.pooled = items;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 1 + 2 + 2 + 1);
        const auto bound = [&](std::uint32_t dispatch, std::uint32_t slot) -> const LiberaGpuWorkResource& {
            return list.resources[list.bindings[list.dispatches[dispatch].bindings + slot]];
        };
        // The copy of slot 1, the batch of both, the second step alone at its slot, the mix.
        LIBERAFX_CHECK(list.dispatches[0].module == LIBERA_GPU_WORK_MODULE_PARTICLE_BLEND && real(list.dispatches[0], 1) == 1 &&
            word(list.dispatches[0], 2) == 64 && bound(0, 1).external == 10 && bound(0, 2).external == 20);
        LIBERAFX_CHECK(word(list.dispatches[2], 1) == 2 && word(list.dispatches[2], 11) == 0 && word(list.dispatches[4], 11) == 64);
        LIBERAFX_CHECK(list.dispatches[5].module == LIBERA_GPU_WORK_MODULE_PARTICLE_BLEND && real(list.dispatches[5], 1) == 0.25f &&
            bound(5, 1).external == 20 && bound(5, 2).external == 21);
        for (auto index = 1u; index < list.dispatchCount; ++index) LIBERAFX_CHECK(list.dispatches[index].step > list.dispatches[index - 1].step);
        LIBERAFX_CHECK(bound(1, 1).number == 0); // also after the copy
        // One scratch for the chunk, and rows of its own for each run: one name for each buffer.
        LIBERAFX_CHECK(&bound(1, 1) == &bound(4, 1) && bound(1, 1).count == 4 * 64 * 8 && bound(1, 1).owner == 6);
        LIBERAFX_CHECK(&bound(1, 5) != &bound(4, 5) && bound(1, 5).number == 0 && bound(4, 5).number == 1);
        for (auto a = 0u; a < list.resourceCount; ++a)
            for (auto b = 0u; b < a; ++b)
            {
                const auto &one = list.resources[a], &other = list.resources[b];
                LIBERAFX_CHECK(one.external != none || other.external != none || one.owner != other.owner || one.module != other.module ||
                    one.slot != other.slot || one.number != other.number);
            }
        items[3].shows = 9; // another texture: no batch any more once it is in the first round
        items[3].slot = 2;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 1 + 2 + 2 + 1);
        items[2].shows = 8; // and a third one
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 1 + 2 * 3 + 1);
        const auto refused = [&](auto change) {
            const auto kept = items[2];
            change(items[2]);
            LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT && list.dispatchCount == 0);
            items[2] = kept;
        };
        refused([](auto& item) { item.slot = 4; });
        refused([](auto& item) { item.kind = 3; });
        refused([](auto& item) { item.step.capacity = 65535 * 64; });
        refused([](auto& item) { item.buffers.worldFields = LIBERA_GPU_WORK_UNBOUND; });
        refused([](auto& item) { item.kind = LIBERA_GPU_WORK_POOLED_COPY; }); // to nowhere
        inputs.pooledCount = 0;
    }

    // A Fluid 3D: its records arrive, and its memory comes back.
    {
        auto native = liberafx::gpu::Fluid3DSettings{};
        native.model = 2; // water
        auto settings = LiberaFluid3DSettings{};
        settings.structSize = sizeof settings;
        std::memcpy(&settings.version, &native, sizeof native); // LbInteropFluid.cpp checks the layout
        std::memset(settings.reserved0, 0, sizeof settings.reserved0); // padding in Core
        LIBERAFX_CHECK(libera_fluid3d_validate(&settings) == LIBERA_OK);
        auto state = LiberaGpuWorkFluid3DState{};
        const auto spray = LiberaGpuWorkFluid3DSpray{3, 5000, 1.25f, 0, 9};
        auto fluid = LiberaGpuWorkFluid3D{};
        fluid.structSize = sizeof fluid;
        fluid.owner = 4;
        fluid.sprayCount = 1;
        fluid.settings = &settings;
        fluid.state = &state;
        fluid.sprays = &spray;
        fluid.delta = 0.03;
        for (auto axis = 0; axis < 4; ++axis) fluid.domainToEffect[axis * 5] = 1;
        fluid.domainToEffect[3] = 7; // along x
        for (auto field = 0u; field < 8; ++field) fluid.fields[field] = field;
        fluid.nodes = 8;
        fluid.worldFields = LIBERA_GPU_WORK_UNBOUND;
        fluid.cells = 10;
        fluid.cellSlots = 1024;
        fluid.cellSize = 0.5f;
        fluid.cellsTag = 21;
        fluid.cpuGrid = fluid.gpuGrid = 1;
        fluid.cpuGridTag = 22;
        fluid.volumeFields = 11;
        fluid.volumeHeat = 12;
        inputs.sortCount = 0;
        inputs.fluid3DCount = 1;
        inputs.fluid3Ds = &fluid;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && fluid.valid == 1 && fluid.recorded == 1 && fluid.substeps > 1);
        LIBERAFX_CHECK(state.started == 1 && state.sprayed == 1 && state.steppedFrames == 1 && state.time > 0 && state.time + state.discarded > 0.0299 &&
            state.time + state.discarded < 0.0301);
        LIBERAFX_CHECK(list.repeatCount == 1 && list.repeats[0].rounds == fluid.substeps && list.repeats[0].constantsStride == 304);
        LIBERAFX_CHECK(list.readbackCount == 2 && list.readbacks[0].tag == 21 && list.readbacks[1].tag == 22);
        LIBERAFX_CHECK(list.resources[list.readbacks[0].resource].external == 10 && list.resources[list.readbacks[0].resource].owner == 4);
        const auto& step = list.dispatches[list.repeats[0].first];
        LIBERAFX_CHECK(step.module == LIBERA_GPU_WORK_MODULE_FLUID3D && real(step, 52) == 7); // the matrix column by column
        const auto& copied = list.dispatches[list.dispatchCount - 1];
        LIBERAFX_CHECK(copied.module == LIBERA_GPU_WORK_MODULE_FLUID3D_VOLUME_TEXTURE && list.resources[list.bindings[copied.bindings + 1]].kind == 1);
        const auto& thrown = list.dispatches[list.repeats[0].first + list.repeats[0].count];
        LIBERAFX_CHECK(thrown.module == LIBERA_GPU_WORK_MODULE_FLUID3D_SURFACE_EVENTS && list.resources[list.bindings[thrown.bindings + 1]].external == 9);

        // Settings that nobody can use: an answer, not an error, and the fluid is as it was.
        const auto kept = state;
        const auto width = settings.width;
        settings.width = 0;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && fluid.valid == 0 && list.dispatchCount == 0);
        LIBERAFX_CHECK(std::memcmp(&kept, &state, sizeof state) == 0);
        settings.width = width;
        fluid.stop = 1; // clears the spray
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && fluid.valid == 1 && list.dispatchCount == 1 && state.started == 0);
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 0);
        fluid.volumeHeat = LIBERA_GPU_WORK_UNBOUND; // only one of the two textures
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
        fluid.volumeHeat = 12;
        // #528: a smoke that stands still needs one list, until its shape changes. It has no Field here, so only its place counts.
        {
            auto cloud = settings;
            cloud.model = 0;
            auto needs = uint32_t{};
            auto shape = uint64_t{};
            const auto asks = [&] { return libera_gpu_work_fluid3d_needs_step(&cloud, nullptr, 0, fluid.domainToEffect, &shape, &needs); };
            LIBERAFX_CHECK(asks() == LIBERA_OK && needs == 1 && shape == 0 && asks() == LIBERA_OK && needs == 1); // it moves
            cloud.still = 1;
            LIBERAFX_CHECK(asks() == LIBERA_OK && needs == 1 && shape != 0 && asks() == LIBERA_OK && needs == 0);
            fluid.domainToEffect[3] += 1;
            LIBERAFX_CHECK(asks() == LIBERA_OK && needs == 1 && asks() == LIBERA_OK && needs == 0);
            fluid.domainToEffect[3] -= 1;
            LIBERAFX_CHECK(libera_gpu_work_fluid3d_needs_step(&cloud, nullptr, 3, fluid.domainToEffect, &shape, &needs) == LIBERA_INVALID_ARGUMENT);
            LIBERAFX_CHECK(libera_gpu_work_fluid3d_needs_step(&cloud, nullptr, 0, nullptr, &shape, &needs) == LIBERA_INVALID_ARGUMENT);
            LIBERAFX_CHECK(libera_gpu_work_fluid3d_needs_step(&cloud, nullptr, 0, fluid.domainToEffect, nullptr, &needs) == LIBERA_INVALID_ARGUMENT);
        }
        fluid.structSize = 0; // a record of another version
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
        inputs.fluid3DCount = 0;
    }
    // A Fluid 2D: the same way.
    {
        const auto native = liberafx::gpu::Fluid2DSettings{};
        auto settings = LiberaFluid2DSettings{};
        settings.structSize = sizeof settings;
        std::memcpy(&settings.version, &native, sizeof native); // LbInteropFluid.cpp checks the layout
        std::memset(settings.reserved0, 0, sizeof settings.reserved0); // padding in Core
        LIBERAFX_CHECK(libera_fluid2d_validate(&settings) == LIBERA_OK);
        auto state = LiberaGpuWorkFluid2DState{};
        auto needs = uint32_t{};
        LIBERAFX_CHECK(libera_gpu_work_fluid2d_needs_step(&settings, &state, 0, 0, &needs) == LIBERA_OK && needs == 1);
        LIBERAFX_CHECK(libera_gpu_work_fluid2d_needs_step(&settings, nullptr, 0, 0, &needs) == LIBERA_INVALID_ARGUMENT);
        LIBERAFX_CHECK(libera_gpu_work_fluid2d_waits(&settings, &state, 1, 0, &needs) == LIBERA_OK && needs == 0);
        LIBERAFX_CHECK(libera_gpu_work_fluid2d_waits(&settings, &state, 1, 2, &needs) == LIBERA_INVALID_ARGUMENT);
        {
            auto map = settings;
            map.model = 4;
            auto still = LiberaGpuWorkFluid2DState{};
            LIBERAFX_CHECK(libera_gpu_work_fluid2d_waits(&map, &still, 1, 0, &needs) == LIBERA_OK && needs == 1 && still.waited == 1);
            LIBERAFX_CHECK(libera_gpu_work_fluid2d_waits(&map, &still, 1, 1, &needs) == LIBERA_OK && needs == 0 && still.waited == 0);
        }
        auto fluid = LiberaGpuWorkFluid2D{};
        fluid.structSize = sizeof fluid;
        fluid.owner = 5;
        fluid.settings = &settings;
        fluid.state = &state;
        fluid.delta = 0.03;
        for (auto axis = 0; axis < 4; ++axis) fluid.domainToEffect[axis * 5] = 1;
        for (auto field = 0u; field < 7; ++field) fluid.fields[field] = field;
        fluid.dye = 7;
        fluid.raw = 8;
        fluid.color = 9;
        fluid.worldFields = fluid.sourceMap = LIBERA_GPU_WORK_UNBOUND;
        fluid.cpuGrid = fluid.gpuGrid = 1;
        fluid.cpuGridTag = 23;
        inputs.fluid2DCount = 1;
        inputs.fluid2Ds = &fluid;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && fluid.valid == 1 && fluid.recorded == 1 && fluid.substeps > 1);
        LIBERAFX_CHECK(state.started == 1 && state.time > 0 && list.resources[0].owner == 5 && list.resources[0].clear == 1);
        LIBERAFX_CHECK(list.repeatCount == 1 && list.repeats[0].rounds == fluid.substeps && list.repeats[0].constantsStride == 624);
        LIBERAFX_CHECK(list.readbackCount == 1 && list.readbacks[0].tag == 23);
        LIBERAFX_CHECK(list.dispatches[0].module == LIBERA_GPU_WORK_MODULE_FLUID2D && list.resources[7].external == 7 && list.resources[7].kind == 1);
        fluid.state = nullptr;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
        fluid.structSize = 0; // a record of another version
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
        inputs.fluid2DCount = 0;
    }

    // The particles of a GPU Light Renderer as the fake lights of a camera.
    {
        auto card = LiberaGpuWorkLightCard{};
        card.structSize = sizeof card;
        card.outputs = 2;
        card.count = 100;
        card.outputStride = 9;
        card.color = 3;
        card.brightness = 7;
        card.radius = 8;
        card.toCamera[11] = 5;
        card.unitsPerMetre = 1;
        auto lights = LiberaGpuWorkLights{};
        lights.structSize = sizeof lights;
        lights.counts = 1;
        lights.cpuLights = 4;
        lights.room = 104;
        lights.cardCount = 1;
        lights.cards = &card;
        const auto sortsBefore = inputs.sortCount;
        inputs.sortCount = 0;
        inputs.lightsCount = 1;
        inputs.lights = &lights;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 2);
        const auto& collect = list.dispatches[0];
        LIBERAFX_CHECK(collect.module == LIBERA_GPU_WORK_MODULE_FAKE_LIGHT_ROWS && collect.groups[0] == 2 && collect.constantsSize == 96);
        LIBERAFX_CHECK(list.resources[list.bindings[collect.bindings]].external == 2 && list.resources[list.bindings[collect.bindings + 1]].external == 0);
        const auto& counts = list.resources[list.bindings[collect.bindings + 2]];
        LIBERAFX_CHECK(counts.external == 1 && counts.clear == 1 && counts.count == LIBERA_GPU_WORK_LIGHT_COUNT_WORDS);
        auto place = 0.0f;
        std::memcpy(&place, list.data + collect.constants + 11 * 4, 4);
        LIBERAFX_CHECK(place == 5);
        lights.cpuLights = 105; // more than there is room for
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
        lights.cpuLights = 4;
        card.structSize = 0;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
        inputs.lightsCount = 0;
        inputs.sortCount = sortsBefore;
    }

    // The light grid of a fluid and a band of a Procedural Texture, behind everything else.
    {
        auto plan = LiberaFluid3DLightPlan{};
        plan.structSize = sizeof plan;
        plan.cells[0] = 9;
        plan.cells[1] = 8;
        plan.cells[2] = 4;
        plan.embers = 1;
        plan.grid[6][3] = 5;
        auto light = LiberaGpuWorkFluid3DLight{sizeof(LiberaGpuWorkFluid3DLight), 0, &plan, 10, 11, 12, 13, 14, 15};
        auto band = LiberaGpuWorkProcedural{};
        band.structSize = sizeof band;
        band.stepCount = 3;
        band.result = -1;
        band.resolution = 64;
        band.localTime = 2;
        band.firstLine = 16;
        band.lines = 16;
        band.rows = 20;
        band.output = 21;
        for (auto slot = 0u; slot < LIBERA_PIXEL_MAX_TEXTURES; ++slot) band.textures[slot] = 30 + slot;
        const auto sortsBefore = inputs.sortCount;
        inputs.sortCount = 0;
        inputs.fluid3DLightCount = inputs.proceduralCount = 1;
        inputs.fluid3DLights = &light;
        inputs.procedurals = &band;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 3);
        const auto external = [&](uint32_t dispatch, uint32_t slot) { return list.resources[list.bindings[list.dispatches[dispatch].bindings + slot]].external; };
        LIBERAFX_CHECK(list.dispatches[0].module == LIBERA_GPU_WORK_MODULE_FLUID3D_LIGHT && list.dispatches[0].kernel == 0 && list.dispatches[1].kernel == 1);
        LIBERAFX_CHECK(list.dispatches[1].groups[0] == 3 && list.dispatches[1].groups[1] == 2 && list.dispatches[1].groups[2] == 1);
        LIBERAFX_CHECK(external(0, 0) == 10 && external(0, 1) == 11 && external(0, 2) == 14 && external(0, 4) == 12 && external(0, 5) == 15);
        LIBERAFX_CHECK(external(1, 2) == 12 && external(1, 4) == 15 && external(1, 5) == 13);
        auto last = 0.0f;
        std::memcpy(&last, list.data + list.dispatches[1].constants + 108, 4);
        LIBERAFX_CHECK(last == 5);
        LIBERAFX_CHECK(list.dispatches[2].module == LIBERA_GPU_WORK_MODULE_PROCEDURAL && list.dispatches[2].groups[0] == 8 && list.dispatches[2].groups[1] == 2);
        LIBERAFX_CHECK(word(list.dispatches[2], 0) == 3 && word(list.dispatches[2], 1) == UINT32_MAX && word(list.dispatches[2], 4) == 16);
        LIBERAFX_CHECK(external(2, 0) == 20 && external(2, 1) == 21 && external(2, 2) == 30 && external(2, 1 + LIBERA_PIXEL_MAX_TEXTURES) == 29 + LIBERA_PIXEL_MAX_TEXTURES);

        const auto refused = [&] { return libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT && list.dispatchCount == 0; };
        light.embers = LIBERA_GPU_WORK_UNBOUND; // the plan has embers
        LIBERAFX_CHECK(refused());
        plan.embers = 0;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 2 && external(0, 2) == 14);
        plan.cells[1] = 0; // not lit
        LIBERAFX_CHECK(refused());
        plan.cells[1] = 8;
        light.plan = nullptr;
        LIBERAFX_CHECK(refused());
        light.plan = &plan;
        band.firstLine = 64; // past the end
        LIBERAFX_CHECK(refused());
        band.firstLine = 0;
        band.structSize = 4;
        LIBERAFX_CHECK(refused());
        inputs.fluid3DLightCount = inputs.proceduralCount = 0;
        inputs.sortCount = sortsBefore;
    }

    // Nothing asked for, and errors: an empty list.
    inputs.sortCount = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 0 && list.resourceCount == 0);
    inputs.sortCount = 1;
    LIBERAFX_CHECK(libera_gpu_work_make(work + 1, &inputs, &list) == LIBERA_INVALID_HANDLE && list.dispatchCount == 0 && !list.dispatches);
    sorts[0].structSize = 4;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    sorts[0].structSize = sizeof(LiberaGpuWorkSort);
    inputs.structSize = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_gpu_work_make(work, nullptr, &list) == LIBERA_INVALID_ARGUMENT && libera_gpu_work_make(work, &inputs, nullptr) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_gpu_work_release(work) == LIBERA_OK && libera_gpu_work_release(work) == LIBERA_INVALID_HANDLE);
    pools();
    births();
    std::puts("GPU work lists, C ABI: ok");
    return 0;
}
