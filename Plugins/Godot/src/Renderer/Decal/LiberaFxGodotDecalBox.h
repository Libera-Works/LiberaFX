// What the CPU and the GPU Decal Renderer share in Godot: where a decal's size goes, its colour, and the look without a material.
#pragma once

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include "liberafx/engine/Renderer/LbDecalBox.h"

namespace liberafx::godot_adapter::decal_box {

// A decal with no Engine Material draws its whole box in the decal colour (#282: the engine adds no shape of its own;
// a round look comes only from what the effect wires). Godot draws a decal only through a texture, and the filter of its
// decal atlas mixes the empty border around each texture into the outer half of its outermost texels. So this white
// texture has many texels, and as every decal shares it, it takes one place in the atlas. Main thread.
auto filledTexture() -> godot::Ref<godot::Texture2D>;
// Extension uninitialize, after every player and while the RenderingServer still exists.
void release();

// Core's box as Godot's types, still in effect space.
inline auto transformOf(const decal::Box& box) -> godot::Transform3D
{
    const auto& m = box.rows;
    const auto column = [&m](std::size_t at) {
        return godot::Vector3(static_cast<godot::real_t>(m[at]), static_cast<godot::real_t>(m[4 + at]), static_cast<godot::real_t>(m[8 + at]));
    };
    return {godot::Basis(column(0), column(1), column(2)), column(3)};
}
inline auto colorOf(const decal::Box& box) -> godot::Color { return {box.color[0], box.color[1], box.color[2], box.color[3]}; }

// box: from the unit box of the decal to the world (its columns are the axes times the size; mirrored and sheared ones too).
// The lengths go into the decal's size and the rest into the instance: Forward+ finds the screen tiles of a decal by its
// size without the instance's scale, so a scaled decal of size 1 lacks tiles. size is what the decal has now: a decal that
// only moves or turns sets no size. #438: a Godot decal shows the top of its picture at its local -Z, and in every engine the
// top belongs to the box's +Z, so the decal's Z is the box's -Z.
void place(godot::RenderingServer& server, const godot::RID& decal, const godot::RID& instance, godot::Vector3& size,
    const godot::Transform3D& box);

// light: the colour from the effect, linear. tint: the albedo colour of the Engine Material, sRGB values as Godot keeps them.
// Every renderer of Godot takes a decal's modulate as sRGB values, for the albedo and the emission: the one place that converts.
void setColor(godot::RenderingServer& server, const godot::RID& decal, const godot::Color& light, const godot::Color& tint);

} // namespace liberafx::godot_adapter::decal_box
