// The buffer Radial Blur (#556, docs/design/post-process.md §10): one rectangle for each place, with the generated LiberaRadialBlur.usf.
#include "Render/LiberaRadialBlurPass.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "FXRenderingUtils.h"
#include "GlobalShader.h"
#include "Misc/EngineVersionComparison.h"
#include "PostProcess/PostProcessInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "SceneView.h"
#include "SceneRenderTargetParameters.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#if !UE_VERSION_OLDER_THAN(5, 9, 0)
#include "PostProcess/MobilePostProcessInputs.h"
#endif

FRDGTextureRef LiberaSceneDepthOf(const FPostProcessingInputs& Inputs)
{
    return Inputs.SceneTextures ? Inputs.SceneTextures->GetParameters()->SceneDepthTexture : nullptr;
}

FRDGTextureRef LiberaSceneDepthOf([[maybe_unused]] const FMobilePostProcessingInputs& Inputs)
{
#if UE_VERSION_OLDER_THAN(5, 9, 0)
    return nullptr; // the engine keeps the type to itself: the blur also takes what stands in front of it
#else
    return Inputs.SceneTextures ? Inputs.SceneTextures->GetParameters()->SceneDepthTexture : nullptr;
#endif
}

// Mobile draws it too, where a vertex shader can read a buffer.
static bool CanDrawLiberaRadialBlur(EShaderPlatform platform)
{
    return IsFeatureLevelSupported(platform, ERHIFeatureLevel::SM5) || FDataDrivenShaderPlatformInfo::GetSupportsVertexShaderSRVs(platform);
}

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaRadialBlurParameters, )
    // Generated from Core/Shared/Shaders/RadialBlur (radial-blur).
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaRadialBlurPoints)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, LiberaRadialBlurSceneDepth)
    SHADER_PARAMETER_SAMPLER(SamplerState, LiberaRadialBlurPointClamp)
    SHADER_PARAMETER(FVector4f, LiberaRadialBlurView)
    SHADER_PARAMETER(FVector4f, LiberaRadialBlurDepthRead)
    SHADER_PARAMETER(FVector4f, LiberaRadialBlurDepthMap)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

#define LIBERA_RADIAL_BLUR_SHADER(ClassName) \
class ClassName final : public FGlobalShader \
{ \
public: \
    DECLARE_GLOBAL_SHADER(ClassName); \
    SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
    using FParameters = FLiberaRadialBlurParameters; \
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
    { \
        return CanDrawLiberaRadialBlur(parameters.Platform); \
    } \
};
LIBERA_RADIAL_BLUR_SHADER(FLiberaRadialBlurVS)
LIBERA_RADIAL_BLUR_SHADER(FLiberaRadialBlurPS)
#undef LIBERA_RADIAL_BLUR_SHADER
IMPLEMENT_GLOBAL_SHADER(FLiberaRadialBlurVS, "/LiberaGpu/Private/LiberaRadialBlur.usf", "PlaceVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FLiberaRadialBlurPS, "/LiberaGpu/Private/LiberaRadialBlur.usf", "PlacePS", SF_Pixel);

namespace
{
constexpr float kLbUnitsPerMetre = 100;

// LiberaRadialBlurDistance: from the depth texture to metres. SceneDepth = z * T.x + T.y + 1 / (z * T.z - T.w).
FVector4f DepthRead(const FVector4f& T)
{
    if (T.Z != 0) return FVector4f(1 / (T.Z * kLbUnitsPerMetre), -T.W / T.Z, 0, 0);
    return T.X != 0 ? FVector4f(T.X / kLbUnitsPerMetre, T.Y / T.X, 1, 0) : FVector4f(0, 0, 1, 0);
}
}

void AddLiberaRadialBlurPass(FRDGBuilder& Graph, const FSceneView& View, FRDGTextureRef SceneDepth, TConstArrayView<FVector4f> Places,
    FRHITexture* Destination)
{
    if (!Destination) return;
    const FRDGTextureRef output = Graph.RegisterExternalTexture(CreateRenderTarget(Destination, TEXT("Libera.RadialBlur")));
    AddClearRenderTargetPass(Graph, output, FLinearColor::Transparent);
    const auto count = uint32(Places.Num() / 3);
    if (count == 0 || !CanDrawLiberaRadialBlur(View.GetShaderPlatform())) return;
    const auto viewRect = UE::FXRenderingUtils::GetRawViewRectUnsafe(View);
    const auto depth = SceneDepth && SceneDepth->Desc.NumSamples == 1 ? SceneDepth : nullptr;
    auto rows = TArray<FVector4f>(Places);
    if (!depth)
        for (auto row = 2; row < rows.Num(); row += 3) rows[row].X = 0;
    const auto extent = depth ? FVector2f(depth->Desc.Extent) : FVector2f(1, 1);
    const auto size = output->Desc.Extent;

    auto* parameters = Graph.AllocParameters<FLiberaRadialBlurParameters>();
    parameters->LiberaRadialBlurPoints = Graph.CreateSRV(CreateStructuredBuffer(Graph, TEXT("Libera.RadialBlur.Places"), sizeof(FVector4f), rows.Num(),
        rows.GetData(), rows.Num() * sizeof(FVector4f)));
    parameters->LiberaRadialBlurSceneDepth = depth ? depth : GSystemTextures.GetBlackDummy(Graph);
    parameters->LiberaRadialBlurPointClamp = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
    parameters->LiberaRadialBlurView = FVector4f(1.0f / size.X, 1.0f / size.Y, float(viewRect.Width()) / FMath::Max(viewRect.Height(), 1), -1);
    parameters->LiberaRadialBlurDepthRead = DepthRead(View.InvDeviceZToWorldZTransform);
    parameters->LiberaRadialBlurDepthMap = FVector4f(viewRect.Width() / extent.X, viewRect.Height() / extent.Y, viewRect.Min.X / extent.X, viewRect.Min.Y / extent.Y);
    parameters->RenderTargets[0] = FRenderTargetBinding(output, ERenderTargetLoadAction::ELoad);
    const auto shaderMap = GetGlobalShaderMap(View.GetFeatureLevel());
    const TShaderMapRef<FLiberaRadialBlurVS> vertexShader(shaderMap);
    const TShaderMapRef<FLiberaRadialBlurPS> pixelShader(shaderMap);
    Graph.AddPass(RDG_EVENT_NAME("Libera.RadialBlur.Places %u", count), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, size, count](FRHICommandList& commandList)
        {
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            pipeline.BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_One, BO_Add, BF_One, BF_One>::GetRHI();
            pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
            pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
            pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
            pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
            pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
            pipeline.PrimitiveType = PT_TriangleList;
            SetGraphicsPipelineState(commandList, pipeline, 0);
            commandList.SetViewport(0, 0, 0, size.X, size.Y, 1);
            SetShaderParameters(commandList, vertexShader, vertexShader.GetVertexShader(), *parameters);
            SetShaderParameters(commandList, pixelShader, pixelShader.GetPixelShader(), *parameters);
            commandList.SetStreamSource(0, nullptr, 0);
            commandList.DrawPrimitive(0, count * 2, 1);
        });
}
