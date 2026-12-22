#pragma once

#include "LiberaFxGodotRender.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"


#include <array>
#include <cstdint>

namespace liberafx::godot_adapter::render_detail {

auto sameId(const std::array<std::uint8_t, 16>& left,
    const std::uint8_t* right) -> bool;
auto toReal(double value, godot::real_t& out) -> bool;

} // namespace liberafx::godot_adapter::render_detail
