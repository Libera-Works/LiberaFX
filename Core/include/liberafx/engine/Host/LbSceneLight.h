#pragma once

// The main light of the engine's scene (docs/design/scene-light-value.md, fluid-3d-light.md section 4). An engine looks for it once per
// frame and world; a lit Fluid 3D and the Scene Light card of an effect read the same answer.

#include <cstdint>

namespace liberafx {

inline constexpr std::uint32_t kLbSceneSunKnown = 1, kLbSceneAmbientKnown = 2;
// Colours are linear: what a white matte surface that faces the light shows.
struct SceneLight {
    std::uint32_t known = 0;         // kLbSceneSunKnown | kLbSceneAmbientKnown; what is not known comes from the fluid's own light
    float towards[3] = {0, 1, 0};    // to the light, any length: along the world's axes, but the box's for makeFluid3DLight
    float sun[3] = {0, 0, 0};        // 0 0 0: the scene has no directional light
    float ambient[3] = {0, 0, 0};    // the light from all around
};

} // namespace liberafx
