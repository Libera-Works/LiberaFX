// The picture of a Procedural Texture as work lists (docs/design/shared-plugin-code.md, #574; Procedural.lsl).
#include "LbGpuWorkBuild.h"
#include "liberafx/renderer/Procedural.h"

namespace liberafx::gpu_work {
namespace gpu_work_detail {

struct ProceduralConstants {
    std::uint32_t stepCount;
    std::int32_t result;
    std::uint32_t resolution;
    float localTime;
    std::uint32_t firstLine, padding[3];
};
static_assert(sizeof(ProceduralConstants) == 32);

} // namespace gpu_work_detail

using namespace gpu_work_detail;

void addProceduralBand(Builder& builder, const ProceduralBandInput& input)
{
    if (input.firstLine >= input.resolution || input.lines == 0) return;
    // Procedural.shader.json: Rows, Output, the textures, LinearRepeat; kernel Generate, 8 x 8 threads.
    constexpr auto module = Module::Procedural;
    const auto rows = given(builder, input.rows, module, 0), output = given(builder, input.output, module, 1);
    builder.resources[output].kind = kLbTexture;
    std::uint32_t textures[LIBERA_PIXEL_MAX_TEXTURES];
    for (auto slot = 0u; slot < LIBERA_PIXEL_MAX_TEXTURES; ++slot)
    {
        // The unused slots share one white texture.
        const auto same = slot > 0 && input.textures[slot] == input.textures[slot - 1];
        textures[slot] = same ? textures[slot - 1] : given(builder, input.textures[slot], module, 2 + slot);
        builder.resources[textures[slot]].kind = kLbTexture;
    }
    const auto bound = bind(builder, {rows, output});
    builder.bindings.insert(builder.bindings.end(), textures, textures + LIBERA_PIXEL_MAX_TEXTURES);
    builder.bindings.push_back(kLbUnbound);
    const auto constants = ProceduralConstants{input.stepCount, input.result, input.resolution, input.localTime, input.firstLine, {}};
    addDispatch(builder, module, 0, Stage::None, 0, bound, append(builder.data, &constants, sizeof constants), sizeof constants, (input.resolution + 7) / 8);
    builder.dispatches.back().groups[1] = (std::min(input.lines, input.resolution - input.firstLine) + 7) / 8;
}

} // namespace liberafx::gpu_work
