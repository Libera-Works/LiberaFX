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
// The number of the effect's world, under which Light Renderers and lit fluids find each other (LbWorldLights.h); 0: it has none.
uint64 LiberaLightWorld(const FLiberaEffectPlay& owner);
// The number of the play: a fire leaves out the Light Renderers of its own.
uint64 LiberaLightPlay(const FLiberaEffectPlay& owner);
