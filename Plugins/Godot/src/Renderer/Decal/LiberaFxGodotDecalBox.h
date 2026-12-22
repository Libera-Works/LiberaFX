// What the CPU and the GPU Decal Renderer share in Godot: where a decal's size goes, and the look without a material.
#pragma once

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/transform3d.hpp>

namespace liberafx::godot_adapter::decal_box {

// A decal with no Engine Material draws its whole box in the decal colour (#282: the engine adds no shape of its own;
// a round look comes only from what the effect wires). Godot draws a decal only through a texture, and the filter of its
// decal atlas mixes the empty border around each texture into the outer half of its outermost texels. So this white
// texture has many texels, and as every decal shares it, it takes one place in the atlas. Main thread.
auto filledTexture() -> godot::Ref<godot::Texture2D>;
// Extension uninitialize, after every player and while the RenderingServer still exists.
void release();

// box: from the unit box of the decal to the world (its columns are the axes times the size; mirrored and sheared ones too).
// The lengths go into the decal's size and the rest into the instance: Forward+ finds the screen tiles of a decal by its
// size without the instance's scale, so a scaled decal of size 1 lacks tiles. size is what the decal has now: a decal that
// only moves or turns sets no size.
void place(godot::RenderingServer& server, const godot::RID& decal, const godot::RID& instance, godot::Vector3& size,
    const godot::Transform3D& box);

} // namespace liberafx::godot_adapter::decal_box
