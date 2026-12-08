#pragma once

#include "LiberaFxGodotRender.h"
#include "LiberaFxParticleSprite.h"

#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <array>
#include <cstdint>

namespace liberafx::godot_adapter::render_detail {

auto readString(const godot::Dictionary& object, const char* key,
    godot::String& out, bool required = true) -> bool;
auto readNumber(const godot::Variant& value, double& out) -> bool;
auto readInteger(const godot::Dictionary& object, const char* key,
    std::int64_t& out) -> bool;
auto readArray(const godot::Dictionary& object, const char* key,
    godot::Array& out) -> bool;
auto sameId(const std::array<std::uint8_t, 16>& left,
    const std::uint8_t* right) -> bool;
auto toReal(double value, godot::real_t& out) -> bool;
auto makeWhiteTexture(bool radial = false) -> godot::Ref<godot::Texture2D>;

} // namespace liberafx::godot_adapter::render_detail
