// How a built-in shader draws a Procedural Material's Blend (docs/design/opaque-masked.md): alpha and additive ones with the
// transparent scene; opaque and masked ones with the opaque scene, so they write depth and need no order.
#pragma once
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include <godot_cpp/variant/string.hpp>
#include <cstddef>
#include <cstdint>

namespace liberafx::godot_adapter::surface {
using procedural_adapter::Blend;

inline constexpr std::size_t kLbBlends = 5; // shaders are cached per blend

// #125: how an additive material is drawn on the layer of a view besides Game, which a View Place may show in a transparent
// picture: the same light, with alpha 0 (blend_premul_alpha). blend_add would add its alpha to the picture, and the picture
// would then darken what lies behind it. The view Game keeps blend_add.
inline constexpr auto kLbLight = static_cast<Blend>(4);
inline auto inView(Blend blend, std::uint32_t viewLayer) -> Blend
{
    return blend == Blend::Additive && viewLayer != 0 ? kLbLight : blend;
}

// The render modes of the blend, each with the comma that joins it to the modes before.
inline auto renderModes(Blend blend) -> godot::String
{
    return blend == kLbLight ? ", depth_draw_never, blend_premul_alpha" // first: writesDepth does not know it
        : writesDepth(blend) ? ", depth_draw_opaque, blend_mix"
        : blend == Blend::Additive ? ", depth_draw_never, blend_add" : ", depth_draw_never, blend_mix";
}

// LIBERA_LIGHT(opacity): the opacity of light, after ALBEDO. As blend_add does it: the opacity comes last (after fog), and what
// the renderer cannot store is cut off before it. Mobile stores up to 2 (its 10 bit target holds half the light). In
// Compatibility the blending adds sRGB values, and FOG is the only output that takes linear light, so it replaces the scene's fog; in Godot 4.8, does not compile PREMUL_ALPHA_FACTOR; its light gets no fog, which would be added
// in full (a place has no fog).
inline constexpr auto kLbLightDefines = R"(#define LIBERA_LIGHT_SHADER
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
vec4 LiberaLight(vec3 light, float opacity) {
    light = max(light, 0.0);
    light *= light * (light * 0.305306011 + 0.682171111) + 0.012522878; // Godot's srgb_to_linear, then its linear_to_srgb
    vec3 stored = opacity * clamp(1.055 * pow(light, vec3(0.416666667)) - 0.055, 0.0, 1.0);
    return vec4(pow((stored + 0.055) / 1.055, vec3(2.4)), 1.0); // what Godot stores as that value
}
#define LIBERA_LIGHT(opacity) FOG = LiberaLight(ALBEDO, opacity); ALPHA = 0.0;
#elif CURRENT_RENDERER == RENDERER_MOBILE
#define LIBERA_LIGHT(opacity) ALBEDO = min(ALBEDO, vec3(2.0)); PREMUL_ALPHA_FACTOR = opacity; ALPHA = 0.0;
#else
#define LIBERA_LIGHT(opacity) PREMUL_ALPHA_FACTOR = opacity; ALPHA = 0.0;
#endif
)";

// Before the pixel program's text: what LIBERA_SURFACE and LiberaSceneView do (godot-material-before.gdshader).
inline auto defines(Blend blend) -> godot::String
{
    return blend == Blend::Masked ? "#define LIBERA_MASKED\n" : blend == Blend::Opaque ? "#define LIBERA_OPAQUE\n"
        : blend == kLbLight ? kLbLightDefines : "";
}
} // namespace liberafx::godot_adapter::surface
