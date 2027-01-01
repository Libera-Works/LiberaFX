#include "LiberaPostProcessViewExtension.h"
#include "LiberaCpuSpriteBatches.h"

#include "LiberaNativeRenderTargets.h"
#include "LiberaRenderTargetRegistry.h"
#include "Render/LiberaPostProcess.h"
#include "Render/LiberaPostProcessController.h"
#include "Render/LiberaRadialBlurPass.h"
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
    , Screen(MakeShared<FLiberaPostProcessScreen, ESPMode::ThreadSafe>())
    , RenderTargets(MoveTemp(InRenderTargets))
{
}

void FLiberaPostProcessViewExtension::SetupView(FSceneViewFamily& ViewFamily, FSceneView& View)
{
    RenderedFrames.Issue(ViewFamily.Time.GetWorldTimeSeconds());
    // #128: first hide every scope whose Render View this view does not draw; the values below and the proxies read it.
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
    // #526: with a Controller the materials of the post process change the screen.
    const auto& projection = View.ViewMatrices.GetViewToClip();
    const auto* world = Owner.Get();
    const auto* controller = world ? world->GetController() : nullptr;
    auto values = FLiberaPostProcessScreen::FValues{};
    auto blur = FLiberaPostProcessScreen::FBlur{};
    if (world && projection.M[1][1] > 0 && projection.M[0][0] > 0)
    {
        const auto seen = LiberaHostProjection(projection, View.NearClippingDistance);
        if (controller) world->MergeModules(View, seen, *controller, values, blur.Places, blur.Opacity);
        else world->ReportMissingController(View, seen);
    }
    Screen->SetupView(View, controller, values, MoveTemp(blur));
}

void FLiberaPostProcessViewExtension::PreRenderView_RenderThread(FRDGBuilder&, FSceneView& View)
{
    if (View.Family) RenderedFrames.Begin(View.Family->Time.GetWorldTimeSeconds());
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
    auto scale = 1.0f;
    const auto distortion = DrawRenderTargets(GraphBuilder, View, Inputs, scale);
    if (!Screen->IsControlled()) return;
    Screen->CopyBuffer(GraphBuilder, View, distortion, scale);
    Screen->DrawBlur(GraphBuilder, View, LiberaSceneDepthOf(Inputs));
}

void FLiberaPostProcessViewExtension::PrePostProcessPassMobile_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View,
    const FMobilePostProcessingInputs& Inputs)
{
    if (Screen->IsControlled()) Screen->DrawBlur(GraphBuilder, View, LiberaSceneDepthOf(Inputs));
}
