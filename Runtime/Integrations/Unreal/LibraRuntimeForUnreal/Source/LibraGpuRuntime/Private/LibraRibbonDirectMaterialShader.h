#pragma once

#include "MaterialShader.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "SceneView.h"
#include "ShaderParameterStruct.h"

// Pixel evaluation only: no CPU/GPU source identity, policy, epoch or ownership.
// Each backend independently validates/owns its material and geometry admission.
class FLibraGpuRibbonMaterialPS final : public FMaterialShader
{
public:
    DECLARE_SHADER_TYPE(FLibraGpuRibbonMaterialPS, Material);
    SHADER_USE_PARAMETER_STRUCT_WITH_LEGACY_BASE(FLibraGpuRibbonMaterialPS, FMaterialShader)
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FMaterialShaderPermutationParameters& parameters)
    {
        const auto& material = parameters.MaterialParameters;
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5) &&
            material.MaterialDomain == MD_Surface && material.BlendMode == BLEND_Translucent &&
            material.ShadingModels.HasOnlyShadingModel(MSM_Unlit) &&
            !material.bIsSubstrateMaterial && material.NumCustomizedUVs == 0;
    }
    void SetParameters(FRHIBatchedShaderParameters& parameters, const FSceneView& view,
        const FMaterialRenderProxy* proxy, const FMaterial& material)
    {
        FMaterialShader::SetParameters(parameters, proxy, material, view);
    }
    void CaptureMaterialParameters(FRHIBatchedShaderParameters& parameters,
        const FMaterialRenderProxy* proxy, const FMaterial& material, const FSceneInterface* scene)
    {
        FMaterialShader::SetParameters(parameters, proxy, material, scene);
    }
};
