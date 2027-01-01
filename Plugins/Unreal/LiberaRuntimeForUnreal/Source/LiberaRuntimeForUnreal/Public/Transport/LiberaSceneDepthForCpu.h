#pragma once

#include "CoreMinimal.h"
#include "Gpu/LiberaSceneDepthReadback.h"

class UWorld;

// #175 CPU scene-depth collision (docs/design/collide-shapes.md): the shared effect world of a game world reads the
// scene depth of its views back (FLiberaSceneDepthReadback) while one of its effects uses Collide Scene Depth, and
// hands the newest image to Core before each shared advance.
namespace LiberaSceneDepthForCpu
{
// Tests: from the next shared advance on, use this image instead of the readback (an empty image ends it).
LIBERARUNTIMEFORUNREAL_API void SetImageForTest(UWorld* world, const FLiberaSceneDepthImage& image);
} // namespace LiberaSceneDepthForCpu
