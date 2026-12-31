#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"

class FRHITexture;
class FSceneView;
struct FPostProcessingInputs;

/** #556 (docs/design/post-process.md §10): adds the places of the radial blur up in Destination, a texture that covers the view. Places: 3 for each,
    as radialBlurRow writes them; without any the texture is cleared. What stands in front of a place takes nothing, where the scene has
    a depth that can be read. Render thread, after translucency. */
LIBERAGPURUNTIME_API void AddLiberaRadialBlurPass(FRDGBuilder& Graph, const FSceneView& View, const FPostProcessingInputs& Inputs,
    TConstArrayView<FVector4f> Places, FRHITexture* Destination);
