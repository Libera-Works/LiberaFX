#include "LiberaPostProcessViewExtension.h"
#include "LiberaCpuSpriteBatches.h"

#include "LiberaGpuPostProcessPass.h"
#include "LiberaNativeRenderTargets.h"
#include "LiberaRenderTargetRegistry.h"
#include "Render/LiberaPostProcess.h"
#include "Render/LiberaPostProcessController.h"
#include "Render/LiberaPostProcessViewBlocks.h"
#include "SceneView.h"
#include "Render/LiberaCameraProjection.h"
#include "Components/LiberaRenderViewsComponent.h"
#include "LiberaLodViews.h"
#include "LiberaDrawViews.h"

#include "liberafx/engine/Renderer/LbPostProcess.h"

FLiberaPostProcessViewExtension::FLiberaPostProcessViewExtension(const FAutoRegister& AutoRegister, UWorld* InWorld,
    const ULiberaPostProcessSubsystem* InOwner, TSharedPtr<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe> InRenderTargets)
    : FWorldSceneViewExtension(AutoRegister, InWorld)
    , Owner(InOwner)
    , Blocks(MakeShared<FLiberaPostProcessViewBlocks, ESPMode::ThreadSafe>())
    , Screen(MakeShared<FLiberaPostProcessScreen, ESPMode::ThreadSafe>())
    , RenderTargets(MoveTemp(InRenderTargets))
{
}

bool FLiberaPostProcessViewExtension::MergeView(const FSceneView& View, float Block[16]) const
{
    const auto neutral = liberafx::post_process::neutral();
    FMemory::Memcpy(Block, neutral.data(), sizeof(float) * 16);
    const auto* owner = Owner.Get();
    const auto& projection = View.ViewMatrices.GetViewToClip();
    if (!owner || projection.M[1][1] <= 0 || projection.M[0][0] <= 0)
    {
        return false;
    }
    // #124: perspective and orthographic views (screen falloff and blur centre by the orthographic height).
    return owner->MergeForView(View, LiberaHostProjection(projection, View.NearClippingDistance), Block);
}

void FLiberaPostProcessViewExtension::SetupView(FSceneViewFamily&, FSceneView& View)
{
    // #128: first hide every scope whose Render View this view does not draw; the merge below and the proxies read it.
    if (const auto* owner = Owner.Get())
    {
        LiberaRenderViewSetup::Apply(owner->GetWorld(), View);
        // #285: the views (and their cameras) the next build makes camera-dependent render data for.
        LiberaDrawViews::Note(owner->GetWorld(), View);
        // #146/#185: then hide every quality / LOD entry not drawn at this view's band.
        LiberaLodViews::Apply(owner->GetWorld(), View);
        // #265: the views a batched draw's members are culled against for the #135 skip.
        LiberaCpuSpriteBatches::NoteView(owner->GetWorld(), View);
    }
    // #526: with a Controller the post process materials change the screen, and the pass of this class stays quiet.
    const auto& projection = View.ViewMatrices.GetViewToClip();
    const auto* world = Owner.Get();
    const auto* controller = world ? world->GetController() : nullptr;
    auto values = FLiberaPostProcessScreen::FValues{};
    if (world && projection.M[1][1] > 0 && projection.M[0][0] > 0)
    {
        const auto seen = LiberaHostProjection(projection, View.NearClippingDistance);
        if (controller) world->MergeModules(View, seen, *controller, values);
        else world->ReportMissingController(View, seen);
    }
    Screen->SetupView(View, controller, values);
    float block[16];
    const bool active = MergeView(View, block) && !controller;
    if (active)
    {
        ApplyLiberaPostProcess(View.FinalPostProcessSettings, block);
    }
    Blocks->Submit(View.GetViewKey(), active, block);
}

void FLiberaPostProcessViewExtension::PreRenderView_RenderThread(FRDGBuilder&, FSceneView& View)
{
    LiberaNativeRenderTargets::BeginView(View);
}

FRDGTextureRef FLiberaPostProcessViewExtension::DrawRenderTargets(FRDGBuilder& GraphBuilder, const FSceneView& View,
    const FPostProcessingInputs& Inputs, float& OutDistortionScale) const
{
    OutDistortionScale = 1.0f;
    return RenderTargets ? RenderTargets->Render(GraphBuilder, View, Inputs, OutDistortionScale) : nullptr;
}

void FLiberaPostProcessViewExtension::PrePostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View,
    const FPostProcessingInputs& Inputs)
{
    using namespace liberafx::post_process;
    float block[16];
    const bool active = Blocks->Find(View.GetViewKey(), block);
    if (!active)
    {
        const auto neutralBlock = neutral();
        FMemory::Memcpy(block, neutralBlock.data(), sizeof(float) * 16);
    }
    float distortionScale = 1.0f;
    const FRDGTextureRef distortion = DrawRenderTargets(GraphBuilder, View, Inputs, distortionScale);
    if (Screen->IsControlled())
    {
        Screen->CopyBuffer(GraphBuilder, View, distortion, distortionScale);
        return;
    }
    // The colour part is already in the view's settings; the pass is only needed for blur or distortion.
    if (block[RadialBlur] <= 0.0f && !distortion)
    {
        return;
    }
    AddLiberaPostProcessPass(GraphBuilder, View, Inputs, block, distortion, distortionScale);
}
