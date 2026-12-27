// #168 per-particle sort of a GPU Sprite / Model renderer (docs/design/particle-sort.md): after the renderer's Render Graph,
// Core's list (gpu_work::addParticleSort, #574) sorts one (key, slot) per entry of a power-of-two table; the instance kernels then
// draw slot Order[rank].y at rank.
#include "LiberaGpuState.h"
#include "LiberaGpuStages.h"
#include "LiberaGpuWork.h"

FRDGBufferSRVRef AddLiberaGpuParticleSort(FRDGBuilder& graph, FRDGBufferSRVRef particles, FRDGBufferRef outputs,
    int32 count, const FLiberaGpuFlowStep& step, const FMatrix44f& view, bool& sorted, const uint32* planOverride,
    uint32 particleBase, FLiberaGpuStages* stages)
{
    auto input = liberafx::gpu_work::SortInput{};
    input.count = uint32(count);
    input.particleBase = particleBase;
    input.particleLayout = step.ParticleLayout;
    input.outputStride = uint32(step.RenderStride);
    input.positionSlot = uint32(step.RenderPositionSlot);
    input.mode = uint32(step.SortMode);
    input.method = uint32(step.SortMethod);
    input.resolution = uint32(step.SortResolution);
    input.hasBox = step.bSortBox;
    for (auto axis = 0; axis < 3; ++axis)
    {
        input.boxCenter[axis] = step.SortBoxCenter[axis];
        input.boxExtent[axis] = step.SortBoxExtent[axis];
    }
    for (auto cell = 0; cell < 16; ++cell) input.view[cell] = view.M[cell / 4][cell % 4]; // LiberaGpuRenderViewMatrix
    input.plan = planOverride;

    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    const auto order = outputs ? liberafx::gpu_work::addParticleSort(builder, input, 0, 1) : liberafx::gpu_work::kLbUnbound;
    sorted = order != liberafx::gpu_work::kLbUnbound;
    if (!sorted)
    {
        const uint32 dummy[2]{0, 0};
        return graph.CreateSRV(CreateStructuredBuffer(graph, TEXT("LiberaGpu.NoParticleOrder"), sizeof(dummy), 1, dummy, sizeof(dummy)));
    }
    const FLiberaGpuWorkInput given[]{{particles->GetParent(), particles}, {outputs, nullptr}};
    return graph.CreateSRV(AddLiberaGpuWork(graph, builder.view(), given, stages)[int32(order)]);
}
