#pragma once
// #573: the record of a draw's places in the frame before, for the work lists (LbInteropGpuWork.cpp).
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace interop_gpu_work_detail {

static_assert(LIBERA_GPU_WORK_MODULE_MODEL_PLACES == static_cast<int>(liberafx::gpu_work::Module::ModelPlaces) &&
    sizeof(LiberaGpuWorkModelPlacesState) == sizeof(liberafx::gpu_work::ModelPlacesState) &&
    offsetof(LiberaGpuWorkModelPlacesState, table) == offsetof(liberafx::gpu_work::ModelPlacesState, table) &&
    offsetof(LiberaGpuWorkModelPlacesState, origin) == offsetof(liberafx::gpu_work::ModelPlacesState, origin));

// order: of the sort that the record names.
inline void addModelPlaces(liberafx::gpu_work::Builder& builder, const LiberaGpuWorkModelPlaces& item, std::uint32_t order)
{
    auto input = liberafx::gpu_work::ModelPlacesInput{};
    input.count = item.count;
    input.particleBase = item.particleBase;
    input.particleLayout = item.particleLayout;
    input.entries = item.entries;
    input.discontinuity = item.discontinuity;
    input.frame = item.frame;
    std::copy(item.origin, item.origin + 3, input.origin);
    auto state = liberafx::gpu_work::ModelPlacesState{};
    std::memcpy(&state, item.state, sizeof state);
    builder.owner = item.owner;
    liberafx::gpu_work::addModelPlaces(builder, input,
        {item.particles, item.instances, order, item.placeEntries, {item.tables[0], item.tables[1]}, item.places}, state, {item.groups, item.groupsOffset});
    std::memcpy(item.state, &state, sizeof state);
}

} // namespace interop_gpu_work_detail
