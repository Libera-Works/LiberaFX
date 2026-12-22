// What a view's colour target holds, for every pass of ours that draws into it or reads it
// (docs/design/fluid-3d.md §5.2).
#pragma once

#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rendering_device.hpp>

namespace liberafx::godot_adapter {

// The light a colour target stores for 1.0 of linear light: Mobile's 10 bit target holds half of it (Godot doubles it when
// it tone maps), every other target all of it. A pass that writes multiplies by it, one that reads divides by it.
inline auto colourTargetLight(godot::RenderingDevice& rd, const godot::RID& color) -> float
{
    const auto format = rd.texture_get_format(color);
    return format.is_valid() && format->get_format() == godot::RenderingDevice::DATA_FORMAT_A2B10G10R10_UNORM_PACK32 ? 0.5f : 1.0f;
}

} // namespace liberafx::godot_adapter
