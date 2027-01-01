#pragma once

#include "LiberaFxGodotRender.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"


#include <array>
#include <cstdint>

namespace liberafx::godot_adapter::render_detail {

auto sameId(const std::array<std::uint8_t, 16>& left,
    const std::uint8_t* right) -> bool;
auto toReal(double value, godot::real_t& out) -> bool;

// #647: what a material's uniform gets of a value. Never a Color: Godot takes one for sRGB where the uniform is a source_color, and the
// numbers of an effect are linear.
inline auto uniformValue(const std::array<double, 4>& lanes, std::uint32_t width) -> godot::Variant
{
    if (width == 1) return lanes[0];
    return godot::Vector4(lanes[0], lanes[1], lanes[2], lanes[3]);
}

} // namespace liberafx::godot_adapter::render_detail
