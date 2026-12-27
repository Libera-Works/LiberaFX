// #574 the GPU work lists through the C ABI (liberafx/GpuWork.h): one call for several systems, the owner of each buffer, no allocation in a
// steady frame, and the errors. What a sort's list holds is checked in tests/Gpu/GpuWorkTests.cpp.
#include "../TestCheck.h"
#include "liberafx/LiberaFX.h"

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
    sort.outputStride = 9;
    sort.mode = 1;
    sort.view[0] = sort.view[5] = sort.view[10] = sort.view[15] = 1;
    return sort;
}

} // namespace

int main()
{
    LIBERAFX_CHECK(libera_gpu_work_create(nullptr) == LIBERA_INVALID_ARGUMENT);
    auto work = LiberaGpuWorkHandle{};
    LIBERAFX_CHECK(libera_gpu_work_create(&work) == LIBERA_OK && work != 0);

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
        graph.customData = graph.segments = graph.segmentOf = LIBERA_GPU_WORK_UNBOUND;
        graph.count = 200;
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
    LIBERAFX_CHECK(alone.groups[0] == 4 && alone.constantsSize == 192 && batch.constantsSize == 48);
    LIBERAFX_CHECK(list.bindings[alone.bindings + 4] == graphs[0].rows && list.bindings[batch.bindings + 4] == graphs[1].rows);
    LIBERAFX_CHECK(list.resources[graphs[0].rows].count == 1800 && list.resources[graphs[1].rows].owner == 1);
    LIBERAFX_CHECK(list.resources[list.bindings[alone.bindings + 3]].count == 1000);
    LIBERAFX_CHECK(list.resources[list.bindings[batch.bindings + 6]].external == 10);
    LIBERAFX_CHECK(list.bindings[list.dispatches[39].bindings + 1] == graphs[0].rows);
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
    auto blend = LiberaGpuWorkBlend{sizeof(LiberaGpuWorkBlend), 0, 1, 2, 3, 200, 64, 0.25f};
    auto metaballs = LiberaGpuWorkMetaballs{};
    metaballs.structSize = sizeof metaballs;
    metaballs.particles = 3;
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
    LIBERAFX_CHECK(list.dispatches[0].module == LIBERA_GPU_WORK_MODULE_PARTICLE_BLEND && word(list.dispatches[0], 0) == 200 && word(list.dispatches[0], 2) == 64);
    LIBERAFX_CHECK(list.dispatches[3].module == LIBERA_GPU_WORK_MODULE_METABALL && list.bindings[list.dispatches[3].bindings + 1] == graphs[0].rows);
    LIBERAFX_CHECK(list.resources[metaballs.vertices].stride == 64 && list.resources[metaballs.vertices].count == 300 && list.resources[metaballs.drawArgs].count == 4);
    LIBERAFX_CHECK(list.dispatches[10].module == LIBERA_GPU_WORK_MODULE_DRAW_BOX && list.dispatches[11].module == LIBERA_GPU_WORK_MODULE_STRIP_BOX);
    LIBERAFX_CHECK(list.resources[boxes[0].words].clear == 1 && list.resources[boxes[0].words].count == 6 && list.resources[boxes[1].words].owner == 1);
    LIBERAFX_CHECK(list.dispatches[12].module == LIBERA_GPU_WORK_MODULE_REACH && list.dispatches[12].groups[0] == 7 && list.dispatches[13].groups[0] == 4);
    LIBERAFX_CHECK(list.bindings[list.dispatches[13].bindings + 2] == graphs[1].rows && list.resources[reach.words].count == 2);
    reach.outputs = LIBERA_GPU_WORK_UNBOUND;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount == 13);
    reach.outputs = LIBERA_GPU_WORK_ROWS_OF | 2u;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    inputs.reachCount = 0;
    boxes[1].structSize = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    inputs.boxCount = 0;
    metaballs.maxVertices = 0;
    LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_INVALID_ARGUMENT && list.dispatchCount == 0);
    inputs.metaballsCount = inputs.blendCount = inputs.graphCount = 0;
    sorts[0].outputs = 1;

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
    std::puts("GPU work lists, C ABI: ok");
    return 0;
}
