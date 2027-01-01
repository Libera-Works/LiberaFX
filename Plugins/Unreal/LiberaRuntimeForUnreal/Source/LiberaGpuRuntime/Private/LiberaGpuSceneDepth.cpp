// Scene Depth capture and slot mapping (docs/design/world-layers.md W7c).
#include "LiberaGpuSceneDepth.h"

#include "FXRenderingUtils.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"

void LiberaCaptureSceneDepth(FRDGBuilder& graph, const FSceneView& view, FRDGTextureRef deviceDepth, FLiberaGpuSceneDepth& capture)
{
    // The view's rect in the (render-resolution) scene depth texture.
    const auto rect = UE::FXRenderingUtils::GetRawViewRectUnsafe(view);
    if (!deviceDepth || rect.Width() <= 0 || rect.Height() <= 0) return;
    const auto size = rect.Size();
    auto output = capture.Texture.IsValid() && capture.Texture->GetDesc().Extent == size
        ? graph.RegisterExternalTexture(capture.Texture)
        : graph.CreateTexture(FRDGTextureDesc::Create2D(size, PF_R32_FLOAT, FClearValueBinding::Black,
            TexCreate_ShaderResource | TexCreate_UAV), TEXT("LiberaGpu.SceneDepth"));
    auto parameters = graph.AllocParameters<FLiberaSceneDepthLinearizeCS::FParameters>();
    parameters->LiberaSceneDepthDepth = deviceDepth;
    parameters->LiberaSceneDepthOutput = graph.CreateUAV(output);
    parameters->LiberaSceneDepthSize = FUintVector4(uint32(size.X), uint32(size.Y), uint32(rect.Min.X), uint32(rect.Min.Y));
    parameters->LiberaSceneDepthTransform = view.InvDeviceZToWorldZTransform;
    // Unreal always uses reversed depth: the far plane (nothing drawn) is 0.
    parameters->LiberaSceneDepthFlags = FVector4f(1, 0, 0, 0);
    auto shader = TShaderMapRef<FLiberaSceneDepthLinearizeCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.SceneDepth"), shader, parameters,
        FComputeShaderUtils::GetGroupCount(size, FIntPoint(8, 8)));
    graph.QueueTextureExtraction(output, &capture.Texture, ERHIAccess::SRVMask);
    capture.WorldToView = view.ViewMatrices.GetWorldToView().GetTransposed();
    const auto& projection = view.ViewMatrices.GetViewToClipNoAA();
    const auto mark = LiberaSceneDepthMark(projection);
    capture.P00 = mark * float(projection.M[0][0]);
    capture.P11 = mark * float(projection.M[1][1]);
}
