// LiberaFxEffect Post Process Screens (#112, docs/design/post-process.md §2): after each advance the root
// Screens as seen by the drawing camera go to the shared views (LiberaFxGodotPostProcess), which the camera's
// LiberaPostProcessEffect merges and applies.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotCameraProjection.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotRenderViews.h"
#include <godot_cpp/core/math.hpp>

namespace liberafx::godot_adapter {

Result LiberaFxEffect::publishPostProcess(SpawnableHost& host) const
{
    const auto player = static_cast<std::uint64_t>(get_instance_id());
    auto* camera = static_cast<Camera3D*>(nullptr);
    if (!cameraPath_.is_empty()) {
        camera = godot::Object::cast_to<Camera3D>(get_node_or_null(cameraPath_));
    }
    if (!camera && get_viewport()) {
        camera = get_viewport()->get_camera_3d();
    }
    // #128: a root scope in another Render View merges its Screens into the camera that draws that view.
    if (playback_ && playback_->renderer && playback_->renderer->rootRenderView() != "Game")
        camera = render_views::cameraFor(playback_->renderer->rootRenderView(), this, nullptr);
    if (!camera || !camera->is_inside_tree() || !camera->get_viewport()) {
        withdrawPostProcessEntries(player);
        return Result::Ok;
    }
    // The same camera lanes as the Render Graph view (host convention, row-major, column vectors).
    const auto transform = camera->get_global_transform().orthonormalized();
    auto lanes = std::array<double, 16>{};
    for (auto row = 0; row < 3; ++row) {
        for (auto column = 0; column < 3; ++column) {
            // Columns Right, Up, Forward (Godot cameras look down -z), Position (#126).
            lanes[row * 4 + column] = column == 2 ? -transform.basis.rows[row][column] : transform.basis.rows[row][column];
        }
        lanes[row * 4 + 3] = transform.origin[row];
    }
    lanes[15] = 1;
    // #124: the host projection (perspective, orthographic or frustum); only the screen falloff and the blur centre
    // depend on it.
    auto projection = std::array<double, 4>{};
    if (!hostProjection(camera, projection)) {
        withdrawPostProcessEntries(player);
        return Result::Ok;
    }
    auto entries = std::array<post_process::Entry, 16>{};
    auto count = std::size_t{};
    const auto result = host.postProcessEntries(lanes.data(), projection.data(), entries.data(), entries.size(), count);
    if (result != Result::Ok || count == 0) {
        withdrawPostProcessEntries(player);
        return result == Result::NotReady ? Result::Ok : result;
    }
    // #125: a picture over the UI would get a flash or a vignette as a rectangle, and what lies behind it nothing.
    if (render_views::warnInPlace(camera->get_viewport(), *this, "a Post Process card")) {
        withdrawPostProcessEntries(player);
        return Result::Ok;
    }
    publishPostProcessEntries(player, static_cast<std::uint64_t>(camera->get_instance_id()), transform, entries.data(), count);
    ensurePostProcessEffect(camera);
    return Result::Ok;
}

}
