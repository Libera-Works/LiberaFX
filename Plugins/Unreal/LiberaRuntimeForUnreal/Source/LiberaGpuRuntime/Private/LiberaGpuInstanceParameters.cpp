// #300 (docs/design/shared-materials.md, section 4): named material parameters of every GPU-written sprite and model instance.
#include "LiberaGpuShaders.h"
#include "LiberaGpuStages.h"
#include "LiberaGpuWork.h"
#include "Gpu/LiberaGpuCpuSprites.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <array>
#include <atomic>

static std::atomic<uint64> GLiberaInstanceParameterDispatches{0};

uint64 LiberaGpuInstanceParameterDispatches()
{
    return GLiberaInstanceParameterDispatches.load(std::memory_order_relaxed);
}

void LiberaGpuSetStepParameters(FLiberaGpuFlowStep& step, const liberafx::draw::MaterialParameters& parameters)
{
    step.ParameterFirstChannel = int32(parameters.firstChannel);
    step.ParameterOffsets.Reset();
    step.ParameterValues.Reset();
    for (const auto& block : parameters.blocks)
    {
        step.ParameterOffsets.Add(block.offset);
        step.ParameterValues.Append(block.value, 4);
    }
    step.ParameterAnimationBlock = int32(parameters.animation());
}

int32 LiberaGpuStepPort(const FLiberaGpuFlowStep& step, int64 channel)
{
    const auto block = int32(channel - step.ParameterFirstChannel) / 4;
    return channel >= step.ParameterFirstChannel && step.ParameterOffsets.IsValidIndex(block) && step.ParameterOffsets[block] >= 0
        ? block : INDEX_NONE;
}

float LiberaGpuUnitsPerMetre(const FMatrix44f& effectToHost)
{
    return FVector3f(effectToHost.M[0][0], effectToHost.M[0][1], effectToHost.M[0][2]).Size();
}

FRDGBufferRef AddLiberaGpuInstanceParameters(FRDGBuilder& graph, const FLiberaGpuFlowStep& step, FRDGBufferRef outputs,
    const FMatrix44f& effectToHost, int32 count, int32 parts, bool partMajor, FRDGBufferSRVRef order, bool sorted, FLiberaGpuStages* stages)
{
    const auto blocks = step.ParameterOffsets.Num();
    if (blocks == 0 || blocks > int32(liberafx::draw::kLbMaxMaterialParameterBlocks) || step.ParameterValues.Num() != blocks * 4)
        return nullptr;
    std::array<liberafx::draw::MaterialParameterBlock, liberafx::draw::kLbMaxMaterialParameterBlocks> copies;
    for (auto block = 0; block < blocks; ++block)
    {
        copies[block].offset = step.ParameterOffsets[block];
        FMemory::Memcpy(copies[block].value, &step.ParameterValues[block * 4], sizeof(copies[block].value));
    }
    auto from = liberafx::draw::MaterialParameterPass{};
    from.blocks = copies.data();
    from.blockCount = uint32(blocks);
    from.firstChannel = uint32(step.ParameterFirstChannel);
    from.animation = step.ParameterAnimationBlock;
    from.capacity = uint32(count);
    from.outputStride = uint32(step.RenderStride);
    from.parts = uint32(parts);
    from.partMajor = partMajor;
    from.ordered = sorted;
    from.effectToHost = &effectToHost.M[0][0];
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    const auto channels = liberafx::gpu_work::addInstanceParameters(builder, from, 0, 1);
    if (channels == liberafx::gpu_work::kLbUnbound) return nullptr;
    GLiberaInstanceParameterDispatches.fetch_add(1, std::memory_order_relaxed);
    const FLiberaGpuWorkInput given[]{{outputs, nullptr}, {order->GetParent(), order}};
    return AddLiberaGpuWork(graph, builder.view(), given, stages)[int32(channels)];
}
