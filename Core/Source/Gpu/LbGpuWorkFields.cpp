// GPU particles as sources of Fields, as work lists (#82, #120, #574; GpuFieldReduce.lsl, GpuFieldGather.lsl).
#include "LbGpuWorkBuild.h"

namespace liberafx::gpu_work {
namespace gpu_work_detail {

struct FieldReduceConstants {
    std::uint32_t capacity, slotCount;
    float cell;
    std::uint32_t particleLayout;
};
struct FieldGatherConstants {
    float gridRows[3][4];
    std::uint32_t dims[4], source[4], layout[4];
    float scale[4];
};
static_assert(sizeof(FieldReduceConstants) == 16 && sizeof(FieldGatherConstants) == 112);

} // namespace gpu_work_detail

using namespace gpu_work_detail;

void addFieldReduce(Builder& builder, const FieldReduceInput& input, std::uint32_t particles, std::uint32_t cells)
{
    if (input.capacity == 0) return;
    constexpr auto module = Module::FieldReduce;
    const auto rows = given(builder, particles, module, 0), table = given(builder, cells, module, 1);
    addStep(builder, module, 0, Stage::None, {rows, table}, FieldReduceConstants{input.capacity, input.slots, input.cell, input.particleLayout}, input.capacity);
}

auto addFieldGather(Builder& builder, const FieldGatherInput& input, std::uint32_t particles, std::uint32_t customData) -> std::uint32_t
{
    if (input.particles == 0) return kLbUnbound;
    constexpr auto module = Module::FieldGather;
    auto constants = FieldGatherConstants{{}, {input.dims[0], input.dims[1], input.dims[2], input.dims[0] * input.dims[1] * input.dims[2]},
        {input.particles, input.channel, 0, 0}, {input.customStride, input.customOffset, input.customWidth, input.particleLayout}, {input.cell, 0, 0, 0}};
    std::memcpy(constants.gridRows, input.gridRows, sizeof constants.gridRows);
    const auto rows = given(builder, particles, module, 0), custom = customData != kLbUnbound ? given(builder, customData, module, 1) : zeros(builder, 4, module, 1);
    const auto cells = made(builder, 4, input.words, module, 2);
    const auto bound = bind(builder, {rows, custom, cells});
    const auto values = append(builder.data, &constants, sizeof constants);
    addDispatch(builder, module, 0, Stage::None, 0, bound, values, sizeof constants, groupsFor(input.words));
    addDispatch(builder, module, 1, Stage::None, 1, bound, values, sizeof constants, groupsFor(input.particles));
    return cells;
}

} // namespace liberafx::gpu_work
