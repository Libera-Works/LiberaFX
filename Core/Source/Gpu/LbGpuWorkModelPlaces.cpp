// Where the models of a draw were in the frame before, as a work list (#573, docs/design/model-velocity.md; GpuModelPlaces.lsl).
#include "LbGpuWorkBuild.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"

namespace liberafx::gpu_work {
namespace gpu_work_detail {

struct ModelPlacesConstants {
    std::uint32_t capacity, particleBase, particleLayout, entries;
    std::uint32_t options[4];
    float shift[4];
};
static_assert(sizeof(ModelPlacesConstants) == 48);

} // namespace gpu_work_detail

using namespace gpu_work_detail;

void addModelPlaces(Builder& builder, const ModelPlacesInput& input, const ModelPlacesBuffers& buffers, ModelPlacesState& state,
    const IndirectGroups& indirect)
{
    if (input.count == 0 || input.entries == 0) return;
    constexpr auto module = Module::ModelPlaces;
    const auto frame = static_cast<std::uint32_t>(input.frame);
    if (state.started == 0 || input.frame != state.frame) // else the draw is made again in this frame: still the same one before
    {
        state.follows = state.started != 0 && input.frame == state.frame + 1 ? 1u : 0u;
        state.table ^= 1u;
        state.frame = input.frame;
        state.started = 1;
    }
    if (input.discontinuity != 0) state.follows = 0;
    const auto now = state.table, before = now ^ 1u;
    auto constants = ModelPlacesConstants{input.count, input.particleBase, input.particleLayout, input.entries,
        {buffers.order != kLbUnbound ? 1u : 0u, buffers.placeEntries != kLbUnbound ? 1u : 0u, state.follows, frame - 1u}, {}};
    for (auto axis = 0; axis < 3; ++axis)
    {
        state.origin[now][axis] = input.origin[axis];
        if (state.follows != 0) constants.shift[axis] = static_cast<float>(state.origin[before][axis] - input.origin[axis]);
    }
    const auto particles = given(builder, buffers.particles, module, 0), instances = given(builder, buffers.instances, module, 1);
    const auto order = buffers.order != kLbUnbound ? given(builder, buffers.order, module, 2) : made(builder, 8, 1, module, 2);
    const auto entries = buffers.placeEntries != kLbUnbound ? given(builder, buffers.placeEntries, module, 3) : made(builder, 16, 1, module, 3);
    const auto last = given(builder, buffers.tables[before], module, 4), next = given(builder, buffers.tables[now], module, 5);
    addStep(builder, module, 0, Stage::ModelPlaces, {particles, instances, order, entries, last, next, given(builder, buffers.places, module, 6)},
        constants, input.count);
    setIndirect(builder, indirect, module);
}

} // namespace liberafx::gpu_work
