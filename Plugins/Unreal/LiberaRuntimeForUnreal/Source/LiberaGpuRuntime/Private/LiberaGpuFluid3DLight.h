#pragma once
#include "GlobalShader.h"
#include "ShaderParameterStruct.h"
#include "RenderGraphUtils.h"
#include "liberafx/engine/Fields/LbFluid3DLight.h"

// The light on a Fluid 3D (docs/design/fluid-3d-light.md, #349). The shaders are generated from Core/Shared/Shaders/Fluid3DLight
// and Fluid3DVolumeLit: never edit LiberaFluid3DLight.usf or LiberaFluid3DVolumeLit.usf. A fluid without light uses none of this.
// What fills the grid is a list of Core's (gpu_work::addFluid3DLight, #574); here are its textures, when it is made, and the lit draw.

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaFluid3DLitParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture3D, LiberaFluid3DLitFields)
    SHADER_PARAMETER_RDG_TEXTURE(Texture3D, LiberaFluid3DLitHeat)
    SHADER_PARAMETER_RDG_TEXTURE(Texture3D, LiberaFluid3DLitLightGrid)
    SHADER_PARAMETER_SAMPLER(SamplerState, LiberaFluid3DLitLinear)
    SHADER_PARAMETER(FMatrix44f, LiberaFluid3DLitDomainToHost)
    SHADER_PARAMETER(FMatrix44f, LiberaFluid3DLitViewProjection)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitPreViewTranslation)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitCamera)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitGrid)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitDomain)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitColor)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitLook)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitLight)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitSunDirection)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitSun)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitAmbient)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitShadowColor)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitSmokeColor)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LiberaFluid3DLitSceneDepth)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitScene)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitSceneMap)
    SHADER_PARAMETER(FVector4f, LiberaFluid3DLitForward)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

#define LIBERA_FLUID3D_LIGHT_SHADER(ClassName, Parameters) \
class ClassName final : public FGlobalShader \
{ \
public: \
    DECLARE_GLOBAL_SHADER(ClassName); \
    SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
    using FParameters = Parameters; \
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
    { \
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); \
    } \
};
LIBERA_FLUID3D_LIGHT_SHADER(FLiberaFluid3DLitVS, FLiberaFluid3DLitParameters)
LIBERA_FLUID3D_LIGHT_SHADER(FLiberaFluid3DLitPS, FLiberaFluid3DLitParameters)
#undef LIBERA_FLUID3D_LIGHT_SHADER

/// The light of one fluid. Render thread only. The grid is made by the first camera that draws the fluid after a step or after
/// the light changed, and every camera reads it; a fluid that nobody sees makes none.
struct FLiberaFluid3DLight
{
    // The scene's light with `towards` in host axes; from the game thread with each placement.
    liberafx::gpu::Fluid3DSceneLight Scene;
    liberafx::draw::BoxLights EffectLights; // of Light Renderers, chosen on the game thread for where the box is then
    // The version of the plan that the grid was made from; 0 after a step: the smoke moved.
    uint32 MadeFrom = 0;

    // False: this fluid is not lit. True: LightGrid holds the light on the smoke, and Plan its draw constants.
    bool Update(FRDGBuilder& graph, const liberafx::gpu::Fluid3DSettings& settings, const FMatrix44f& domainToHost,
        FRDGTextureRef fields, FRDGTextureRef heat, FRDGTextureRef& lightGrid);
    void Reset() { Grid.SafeRelease(); MadeFrom = 0; }

    liberafx::gpu::Fluid3DLightPlan Plan;

private:
    TRefCountPtr<IPooledRenderTarget> Grid;
};
