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
