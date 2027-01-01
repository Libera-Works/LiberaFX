#pragma once
#include "CoreMinimal.h"
#include "liberafx/engine/Fields/LbFluid3DLight.h"

class FLiberaEffectPlay;
class FLiberaGpuEffectRuntime;

// The light that the level puts on a lit Fluid 3D (docs/design/fluid-3d-light.md §4): its brightest directional light, taken
// once per frame and world, or the one that the component's Fluid Light names. `towards` is in world axes. Unset: the fluid
// is not lit by the scene. Game thread.
LIBERARUNTIMEFORUNREAL_API TOptional<liberafx::gpu::Fluid3DSceneLight> LiberaFluidSceneLight(const FLiberaEffectPlay& owner, const liberafx::gpu::Fluid3DSettings& settings);
TOptional<liberafx::gpu::Fluid3DSceneLight> LiberaFluidSceneLight(const FLiberaEffectPlay& owner, const FLiberaGpuEffectRuntime& fluid);
