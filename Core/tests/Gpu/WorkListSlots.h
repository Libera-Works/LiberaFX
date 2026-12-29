#pragma once
// #225: a work list gives a buffer that it makes the place that the shader has for it (Resource::slot). An engine finds the buffer it keeps
// or lends by that number (GpuKeptBuffers in Godot, by the names out of the module's header), so it has to be the place the dispatches bind it at.
#include "../TestCheck.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"

namespace liberafx::test {

inline auto checkedSlots(const gpu_work::List& list) -> const gpu_work::List&
{
    for (auto index = 0u; index < list.resourceCount; ++index)
    {
        const auto& resource = list.resources[index];
        if (resource.external != gpu_work::kLbUnbound) continue;
        auto uses = 0u, right = 0u;
        for (auto dispatch = 0u; dispatch < list.dispatchCount; ++dispatch)
        {
            const auto& item = list.dispatches[dispatch];
            if (item.module != resource.module || item.bindings + resource.slot >= list.bindingCount) continue;
            ++uses;
            right += list.bindings[item.bindings + resource.slot] == index ? 1u : 0u;
        }
        LIBERAFX_CHECK(uses == 0 || right != 0);
    }
    return list;
}

} // namespace liberafx::test
