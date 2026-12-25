#pragma once

#include "CoreMinimal.h"
#include "LiberaPostProcessScreen.h"
#include "RenderGraphFwd.h"
#include "SceneViewExtension.h"

class FLiberaPostProcessViewBlocks;
class FLiberaRenderTargetRegistry;
class ULiberaPostProcessSubsystem;

/** #112 Post Process per view: SetupView merges the world's Screens for the view's camera, applies the colour part
    to the view's final post-process settings and hands the block to the render thread; PrePostProcessPass draws the
    world's render target slots (sprites under Render Texture targets) and runs the Libera pass (radial blur,
    distortion composite) after translucency, before tone mapping. */
class FLiberaPostProcessViewExtension final : public FWorldSceneViewExtension
{
public:
    FLiberaPostProcessViewExtension(const FAutoRegister& AutoRegister, UWorld* InWorld, const ULiberaPostProcessSubsystem* InOwner,
        TSharedPtr<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe> InRenderTargets);

    const FLiberaPostProcessScreen& GetScreen() const { return *Screen; }

    void SetupViewFamily(FSceneViewFamily&) override {}
    void BeginRenderViewFamily(FSceneViewFamily&) override {}
    void SetupView(FSceneViewFamily& ViewFamily, FSceneView& View) override;
    // #132: stamps the view before it gathers meshes (render target mesh captures, LiberaNativeRenderTargets.h).
    void PreRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& View) override;
    void PrePostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessingInputs& Inputs) override;

private:
    /** The merged block for this view's camera; false when no Screen takes part (Block is then neutral). */
    bool MergeView(const FSceneView& View, float Block[16]) const;

    /** Render thread: draws every bound render target slot of this view (docs/design/post-process.md §1.3) and
        returns the Distortion slot's texture (RG = UV offsets) for the composite, or null when nothing drew into it. */
    FRDGTextureRef DrawRenderTargets(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessingInputs& Inputs,
        float& OutDistortionScale) const;

    TWeakObjectPtr<const ULiberaPostProcessSubsystem> Owner;
    TSharedRef<FLiberaPostProcessViewBlocks, ESPMode::ThreadSafe> Blocks;
    TSharedRef<FLiberaPostProcessScreen, ESPMode::ThreadSafe> Screen; // #526
    TSharedPtr<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe> RenderTargets;
};
