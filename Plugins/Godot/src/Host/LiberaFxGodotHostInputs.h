#pragma once
// Godot's transforms and cameras as Core's frame inputs.
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "LiberaFxGodotCameraProjection.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/variant/transform3d.hpp>

namespace liberafx::godot_adapter {

// A Godot transform as a Core host transform (row-major, column vectors, Godot axes and units).
inline auto hostTransform(const godot::Transform3D& transform) -> host::HostTransform
{
    auto lanes = host::HostTransform{};
    for (auto row = 0; row < 3; ++row) {
        for (auto column = 0; column < 3; ++column) lanes[row * 4 + column] = transform.basis.rows[row][column];
        lanes[row * 4 + 3] = transform.origin[row];
    }
    lanes[15] = 1;
    return lanes;
}

// A camera for Core's frame inputs (#139; camera views #94, docs/design/camera-views.md): its unscaled transform and
// the Render View's projection (#124: vertical, keep_aspect respected; zeros when it has none). Null: no camera.
inline auto cameraSample(godot::Camera3D* camera) -> host::CameraSample
{
    auto sample = host::CameraSample{};
    if (!camera || !camera->is_inside_tree()) return sample;
    sample.valid = true;
    sample.camera = static_cast<std::uint64_t>(camera->get_instance_id());
    sample.transform = hostTransform(camera->get_global_transform().orthonormalized());
    if (!hostProjection(camera, sample.projection)) sample.projection = {};
    return sample;
}

} // namespace liberafx::godot_adapter
