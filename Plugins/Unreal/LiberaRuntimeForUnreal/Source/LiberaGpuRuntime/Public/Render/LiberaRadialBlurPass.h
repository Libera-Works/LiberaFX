#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"

class FRHITexture;
class FSceneView;
struct FMobilePostProcessingInputs;
struct FPostProcessingInputs;

/** The depth of the scene behind the inputs of a frame's post process, or null. */
LIBERAGPURUNTIME_API FRDGTextureRef LiberaSceneDepthOf(const FPostProcessingInputs& Inputs);
LIBERAGPURUNTIME_API FRDGTextureRef LiberaSceneDepthOf(const FMobilePostProcessingInputs& Inputs);

/** #556 (docs/design/post-process.md §10): adds the places of the radial blur up in Destination, a texture that covers the view. Places: 3 for each,
    as radialBlurRow writes them; without any the texture is cleared. What stands in front of a place takes nothing, where SceneDepth,
    the depth of the scene, can be read; it may be null. Render thread, after translucency. */
LIBERAGPURUNTIME_API void AddLiberaRadialBlurPass(FRDGBuilder& Graph, const FSceneView& View, FRDGTextureRef SceneDepth,
    TConstArrayView<FVector4f> Places, FRHITexture* Destination);
