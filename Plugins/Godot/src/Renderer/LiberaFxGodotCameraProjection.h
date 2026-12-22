// A Godot camera's projection for the Libera runtime (#124, docs/design/camera-views.md): four doubles in Godot units,
// mode (0 perspective / 1 orthographic), vertical field of view in radians or orthographic view height, aspect =
// width / height, near. renderProjectionFromHost turns it into effect space (metres) for the Render Graph;
// SpawnableHost::postProcessEntries takes it as is.
#pragma once

#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/math.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace liberafx::godot_adapter {

// The default in Godot units (metres), as the Core's kLbDefaultRenderProjection.
inline auto defaultHostProjection() -> std::array<double, 4>
{
    return {kLbDefaultRenderProjection[0], kLbDefaultRenderProjection[1], kLbDefaultRenderProjection[2], kLbDefaultRenderProjection[3]};
}

// Camera3D.fov and size measure the height unless keep_aspect is KEEP_WIDTH. A frustum camera is read as the
// perspective that has its size at the near plane. False (and the default) when the camera gives no valid projection.
inline auto hostProjection(const godot::Camera3D* camera, std::array<double, 4>& out) -> bool
{
    out = defaultHostProjection();
    if (!camera) return false;
    auto aspect = 1.0;
    if (auto* viewport = camera->get_viewport()) {
        const auto size = viewport->get_visible_rect().size;
        if (size.x > 0 && size.y > 0) aspect = double(size.x) / double(size.y);
    }
    const auto keepWidth = camera->get_keep_aspect_mode() == godot::Camera3D::KEEP_WIDTH;
    const auto nearPlane = std::max(0.0, double(camera->get_near()));
    auto result = std::array<double, 4>{0, 0, aspect, nearPlane};
    switch (camera->get_projection()) {
    case godot::Camera3D::PROJECTION_ORTHOGONAL:
        result[0] = 1;
        result[1] = keepWidth ? double(camera->get_size()) / aspect : double(camera->get_size());
        break;
    case godot::Camera3D::PROJECTION_FRUSTUM: {
        const auto height = keepWidth ? double(camera->get_size()) / aspect : double(camera->get_size());
        result[1] = nearPlane > 0 ? 2.0 * std::atan(height * 0.5 / nearPlane) : 0.0;
        break;
    }
    default: {
        auto fov = godot::Math::deg_to_rad(double(camera->get_fov()));
        if (keepWidth) fov = 2.0 * std::atan(std::tan(fov * 0.5) / aspect);
        result[1] = fov;
        break;
    }
    }
    if (!validRenderProjection(result.data())) return false;
    out = result;
    return true;
}

// The projection in a Render View's space when that space is the host scaled by lengthScale (its units per Godot
// unit, as the view's axis lengths): orthographic height and near scale, the angles do not.
inline auto scaledProjection(const std::array<double, 4>& host, double lengthScale) -> std::array<double, 4>
{
    if (!(lengthScale > 1e-20) || !std::isfinite(lengthScale)) return host;
    auto out = host;
    if (out[0] == 1) out[1] *= lengthScale;
    out[3] *= lengthScale;
    return validRenderProjection(out.data()) ? out : host;
}

}
