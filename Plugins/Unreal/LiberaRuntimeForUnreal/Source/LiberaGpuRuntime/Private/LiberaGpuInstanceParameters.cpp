// #300 (docs/design/shared-materials.md, section 4): named material parameters of every GPU-written sprite and model instance.
#include "LiberaGpuShaders.h"
#include "LiberaGpuStages.h"
#include "Gpu/LiberaGpuCpuSprites.h"
#include "RenderGraphUtils.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <array>
#include <atomic>

class FLiberaGpuInstanceParametersCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuInstanceParametersCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuInstanceParametersCS, FGlobalShader);
    static constexpr int32 kLbOffsetVectors = int32(liberafx::draw::kLbMaxMaterialParameterBlocks + 3) / 4;
    static constexpr int32 kLbValueVectors = int32(liberafx::draw::kLbMaxMaterialParameterBlocks);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Core/Shared/Shaders/GpuInstanceParameters (gpu-instance-parameters).
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuParametersOutputs)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LiberaGpuParametersOrder)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuParametersChannels)
        SHADER_PARAMETER(uint32, LiberaGpuParametersCapacity)
        SHADER_PARAMETER(uint32, LiberaGpuParametersOutputStride)
        SHADER_PARAMETER(uint32, LiberaGpuParametersBlocks)
        SHADER_PARAMETER(uint32, LiberaGpuParametersBase)
        SHADER_PARAMETER(FUintVector4, LiberaGpuParametersInfo)
        SHADER_PARAMETER_ARRAY(FUintVector4, LiberaGpuParametersOffsets, [kLbOffsetVectors])
        SHADER_PARAMETER_ARRAY(FVector4f, LiberaGpuParametersValues, [kLbValueVectors])
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuInstanceParametersCS, "/LiberaGpu/Private/LiberaGpuInstanceParameters.usf", "Write", SF_Compute);

// #375: the kernel of a draw that passes World Offset or World Direction.
class FLiberaGpuInstanceParametersWorldCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuInstanceParametersWorldCS);
    using FParameters = FLiberaGpuInstanceParametersCS::FParameters;
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuInstanceParametersWorldCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return FLiberaGpuInstanceParametersCS::ShouldCompilePermutation(parameters);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuInstanceParametersWorldCS, "/LiberaGpu/Private/LiberaGpuInstanceParameters.usf", "WriteWorld", SF_Compute);

LIBERA_GPU_STAGE_PASS(FLiberaGpuInstanceParametersStagePass, FLiberaGpuInstanceParametersCS::FParameters)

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
    if (blocks == 0 || blocks > FLiberaGpuInstanceParametersCS::kLbValueVectors || step.ParameterValues.Num() != blocks * 4)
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
    auto constants = liberafx::draw::MaterialParameterConstants{};
    if (!liberafx::draw::materialParameterConstants(from, constants)) return nullptr;
    const auto instanceCount = count * parts;
    const auto channels = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(instanceCount) * uint32(blocks)),
        TEXT("LiberaGpu.InstanceParameters"));
    auto* pass = graph.AllocParameters<FLiberaGpuInstanceParametersCS::FParameters>();
    pass->LiberaGpuParametersOutputs = graph.CreateSRV(outputs);
    pass->LiberaGpuParametersOrder = order;
    pass->LiberaGpuParametersChannels = graph.CreateUAV(channels);
    pass->LiberaGpuParametersCapacity = constants.capacity;
    pass->LiberaGpuParametersOutputStride = constants.outputStride;
    pass->LiberaGpuParametersBlocks = constants.blocks;
    pass->LiberaGpuParametersBase = constants.base;
    FMemory::Memcpy(&pass->LiberaGpuParametersInfo, constants.info, sizeof(constants.info));
    FMemory::Memcpy(&pass->LiberaGpuParametersOffsets[0], constants.offsets, sizeof(constants.offsets));
    FMemory::Memcpy(&pass->LiberaGpuParametersValues[0], constants.values, sizeof(constants.values));
    const auto* shaders = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    const auto dispatch = [&](const auto& shader)
    {
        AddLiberaGpuStageDispatch<FLiberaGpuInstanceParametersStagePass>(graph, stages, ELiberaGpuStage::InstanceParameters, 0,
            RDG_EVENT_NAME("LiberaGpu.InstanceParameters"), shader, pass,
            FIntVector(FMath::DivideAndRoundUp(instanceCount, 64), 1, 1));
    };
    const auto world = LiberaGpuStepPort(step, liberafx::draw::kLbWorldOffsetChannel) != INDEX_NONE ||
        LiberaGpuStepPort(step, liberafx::draw::kLbWorldDirectionChannel) != INDEX_NONE;
    if (world) dispatch(TShaderMapRef<FLiberaGpuInstanceParametersWorldCS>(shaders));
    else dispatch(TShaderMapRef<FLiberaGpuInstanceParametersCS>(shaders));
    GLiberaInstanceParameterDispatches.fetch_add(1, std::memory_order_relaxed);
    return channels;
}
