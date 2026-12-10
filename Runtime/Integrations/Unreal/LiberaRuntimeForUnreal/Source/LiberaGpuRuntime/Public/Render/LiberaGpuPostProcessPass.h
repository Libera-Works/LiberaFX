// Post Process composite pass (docs/design/post-process.md #112): the parts Unreal's own post-process settings
// cannot apply (radial blur, distortion), on linear HDR scene colour after translucency and before tone mapping.
#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"

class FSceneView;
struct FPostProcessingInputs;

/** Render thread, from ISceneViewExtension::PrePostProcessPass_RenderThread. Runs the shared Composite kernel over
    the view rect of the scene colour into an rgba16f texture and writes it back into the scene colour.
    Block = the merged 16-float Screen block (libera_post_process_merge, neutral when no Screen takes part).
    Distortion = the view's RG16F distortion buffer (UV offsets), or null when nothing drew into it.
    The colour part (exposure ... flash) is left to Unreal's post-process settings (Options.x = 0). */
LIBERAGPURUNTIME_API void AddLiberaPostProcessPass(FRDGBuilder& Graph, const FSceneView& View, const FPostProcessingInputs& Inputs,
    const float Block[16], FRDGTextureRef Distortion);
