// #168 per-particle sort of a GPU Sprite / Model renderer (docs/design/particle-sort.md): after the renderer's Render
// Graph, LiberaGpuParticleSort.usf (shader SDK gpu-particle-sort) writes one key per entry of a power-of-two table and
// a bitonic network sorts it; the instance kernels then draw slot Order[rank].y at rank.
#include "LiberaGpuState.h"

class FLiberaGpuParticleSortKeysCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuParticleSortKeysCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuParticleSortKeysCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Runtime/Shared/Shaders/GpuParticleSort (gpu-particle-sort).
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LiberaSortParticle>, LiberaGpuParticleSortParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuParticleSortOutputs)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, LiberaGpuParticleSortKeys)
        SHADER_PARAMETER(uint32, LiberaGpuParticleSortCapacity)
        SHADER_PARAMETER(FUintVector4, LiberaGpuParticleSortInfo)
        SHADER_PARAMETER(FUintVector4, LiberaGpuParticleSortPass)
        SHADER_PARAMETER_ARRAY(FVector4f, LiberaGpuParticleSortCamera, [2])
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuParticleSortKeysCS, "/LiberaGpu/Private/LiberaGpuParticleSort.usf", "Keys", SF_Compute);

class FLiberaGpuParticleSortStepCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuParticleSortStepCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuParticleSortStepCS, FGlobalShader);
    using FParameters = FLiberaGpuParticleSortKeysCS::FParameters;
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuParticleSortStepCS, "/LiberaGpu/Private/LiberaGpuParticleSort.usf", "Step", SF_Compute);

FRDGBufferSRVRef AddLiberaGpuParticleSort(FRDGBuilder& graph, FRDGBufferSRVRef particles, FRDGBufferRef outputs,
    int32 count, const FLiberaGpuFlowStep& step, const FMatrix44f& view, bool& sorted)
{
    sorted = step.SortMode > 0 && step.SortMode < 5 && count > 1 && outputs;
    if (!sorted)
    {
        const uint32 dummy[2]{0, 0};
        return graph.CreateSRV(CreateStructuredBuffer(graph, TEXT("LiberaGpu.NoParticleOrder"), sizeof(dummy), 1, dummy, sizeof(dummy)));
    }
    const auto size = FMath::RoundUpToPowerOfTwo(uint32(count));
    const auto keys = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(8, size), TEXT("LiberaGpu.ParticleOrder"));
    const auto keysView = graph.CreateUAV(keys);
    const auto outputsView = graph.CreateSRV(outputs);
    const auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    // The Render View in effect space: columns Right, Up, Forward, Position (LiberaGpuRenderViewMatrix).
    const auto camera = FVector4f(view.M[0][3], view.M[1][3], view.M[2][3], 0);
    const auto forward = FVector4f(view.M[0][2], view.M[1][2], view.M[2][2], 0);
    const auto info = FUintVector4(uint32(step.RenderStride), uint32(step.RenderPositionSlot), uint32(step.SortMode), size);
    auto fill = [&](FLiberaGpuParticleSortKeysCS::FParameters* parameters, uint32 j, uint32 k)
    {
        parameters->LiberaGpuParticleSortParticles = particles;
        parameters->LiberaGpuParticleSortOutputs = outputsView;
        parameters->LiberaGpuParticleSortKeys = keysView;
        parameters->LiberaGpuParticleSortCapacity = uint32(count);
        parameters->LiberaGpuParticleSortInfo = info;
        parameters->LiberaGpuParticleSortPass = FUintVector4(j, k, 0, 0);
        parameters->LiberaGpuParticleSortCamera[0] = camera;
        parameters->LiberaGpuParticleSortCamera[1] = forward;
    };
    const auto groups = FIntVector(FMath::DivideAndRoundUp(size, 64u), 1, 1);
    auto* keysParameters = graph.AllocParameters<FLiberaGpuParticleSortKeysCS::FParameters>();
    fill(keysParameters, 0, 0);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.ParticleSort.Keys"),
        TShaderMapRef<FLiberaGpuParticleSortKeysCS>(shaderMap), keysParameters, groups);
    // log2(N)(log2(N)+1)/2 compare-exchange passes of the bitonic network.
    for (auto k = 2u; k <= size; k <<= 1)
        for (auto j = k >> 1; j > 0; j >>= 1)
        {
            auto* parameters = graph.AllocParameters<FLiberaGpuParticleSortKeysCS::FParameters>();
            fill(parameters, j, k);
            FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.ParticleSort.Step"),
                TShaderMapRef<FLiberaGpuParticleSortStepCS>(shaderMap), parameters, groups);
        }
    return graph.CreateSRV(keys);
}
