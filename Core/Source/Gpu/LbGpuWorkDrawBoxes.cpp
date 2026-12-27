// The box that a draw really covers, for the debug lines, as work lists (#574; GpuDrawBox.lsl, GpuStripBox.lsl).
#include "LbGpuWorkBuild.h"
#include "liberafx/engine/Renderer/LbDrawnBox.h"

namespace liberafx::gpu_work {
namespace gpu_work_detail {

struct DrawBoxConstants {
    std::uint32_t instances, padding[3];
    float meshCentre[4], meshExtent[4];
    float toBox[3][4];
};
struct StripBoxConstants {
    std::uint32_t segments;
    float halfWidth;
    std::uint32_t padding[2];
    float toBox[3][4];
};
static_assert(sizeof(DrawBoxConstants) == 96 && sizeof(StripBoxConstants) == 64);

inline auto drawnBoxWords(Builder& builder, Module module, std::uint32_t slot) -> std::uint32_t
{
    const auto box = made(builder, 4, host::kLbDrawnBoxWords, module, slot);
    builder.resources[box].clear = 1;
    return box;
}

} // namespace gpu_work_detail

using namespace gpu_work_detail;

auto addDrawBox(Builder& builder, const DrawBoxInput& input, std::uint32_t instances, const IndirectGroups& indirect) -> std::uint32_t
{
    if (input.instances == 0) return kLbUnbound;
    constexpr auto module = Module::DrawBox;
    auto constants = DrawBoxConstants{};
    constants.instances = input.instances;
    std::copy_n(input.meshCentre, 3, constants.meshCentre);
    std::copy_n(input.meshExtent, 3, constants.meshExtent);
    std::memcpy(constants.toBox, input.toBox, sizeof constants.toBox);
    const auto rows = given(builder, instances, module, 0), box = drawnBoxWords(builder, module, 1);
    addStep(builder, module, 0, Stage::None, {rows, box}, constants, input.instances);
    setIndirect(builder, indirect, module);
    return box;
}

auto addStripBox(Builder& builder, const StripBoxInput& input, const StripBoxBuffers& buffers) -> std::uint32_t
{
    if (input.segments == 0) return kLbUnbound;
    constexpr auto module = Module::StripBox;
    auto constants = StripBoxConstants{input.segments, input.halfWidth, {}, {}};
    std::memcpy(constants.toBox, input.toBox, sizeof constants.toBox);
    const auto points = given(builder, buffers.points, module, 0), segments = given(builder, buffers.segments, module, 1);
    const auto counters = given(builder, buffers.counters, module, 2), box = drawnBoxWords(builder, module, 3);
    addStep(builder, module, 0, Stage::None, {points, segments, counters, box}, constants, input.segments);
    return box;
}

} // namespace liberafx::gpu_work
