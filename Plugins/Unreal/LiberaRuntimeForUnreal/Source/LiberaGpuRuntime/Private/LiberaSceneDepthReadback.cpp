// #175 CPU scene-depth collision: the scene-depth kernel at a sampling step, read back asynchronously.
#include "Gpu/LiberaSceneDepthReadback.h"
#include "LiberaGpuAsyncReadback.h"
#include "LiberaGpuSceneDepth.h"

#include "FXRenderingUtils.h"
#include "RHIGPUReadback.h"
#include "RenderGraphUtils.h"
#include "SceneTexturesConfig.h"
#include "SceneView.h"
#include "SceneViewExtension.h"

struct FLiberaSceneDepthReadback::FShared
{
    static constexpr int32 Ring = 3;
    std::atomic<bool> bEnabled{false};
    // Render thread only.
    FLiberaGpuAsyncTextureReadback Readbacks[Ring]; // the scene renderer's graph records on workers (#306)
    FLiberaSceneDepthImage Pending[Ring]; // the camera of each copy in flight (Depth unused)
    bool bInFlight[Ring] = {};
    uint32 LastFrame = UINT32_MAX;
    // Shared with the game thread under Lock.
    FCriticalSection Lock;
    FLiberaSceneDepthImage Latest;
    bool bFresh = false;

    // Render thread: copies every finished readback out (the newest one wins) and returns a free slot, or -1.
    int32 Collect()
    {
        auto free = -1;
        for (auto index = 0; index < Ring; ++index)
        {
            if (bInFlight[index] && Readbacks[index].IsReady())
            {
                auto pitch = 0;
                const auto* texels = static_cast<const float*>(Readbacks[index].Get().Lock(pitch));
                if (texels && pitch >= Pending[index].Width)
                {
                    FScopeLock scope(&Lock);
                    Latest = Pending[index];
                    Latest.Depth.SetNumUninitialized(Latest.Width * Latest.Height);
                    for (auto row = 0; row < Latest.Height; ++row)
                        FMemory::Memcpy(Latest.Depth.GetData() + row * Latest.Width, texels + row * pitch, Latest.Width * sizeof(float));
                    bFresh = true;
                }
                Readbacks[index].Get().Unlock();
                bInFlight[index] = false;
            }
            if (!bInFlight[index] && free < 0) free = index;
        }
        return free;
    }
};

class FLiberaSceneDepthReadbackExtension final : public FSceneViewExtensionBase
{
public:
    FLiberaSceneDepthReadbackExtension(const FAutoRegister& autoRegister, TSharedRef<FLiberaSceneDepthReadback::FShared, ESPMode::ThreadSafe> shared,
        FSceneInterface* scene)
        : FSceneViewExtensionBase(autoRegister), Shared(MoveTemp(shared)), Scene(scene) {}

    void SetupViewFamily(FSceneViewFamily&) override {}
    void SetupView(FSceneViewFamily&, FSceneView&) override {}
    void BeginRenderViewFamily(FSceneViewFamily&) override {}

    void PostRenderBasePassDeferred_RenderThread(FRDGBuilder& graph, FSceneView& view, const FRenderTargetBindingSlots&,
        TRDGUniformBufferRef<FSceneTextureUniformParameters> sceneTextures) override
    {
        auto& shared = *Shared;
        if (!shared.bEnabled.load() || !sceneTextures || !view.Family || view.Family->Scene != Scene || view.bIsSceneCapture ||
            view.bIsReflectionCapture || view.bIsPlanarReflection)
            return;
        // One copy a frame: the family's first eligible view (the player's camera).
        if (shared.LastFrame == view.Family->FrameNumber) return;
        shared.LastFrame = view.Family->FrameNumber;
        const auto free = shared.Collect();
        auto* deviceDepth = sceneTextures->GetParameters()->SceneDepthTexture;
        const auto rect = UE::FXRenderingUtils::GetRawViewRectUnsafe(view);
        if (free < 0 || !deviceDepth || rect.Width() <= 0 || rect.Height() <= 0) return;
        const auto step = FMath::Max(1, FMath::DivideAndRoundUp(FMath::Max(rect.Width(), rect.Height()), FLiberaSceneDepthReadback::kMaxSide));
        const auto size = FIntPoint(rect.Width() / step, rect.Height() / step);
        if (size.X <= 0 || size.Y <= 0) return;
        auto output = graph.CreateTexture(FRDGTextureDesc::Create2D(size, PF_R32_FLOAT, FClearValueBinding::Black,
            TexCreate_ShaderResource | TexCreate_UAV), TEXT("LiberaFx.CpuSceneDepth"));
        auto* parameters = graph.AllocParameters<FLiberaSceneDepthLinearizeCS::FParameters>();
        parameters->LiberaSceneDepthDepth = deviceDepth;
        parameters->LiberaSceneDepthOutput = graph.CreateUAV(output);
        parameters->LiberaSceneDepthSize = FUintVector4(uint32(size.X), uint32(size.Y), uint32(rect.Min.X), uint32(rect.Min.Y));
        parameters->LiberaSceneDepthTransform = view.InvDeviceZToWorldZTransform;
        // Reversed depth (far = 0), sampled every step-th texel.
        parameters->LiberaSceneDepthFlags = FVector4f(1, 0, float(step), 0);
        auto shader = TShaderMapRef<FLiberaSceneDepthLinearizeCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaFx.CpuSceneDepth"), shader, parameters,
            FComputeShaderUtils::GetGroupCount(size, FIntPoint(8, 8)));
        shared.Readbacks[free].Enqueue(graph, output, TEXT("LiberaFx.CpuSceneDepth"));
        auto& pending = shared.Pending[free];
        pending.Width = size.X;
        pending.Height = size.Y;
        pending.CameraToWorld = view.ViewMatrices.GetViewToWorld().GetTransposed();
        const auto& projection = view.ViewMatrices.GetViewToClipNoAA();
        const auto mark = LiberaSceneDepthMark(projection);
        pending.P00 = mark * float(projection.M[0][0]);
        pending.P11 = mark * float(projection.M[1][1]);
        shared.bInFlight[free] = true;
    }

private:
    TSharedRef<FLiberaSceneDepthReadback::FShared, ESPMode::ThreadSafe> Shared;
    FSceneInterface* Scene = nullptr;
};

FLiberaSceneDepthReadback::FLiberaSceneDepthReadback(FSceneInterface* scene)
    : Shared(MakeShared<FShared, ESPMode::ThreadSafe>())
{
    if (scene) Extension = FSceneViewExtensions::NewExtension<FLiberaSceneDepthReadbackExtension>(Shared.ToSharedRef(), scene);
}

FLiberaSceneDepthReadback::~FLiberaSceneDepthReadback()
{
    Shared->bEnabled = false;
    // The readbacks belong to the render thread: release them there, after any pass that still uses them.
    ENQUEUE_RENDER_COMMAND(LiberaSceneDepthReadbackRelease)([shared = Shared, extension = Extension](FRHICommandListImmediate&) {});
}

void FLiberaSceneDepthReadback::SetEnabled(bool enabled)
{
    Shared->bEnabled = enabled;
}

bool FLiberaSceneDepthReadback::Consume(FLiberaSceneDepthImage& out)
{
    FScopeLock scope(&Shared->Lock);
    if (!Shared->bFresh) return false;
    out = Shared->Latest;
    Shared->bFresh = false;
    return true;
}
