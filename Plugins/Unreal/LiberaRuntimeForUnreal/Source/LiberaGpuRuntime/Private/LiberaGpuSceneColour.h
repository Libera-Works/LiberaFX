#pragma once

#include "SceneManagement.h"
#include "SceneView.h"

// The value the view's scene colour stores for 1.0 of light before it is tone mapped: Unreal multiplies everything it draws by the frame's
// pre-exposure and takes it out again when it tone maps. A pass of ours that writes light into the scene colour without an
// engine material multiplies by this (docs/design/fluid-3d.md §5.2). Render thread; without a view state the
// pre-exposure is 1.
inline float LiberaSceneColourLight(const FSceneView& view)
{
    return view.State ? view.State->GetPreExposure() : 1.0f;
}
