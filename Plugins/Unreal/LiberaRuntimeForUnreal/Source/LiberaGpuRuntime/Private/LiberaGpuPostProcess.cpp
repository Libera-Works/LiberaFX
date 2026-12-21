// Post Process composite pass (docs/design/post-process.md #112): radial blur and distortion on Unreal's scene
// colour with the shared Composite kernel.
#include "LiberaGpuPostProcess.h"
#include "Render/LiberaGpuPostProcessPass.h"

#include "FXRenderingUtils.h"
#include "PostProcess/PostProcessInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "SceneRenderTargetParameters.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "SystemTextures.h"

void AddLiberaPostProcessPass(FRDGBuilder& Graph, const FSceneView& View, const FPostProcessingInputs& Inputs,
    const float Block[16], FRDGTextureRef Distortion, float DistortionScale)
{
    if (!Inputs.SceneTextures)
    {
        return;
    }
    const FRDGTextureRef sceneColor = Inputs.SceneTextures->GetParameters()->SceneColorTexture;
    // The view's rect in the (render-resolution) scene colour; upscaling happens later in post processing.
    const FIntRect rect = UE::FXRenderingUtils::GetRawViewRectUnsafe(View);
    if (!sceneColor || sceneColor->Desc.NumSamples > 1 || rect.Width() <= 0 || rect.Height() <= 0)
    {
        return;
    }
    const FIntPoint size = rect.Size();
    const FIntPoint sceneExtent = sceneColor->Desc.Extent;
    const bool hasDistortion = Distortion != nullptr;
    const FRDGTextureRef distortion = hasDistortion ? Distortion : GSystemTextures.GetBlackDummy(Graph);
    const FIntPoint distortionExtent = distortion->Desc.Extent;

    RDG_EVENT_SCOPE(Graph, "Libera.PostProcess");
    const FRDGTextureRef output = Graph.CreateTexture(FRDGTextureDesc::Create2D(size, PF_FloatRGBA, FClearValueBinding::Black,
        TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable), TEXT("Libera.PostProcess.Composite"));
    auto* parameters = Graph.AllocParameters<FLiberaPostProcessCompositeCS::FParameters>();
    parameters->LiberaPostProcessSceneColor = sceneColor;
    parameters->LiberaPostProcessDistortion = distortion;
    parameters->sampler_linear_clamp = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
    parameters->LiberaPostProcessOutput = Graph.CreateUAV(output);
    parameters->LiberaPostProcessSize = FUintVector4(uint32(size.X), uint32(size.Y), uint32(rect.Min.X), uint32(rect.Min.Y));
    parameters->LiberaPostProcessInverseSize = FVector4f(1.0f / float(FMath::Max(sceneExtent.X, 1)),
        1.0f / float(FMath::Max(sceneExtent.Y, 1)), DistortionScale / float(FMath::Max(distortionExtent.X, 1)),
        DistortionScale / float(FMath::Max(distortionExtent.Y, 1)));
    parameters->LiberaPostProcessBlock0 = FVector4f(Block[0], Block[1], Block[2], Block[3]);
    parameters->LiberaPostProcessBlock1 = FVector4f(Block[4], Block[5], Block[6], Block[7]);
    parameters->LiberaPostProcessBlock2 = FVector4f(Block[8], Block[9], Block[10], Block[11]);
    parameters->LiberaPostProcessBlock3 = FVector4f(Block[12], Block[13], Block[14], Block[15]);
    // x = 0: Unreal applies the colour part through FinalPostProcessSettings (ApplyLiberaPostProcess).
    parameters->LiberaPostProcessOptions = FVector4f(0.0f, hasDistortion ? 1.0f : 0.0f, 0.0f, 0.0f);
    const TShaderMapRef<FLiberaPostProcessCompositeCS> shader(GetGlobalShaderMap(View.GetFeatureLevel()));
    FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("Libera.PostProcess.Composite"), shader, parameters,
        FComputeShaderUtils::GetGroupCount(size, FIntPoint(8, 8)));

    // Back into the scene colour's view rect: a plain copy when the formats match, otherwise a draw that converts.
    if (sceneColor->Desc.Format == PF_FloatRGBA)
    {
        AddCopyTexturePass(Graph, output, sceneColor, FIntPoint::ZeroValue, rect.Min, size);
    }
    else
    {
        AddDrawTexturePass(Graph, FScreenPassViewInfo(View), FScreenPassTexture(output, FIntRect(FIntPoint::ZeroValue, size)),
            FScreenPassRenderTarget(sceneColor, rect, ERenderTargetLoadAction::ELoad));
    }
}
