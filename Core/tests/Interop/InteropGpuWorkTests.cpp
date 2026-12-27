// #574 the GPU work lists through the C ABI (liberafx/GpuWork.h): one call for several systems, the owner of each buffer, no allocation in a
// steady frame, and the errors. What a sort's list holds is checked in tests/Gpu/GpuWorkTests.cpp.
#include "../TestCheck.h"
#include "liberafx/LiberaFX.h"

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
    auto inputs = LiberaGpuWorkInputs{sizeof(LiberaGpuWorkInputs), 3, sorts};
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
