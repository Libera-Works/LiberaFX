#pragma once

#include "CoreMinimal.h"
#include "LiberaPostProcessScreen.h"
#include "LiberaRenderedFrames.h"
#include "RenderGraphFwd.h"
#include "SceneViewExtension.h"

class FLiberaRenderTargetRegistry;
class ULiberaPostProcessSubsystem;

/** Per view (docs/design/post-process.md §5.1): SetupView gives the view the materials that the playing effects ask for (FLiberaPostProcessScreen);
    PrePostProcessPass draws the places of the radial blur, in the mobile renderer too, and the world's render target slots (sprites under Render Texture targets) after translucency and copies the slot
    Distortion for the materials. */
class FLiberaPostProcessViewExtension final : public FWorldSceneViewExtension
{
public:
    FLiberaPostProcessViewExtension(const FAutoRegister& AutoRegister, UWorld* InWorld, const ULiberaPostProcessSubsystem* InOwner,
        TSharedPtr<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe> InRenderTargets);

    const FLiberaPostProcessScreen& GetScreen() const { return *Screen; }
    const FLiberaRenderedFrames& GetRenderedFrames() const { return RenderedFrames; }

    void SetupViewFamily(FSceneViewFamily&) override {}
    void BeginRenderViewFamily(FSceneViewFamily&) override {}
    void SetupView(FSceneViewFamily& ViewFamily, FSceneView& View) override;
    // #132: stamps the view before it gathers meshes (render target mesh captures, LiberaNativeRenderTargets.h).
    void PreRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& View) override;
    void PrePostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessingInputs& Inputs) override;
    void PrePostProcessPassMobile_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FMobilePostProcessingInputs& Inputs) override;

private:
    /** Render thread: draws every bound render target slot of this view (docs/design/post-process.md §1.3) and
        returns the Distortion slot's texture (RG = UV offsets) for the module Distortion, or null when nothing drew into it. */
    FRDGTextureRef DrawRenderTargets(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessingInputs& Inputs,
        float& OutDistortionScale) const;

    TWeakObjectPtr<const ULiberaPostProcessSubsystem> Owner;
    TSharedRef<FLiberaPostProcessScreen, ESPMode::ThreadSafe> Screen; // #526
    TSharedPtr<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe> RenderTargets;
    FLiberaRenderedFrames RenderedFrames;
};
