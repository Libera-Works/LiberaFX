// How a built-in shader draws a Procedural Material's Blend (docs/design/opaque-masked.md): alpha and additive ones with the
// transparent scene; opaque and masked ones with the opaque scene, so they write depth and need no order.
#pragma once
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "LiberaColorInclude.h"
#include "../Fields/LiberaWaterFade.h"
#include <godot_cpp/variant/string.hpp>
#include <cstddef>
#include <cstdint>

namespace liberafx::godot_adapter::surface {
using procedural_adapter::Blend;

inline constexpr std::size_t kLbBlends = 9; // shaders are cached per blend

// #125: how an additive material is drawn on the layer of a view besides Game, which a View Place may show in a transparent
// picture: the same light, with alpha 0 (blend_premul_alpha). blend_add would add its alpha to the picture, and the picture
// would then darken what lies behind it. The view Game keeps blend_add.
inline constexpr auto kLbLight = static_cast<Blend>(4);

// #489: on the layer of a render target slot that adds, every material without depth adds its red, green, blue and alpha as they are,
// as the pass for sprites does, and as Unity and Unreal do for all renderers.
inline constexpr auto kLbSlot = static_cast<Blend>(5);

// #647: a material that does not receive the scene's fog. Additive light has its fog from LIBERA_SURFACE in any case: Godot's own
// would add the fog's colour to it.
inline constexpr auto kLbAlphaWithoutFog = static_cast<Blend>(6), kLbOpaqueWithoutFog = static_cast<Blend>(7), kLbMaskedWithoutFog = static_cast<Blend>(8);
inline auto withoutFog(Blend blend) -> Blend
{
    return blend == Blend::Alpha ? kLbAlphaWithoutFog : blend == Blend::Opaque ? kLbOpaqueWithoutFog : blend == Blend::Masked ? kLbMaskedWithoutFog : blend;
}
inline auto opaque(Blend blend) -> bool { return blend == Blend::Opaque || blend == kLbOpaqueWithoutFog; }
inline auto masked(Blend blend) -> bool { return blend == Blend::Masked || blend == kLbMaskedWithoutFog; }
inline auto inView(Blend blend, std::uint32_t viewLayer, bool slotAdds) -> Blend
{
    if (slotAdds && !opaque(blend) && !masked(blend)) return kLbSlot;
    return blend == Blend::Additive && viewLayer != 0 ? kLbLight : blend;
}

// The render modes of the blend, each with the comma that joins it to the modes before.
inline auto renderModes(Blend blend) -> godot::String
{
    return blend == kLbLight ? ", depth_draw_never, blend_premul_alpha\n#if CURRENT_RENDERER != RENDERER_COMPATIBILITY\n, fog_disabled\n#endif\n" // there FOG is its output
        : blend == kLbSlot || blend == Blend::Additive ? ", depth_draw_never, blend_add, fog_disabled"
        : godot::String(opaque(blend) || masked(blend) ? ", depth_draw_opaque, blend_mix" : ", depth_draw_never, blend_mix") +
            (blend >= kLbAlphaWithoutFog ? ", fog_disabled" : "");
}

// LIBERA_LIGHT(light, opacity): linear light without coverage, in the scene's fog already. As blend_add does it: the opacity comes last, and what
// the renderer cannot store is cut off before it. Mobile stores up to 2 (its 10 bit target holds half the light). In
// Compatibility the blending adds sRGB values, and FOG is the only output that takes linear light, so it takes the place of Godot's fog; Godot 4.8 does not compile PREMUL_ALPHA_FACTOR there.
inline constexpr auto kLbLightDefines = R"(#define LIBERA_LIGHT_SHADER
#define LIBERA_ADDITIVE
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
vec4 LiberaLight(vec3 light, float opacity) {
    vec3 stored = max(opacity * min(LiberaOutput(light), vec3(1.0)), vec3(0.0));
    return vec4(pow((stored + 0.055) / 1.055, vec3(2.4)), 1.0); // what Godot stores as that value
}
#define LIBERA_LIGHT(light, opacity) FOG = LiberaLight(light, opacity); ALPHA = 0.0;
#elif CURRENT_RENDERER == RENDERER_MOBILE
#define LIBERA_LIGHT(light, opacity) ALBEDO = min(light, vec3(2.0)); PREMUL_ALPHA_FACTOR = opacity; ALPHA = 0.0;
#else
#define LIBERA_LIGHT(light, opacity) ALBEDO = light; PREMUL_ALPHA_FACTOR = opacity; ALPHA = 0.0;
#endif
)";

// blend_add stores light * ALPHA and ALPHA * ALPHA. With the root of the opacity as ALPHA that is the light itself and the opacity.
// Mobile's 10 bit target holds no more than 2 before the blending, and next to no alpha: only the light is right there.
inline constexpr auto kLbSlotDefines = R"(#define LIBERA_LIGHT_SHADER
#if CURRENT_RENDERER == RENDERER_MOBILE
#define LIBERA_LIGHT(light, opacity) ALBEDO = LiberaOutput(light); ALPHA = 1.0;
#else
#define LIBERA_LIGHT(light, opacity) ALPHA = sqrt(max(opacity, 0.000001)); ALBEDO = LiberaOutput(light) / ALPHA;
#endif
)";

// Before a shader's text: the colour functions, and what LIBERA_SURFACE and LiberaSceneView do (godot-material-before.gdshader).
inline auto defines(Blend blend) -> godot::String
{
    return godot::String::utf8(color_include::include) + (masked(blend) ? "#define LIBERA_MASKED\n" : opaque(blend) ? "#define LIBERA_OPAQUE\n"
        : blend == Blend::Additive ? "#define LIBERA_ADDITIVE\n" : blend == kLbLight ? kLbLightDefines : blend == kLbSlot ? kLbSlotDefines : "") +
        // #470: LIBERA_WATER, what the water in front of the pixel leaves of it.
        (opaque(blend) || masked(blend) ? "" : water_fade::kLbInclude);
}
} // namespace liberafx::godot_adapter::surface
