// GPU Metaball Renderer (docs/design/metaball-renderer.md): dispatches the Shader SDK
// LiberaGpuMetaball.usf compute kernels (Clear -> ReduceBounds -> FinalizeBounds -> ClearGrid -> Splat -> March)
// to extract an iso-surface triangle mesh on the GPU with zero CPU readback.
#include "LiberaGpuState.h"

class FLiberaGpuMetaballClearCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuMetaballClearCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuMetaballClearCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballBounds)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballDrawArgs)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuMetaballClearCS, "/LiberaGpu/Private/LiberaGpuMetaball.usf", "Clear", SF_Compute);

class FLiberaGpuMetaballReduceBoundsCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuMetaballReduceBoundsCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuMetaballReduceBoundsCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LiberaMetaballParticle>, LiberaGpuMetaballParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuMetaballOutputs)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballBounds)
        SHADER_PARAMETER(uint32, LiberaGpuMetaballCapacity)
        SHADER_PARAMETER(uint32, LiberaGpuMetaballOutputStride)
        SHADER_PARAMETER(FUintVector4, LiberaGpuMetaballSlots)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuMetaballReduceBoundsCS, "/LiberaGpu/Private/LiberaGpuMetaball.usf", "ReduceBounds", SF_Compute);

class FLiberaGpuMetaballFinalizeBoundsCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuMetaballFinalizeBoundsCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuMetaballFinalizeBoundsCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballBounds)
        SHADER_PARAMETER(float, LiberaGpuMetaballVoxelSize)
        SHADER_PARAMETER(uint32, LiberaGpuMetaballMaxGridResolution)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuMetaballFinalizeBoundsCS, "/LiberaGpu/Private/LiberaGpuMetaball.usf", "FinalizeBounds", SF_Compute);

class FLiberaGpuMetaballClearGridCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuMetaballClearGridCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuMetaballClearGridCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballBounds)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballGrid)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuMetaballClearGridCS, "/LiberaGpu/Private/LiberaGpuMetaball.usf", "ClearGrid", SF_Compute);

class FLiberaGpuMetaballSplatCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuMetaballSplatCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuMetaballSplatCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LiberaMetaballParticle>, LiberaGpuMetaballParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuMetaballOutputs)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballBounds)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballGrid)
        SHADER_PARAMETER(uint32, LiberaGpuMetaballCapacity)
        SHADER_PARAMETER(uint32, LiberaGpuMetaballOutputStride)
        SHADER_PARAMETER(FUintVector4, LiberaGpuMetaballSlots)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuMetaballSplatCS, "/LiberaGpu/Private/LiberaGpuMetaball.usf", "Splat", SF_Compute);

class FLiberaGpuMetaballMarchCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuMetaballMarchCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuMetaballMarchCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int32>, LiberaGpuMetaballTriTable)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballBounds)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballGrid)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballDrawArgs)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<LiberaMetaballVertex>, LiberaGpuMetaballVertices)
        SHADER_PARAMETER(float, LiberaGpuMetaballIsoLevel)
        SHADER_PARAMETER(uint32, LiberaGpuMetaballMaxVertices)
        SHADER_PARAMETER_ARRAY(FVector4f, LiberaGpuMetaballRows, [3])
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuMetaballMarchCS, "/LiberaGpu/Private/LiberaGpuMetaball.usf", "March", SF_Compute);
