// Post Process composite shader (docs/design/post-process.md #112): the global shader class of the generated
// LiberaPostProcess.usf (Runtime/Shared/Shaders/PostProcess, post-process@1). IMPLEMENT_GLOBAL_SHADER lives in
// LiberaGpuShaders.cpp. Parameter names must match the generated .usf.
#pragma once

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphResources.h"
#include "ShaderParameterStruct.h"

class FLiberaPostProcessCompositeCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLiberaPostProcessCompositeCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaPostProcessCompositeCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, LiberaPostProcessSceneColor)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, LiberaPostProcessDistortion)
        SHADER_PARAMETER_SAMPLER(SamplerState, sampler_linear_clamp)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, LiberaPostProcessOutput)
        SHADER_PARAMETER(FUintVector4, LiberaPostProcessSize)
        SHADER_PARAMETER(FVector4f, LiberaPostProcessInverseSize)
        SHADER_PARAMETER(FVector4f, LiberaPostProcessBlock0)
        SHADER_PARAMETER(FVector4f, LiberaPostProcessBlock1)
        SHADER_PARAMETER(FVector4f, LiberaPostProcessBlock2)
        SHADER_PARAMETER(FVector4f, LiberaPostProcessBlock3)
        SHADER_PARAMETER(FVector4f, LiberaPostProcessOptions)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
