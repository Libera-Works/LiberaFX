#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"
#include "SceneViewExtension.h"

class FLiberaPostProcessViewBlocks;
class ULiberaPostProcessSubsystem;

/** #112 Post Process per view: SetupView merges the world's Screens for the view's camera, applies the colour part
    to the view's final post-process settings and hands the block to the render thread; PrePostProcessPass runs the
    Libera pass (radial blur, distortion) after translucency, before tone mapping. */
class FLiberaPostProcessViewExtension final : public FWorldSceneViewExtension
{
public:
    FLiberaPostProcessViewExtension(const FAutoRegister& AutoRegister, UWorld* InWorld, const ULiberaPostProcessSubsystem* InOwner);

    void SetupViewFamily(FSceneViewFamily&) override {}
    void BeginRenderViewFamily(FSceneViewFamily&) override {}
    void SetupView(FSceneViewFamily& ViewFamily, FSceneView& View) override;
    void PrePostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessingInputs& Inputs) override;

private:
    /** The merged block for this view's camera; false when no Screen takes part (Block is then neutral). */
    bool MergeView(const FSceneView& View, float Block[16]) const;

    /** Render thread: the view's distortion buffer (RG16F UV offsets), or null when nothing drew into it.
        Seam for the Distortion card (docs/design/post-process.md §1.2); always null until it lands. */
    FRDGTextureRef FindDistortion(FRDGBuilder& GraphBuilder, const FSceneView& View) const;

    TWeakObjectPtr<const ULiberaPostProcessSubsystem> Owner;
    TSharedRef<FLiberaPostProcessViewBlocks, ESPMode::ThreadSafe> Blocks;
};
