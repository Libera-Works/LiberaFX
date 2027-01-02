// The fused surface of GPU particles as work lists (docs/design/metaball-renderer.md, #574; GpuMetaball.lsl).
#include "LbGpuWorkBuild.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

namespace liberafx::gpu_work {
namespace gpu_work_detail {

struct MetaballConstants {
    std::uint32_t capacity, outputStride, particleBase, particleLayout;
    std::uint32_t slots[4];
    float isoLevel, voxelSize;
    std::uint32_t maxGridResolution, maxVertices;
    float rows[3][4];
    std::uint32_t shapeSlot;
    float shapeCore;
    std::uint32_t unused[2];
};
static_assert(sizeof(MetaballConstants) == 112);

} // namespace gpu_work_detail

using namespace gpu_work_detail;

auto addMetaballs(Builder& builder, const MetaballInput& input, const MetaballBuffers& buffers) -> SurfaceResources
{
    if (input.count == 0) return {};
    constexpr auto module = Module::Metaball;
    const auto resolution = std::clamp(input.maxGridResolution, 8u, 96u), cells = resolution * resolution * resolution;
    auto constants = MetaballConstants{input.count, input.outputStride, input.particleBase, input.particleLayout,
        {input.positionSlot, input.rightSlot, input.upSlot, input.colorSlot}, input.isoLevel, input.voxelSize, resolution, input.maxVertices, {},
        input.shapeSlot, metaball::SurfaceCore(input.isoLevel), {}};
    std::memcpy(constants.rows, input.rows, sizeof constants.rows);
    const auto particles = given(builder, buffers.particles, module, 0), outputs = given(builder, buffers.outputs, module, 1);
    const auto table = given(builder, buffers.triangleTable, module, 2), bounds = made(builder, 4, 16, module, 3);
    const auto grid = made(builder, 4, cells * 5, module, 4), drawArgs = made(builder, 4, 4, module, 5);
    const auto vertices = made(builder, 64, input.maxVertices, module, 6);
    const auto bound = bind(builder, {particles, outputs, table, bounds, grid, drawArgs, vertices});
    const auto data = append(builder.data, &constants, sizeof constants);
    const auto march = (resolution - 1 + 3) / 4; // four cells a side of a group
    // Clear, ReduceBounds, FinalizeBounds, ClearGrid, Splat, March, FinalizeDraw. Shapes (#489) have their own ReduceBounds (7) and Splat (8).
    const std::uint32_t groups[] = {1, groupsFor(input.count), 1, groupsFor(cells), groupsFor(input.count), march, 1};
    const auto shaped = input.shapeSlot != 0;
    const std::uint32_t kernels[] = {0, shaped ? 7u : 1u, 2, 3, shaped ? 8u : 4u, 5, 6};
    for (auto step = 0u; step < 7; ++step)
        addDispatch(builder, module, kernels[step], Stage::None, step, bound, data, sizeof constants, groups[step]);
    auto& cube = builder.dispatches[builder.dispatches.size() - 2];
    cube.groups[1] = cube.groups[2] = march;
    return {vertices, drawArgs};
}

} // namespace liberafx::gpu_work
