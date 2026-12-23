// The box and the look without a material of every Godot decal (LiberaFxGodotDecalBox.h).
#include "LiberaFxGodotDecalBox.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>

#include <cmath>

namespace liberafx::godot_adapter::decal_box {
namespace decal_box_detail {

auto white() -> godot::Ref<godot::Texture2D>&
{
    static auto* texture = new godot::Ref<godot::Texture2D>{};
    return *texture;
}

} // namespace decal_box_detail

auto filledTexture() -> godot::Ref<godot::Texture2D>
{
    auto& texture = decal_box_detail::white();
    if (texture.is_valid()) return texture;
    auto image = godot::Image::create_empty(256, 256, false, godot::Image::FORMAT_RGBA8);
    if (image.is_null()) return {};
    image->fill(godot::Color(1, 1, 1, 1));
    texture = godot::ImageTexture::create_from_image(image);
    return texture;
}

void release() { decal_box_detail::white().unref(); }

void place(godot::RenderingServer& server, const godot::RID& decal, const godot::RID& instance, godot::Vector3& size,
    const godot::Transform3D& box)
{
    auto basis = box.basis;
    auto lengths = godot::Vector3{};
    auto changed = false;
    for (auto axis = 0; axis < 3; ++axis)
    {
        const auto length = basis.get_column(axis).length();
        lengths[axis] = length > 0 && std::isfinite(length) ? length : 1;
        changed = changed || std::abs(lengths[axis] - size[axis]) > 1e-5f * lengths[axis]; // more than a turn's rounding
    }
    if (changed)
    {
        size = lengths;
        server.decal_set_size(decal, size);
    }
    for (auto axis = 0; axis < 3; ++axis) basis.set_column(axis, basis.get_column(axis) / size[axis]);
    basis.set_column(2, -basis.get_column(2)); // the picture's top at the box's +Z
    server.instance_set_transform(instance, godot::Transform3D(basis, box.origin));
}

void setColor(godot::RenderingServer& server, const godot::RID& decal, const godot::Color& light, const godot::Color& tint)
{
    server.decal_set_modulate(decal, (light * tint.srgb_to_linear()).linear_to_srgb());
}

} // namespace liberafx::godot_adapter::decal_box
