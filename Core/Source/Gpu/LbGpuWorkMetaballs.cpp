// The fused surface of GPU particles as work lists (docs/design/metaball-renderer.md, #574; GpuMetaball.lsl).
#include "LbGpuWorkBuild.h"

namespace liberafx::gpu_work {
namespace gpu_work_detail {

struct MetaballConstants {
    std::uint32_t capacity, outputStride, particleBase, particleLayout;
    std::uint32_t slots[4];
    float isoLevel, voxelSize;
    std::uint32_t maxGridResolution, maxVertices;
    float rows[3][4];
};
static_assert(sizeof(MetaballConstants) == 96);

} // namespace gpu_work_detail

using namespace gpu_work_detail;

auto addMetaballs(Builder& builder, const MetaballInput& input, const MetaballBuffers& buffers) -> SurfaceResources
{
    if (input.count == 0) return {};
    constexpr auto module = Module::Metaball;
    const auto resolution = std::clamp(input.maxGridResolution, 8u, 96u), cells = resolution * resolution * resolution;
    auto constants = MetaballConstants{input.count, input.outputStride, input.particleBase, input.particleLayout,
        {input.positionSlot, input.rightSlot, input.upSlot, input.colorSlot}, input.isoLevel, input.voxelSize, resolution, input.maxVertices, {}};
    std::memcpy(constants.rows, input.rows, sizeof constants.rows);
    const auto particles = given(builder, buffers.particles, module, 0), outputs = given(builder, buffers.outputs, module, 1);
    const auto table = given(builder, buffers.triangleTable, module, 2), bounds = made(builder, 4, 16, module, 3);
    const auto grid = made(builder, 4, cells * 5, module, 4), drawArgs = made(builder, 4, 4, module, 5);
    const auto vertices = made(builder, 64, input.maxVertices, module, 6);
    const auto bound = bind(builder, {particles, outputs, table, bounds, grid, drawArgs, vertices});
    const auto data = append(builder.data, &constants, sizeof constants);
    const auto march = (resolution - 1 + 3) / 4; // four cells a side of a group
    // Clear, ReduceBounds, FinalizeBounds, ClearGrid, Splat, March, FinalizeDraw
    const std::uint32_t groups[] = {1, groupsFor(input.count), 1, groupsFor(cells), groupsFor(input.count), march, 1};
    for (auto kernel = 0u; kernel < 7; ++kernel)
        addDispatch(builder, module, kernel, Stage::None, kernel, bound, data, sizeof constants, groups[kernel]);
    auto& cube = builder.dispatches[builder.dispatches.size() - 2];
    cube.groups[1] = cube.groups[2] = march;
    return {vertices, drawArgs};
}

} // namespace liberafx::gpu_work
