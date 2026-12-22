// How a built-in shader draws a Procedural Material's Blend (docs/design/opaque-masked.md): alpha and additive ones with the
// transparent scene; opaque and masked ones with the opaque scene, so they write depth and need no order.
#pragma once
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include <godot_cpp/variant/string.hpp>
#include <cstddef>

namespace liberafx::godot_adapter::surface {
using procedural_adapter::Blend;
inline constexpr std::size_t kLbBlends = 4; // shaders are cached per blend

// The render modes of the blend, each with the comma that joins it to the modes before.
inline auto renderModes(Blend blend) -> godot::String
{
    return writesDepth(blend) ? ", depth_draw_opaque, blend_mix"
        : blend == Blend::Additive ? ", depth_draw_never, blend_add" : ", depth_draw_never, blend_mix";
}

// Before the pixel program's text: what LIBERA_SURFACE and LiberaSceneView do (godot-material-before.gdshader).
inline auto defines(Blend blend) -> godot::String
{
    return blend == Blend::Masked ? "#define LIBERA_MASKED\n" : blend == Blend::Opaque ? "#define LIBERA_OPAQUE\n" : "";
}
} // namespace liberafx::godot_adapter::surface
