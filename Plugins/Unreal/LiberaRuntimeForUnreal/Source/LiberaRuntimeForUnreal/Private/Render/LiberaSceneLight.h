#pragma once
#include "CoreMinimal.h"
#include "liberafx/engine/Fields/LbFluid3DLight.h"

class FLiberaEffectPlay;
class FLiberaGpuEffectRuntime;

// The main light of the level (docs/design/fluid-3d-light.md section 4, #529): its brightest directional light, taken once per frame and world, or
// the one that the component's Scene Light names. `towards` is in world axes. Game thread.
auto LiberaReadSceneLight(const FLiberaEffectPlay& owner) -> liberafx::SceneLight;
// The same for a lit Fluid 3D. Unset: the scene does not light this fluid.
LIBERARUNTIMEFORUNREAL_API TOptional<liberafx::SceneLight> LiberaFluidSceneLight(const FLiberaEffectPlay& owner, const liberafx::gpu::Fluid3DSettings& settings);
TOptional<liberafx::SceneLight> LiberaFluidSceneLight(const FLiberaEffectPlay& owner, const FLiberaGpuEffectRuntime& fluid);
// The number of the effect's world, under which Light Renderers and lit fluids find each other (LbWorldLights.h); 0: it has none.
uint64 LiberaLightWorld(const FLiberaEffectPlay& owner);
// The number of the play: a fire leaves out the Light Renderers of its own.
uint64 LiberaLightPlay(const FLiberaEffectPlay& owner);
