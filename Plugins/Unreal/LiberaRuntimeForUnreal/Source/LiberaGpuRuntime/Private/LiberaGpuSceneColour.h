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

// The same for a draw with an exposure compensation (0 follows the camera's exposure, 1 looks the same at every exposure,
// docs/design/fluid-3d.md §5.3): light x lerp(1, 1 / exposure, compensation). The pre-exposure stands for the exposure; under
// automatic exposure it is the one of the frame before. In a finished picture (light 1) there is nothing to take out.
inline float LiberaCompensatedLight(float light, float compensation)
{
    return FMath::Lerp(light, 1.0f, compensation);
}
