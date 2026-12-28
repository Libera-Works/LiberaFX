// The particles of GPU Light Renderers as fake lights, as work lists (docs/design/light-renderer.md section 6, #574; FakeLightRows.lsl).
#include "LbGpuWorkBuild.h"
#include "liberafx/engine/Renderer/LbFakeLight.h"

namespace liberafx::gpu_work {
namespace gpu_work_detail {

struct LightRowsConstants {
    float toCamera[3][4];
    std::uint32_t slots[4];
    std::uint32_t count, outputStride, room, cpuLights;
    float unitsPerMetre, colorScale, nearest, padding;
};
static_assert(sizeof(LightRowsConstants) == 96);

} // namespace gpu_work_detail

using namespace gpu_work_detail;

void addLightRows(Builder& builder, const LightRowsInput& input, std::uint32_t lights, std::uint32_t counts)
{
    if (input.cardCount == 0) return;
    constexpr auto module = Module::FakeLightRows;
    const auto rows = given(builder, lights, module, 1), number = given(builder, counts, module, 2);
    clear(builder, number, 4, kLbLightCountWords);
    auto constants = LightRowsConstants{};
    constants.room = input.room;
    constants.cpuLights = input.cpuLights;
    auto step = 0u; // each card counts on from the one before
    for (auto index = 0u; index < input.cardCount; ++index)
    {
        const auto& card = input.cards[index];
        if (card.count == 0) continue;
        std::memcpy(constants.toCamera, card.toCamera, sizeof constants.toCamera);
        constants.slots[0] = card.position;
        constants.slots[1] = card.color;
        constants.slots[2] = card.brightness;
        constants.slots[3] = card.radius;
        constants.count = card.count;
        constants.outputStride = card.outputStride;
        constants.unitsPerMetre = card.unitsPerMetre;
        constants.colorScale = card.unitsPerMetre * card.unitsPerMetre; // that of a light at one host unit
        constants.nearest = static_cast<float>(draw::kLbFakeLightNearest * card.unitsPerMetre);
        const auto bound = bind(builder, {given(builder, card.outputs, module, 0), rows, number});
        addDispatch(builder, module, 0, Stage::None, step++, bound, append(builder.data, &constants, sizeof constants), sizeof constants, groupsFor(card.count));
    }
    const auto bound = bind(builder, {kLbUnbound, rows, number});
    addDispatch(builder, module, 1, Stage::None, step, bound, append(builder.data, &constants, sizeof constants), sizeof constants, 1);
}

} // namespace liberafx::gpu_work
