// LiberaFxEffect Post Process Screens (#112, docs/design/post-process.md §2): after each advance the root
// Screens as seen by each camera that draws the effect go to the shared views (LiberaFxGodotPostProcess), which the
// camera's LiberaPostProcessEffect merges and applies.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotCameraProjection.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotViewports.h"
#include "LiberaFxGodotWorld.h"
#include <godot_cpp/core/math.hpp>

#include <vector>

namespace liberafx::godot_adapter {

namespace {

// The Screens as `camera` sees them; count 0: none, or the camera has no projection.
auto seenBy(SpawnableHost& host, const Camera3D& camera, SeenEntries& seen) -> Result
{
    seen.camera = camera.get_instance_id();
    seen.count = 0;
    // The same camera lanes as the Render Graph view (host convention, row-major, column vectors).
    const auto transform = camera.get_global_transform().orthonormalized();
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
    if (!hostProjection(&camera, projection)) return Result::Ok;
    const auto result = host.postProcessEntries(lanes.data(), projection.data(), seen.entries.data(), seen.entries.size(), seen.count);
    if (result != Result::Ok) seen.count = 0;
    return result == Result::NotReady ? Result::Ok : result;
}

// Whether the effect has a Screen at all, whatever any camera sees of it: the count without a place to write to, asked with a
// camera that is always valid.
auto hasScreens(SpawnableHost& host, std::size_t& count) -> Result
{
    constexpr auto camera = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const auto result = host.postProcessEntries(camera.data(), defaultHostProjection().data(), nullptr, 0, count);
    if (result != Result::Ok) count = 0;
    return result == Result::NotReady ? Result::Ok : result;
}

} // namespace

Result LiberaFxEffect::publishPostProcess(SpawnableHost& host) const
{
    const auto player = static_cast<std::uint64_t>(get_instance_id());
    // An effect without a Screen ends here: it does not look for cameras.
    auto screens = std::size_t{};
    if (const auto result = hasScreens(host, screens); result != Result::Ok || screens == 0) {
        withdrawPostProcessEntries(player);
        return result;
    }
    auto* camera = static_cast<Camera3D*>(nullptr);
    if (!cameraPath_.is_empty()) {
        camera = godot::Object::cast_to<Camera3D>(get_node_or_null(cameraPath_));
    }
    auto everyView = !camera; // #387: a camera the game names is the only one
    if (!camera && get_viewport()) {
        camera = get_viewport()->get_camera_3d();
    }
    // #128: a root scope in another Render View merges its Screens into the camera that draws that view.
    if (playback_ && playback_->renderer && playback_->renderer->rootRenderView() != "Game") {
        camera = render_views::cameraFor(playback_->renderer->rootRenderView(), this, nullptr);
        everyView = false;
    }
    auto seen = std::vector<SeenEntries>{};
    if (camera && camera->is_inside_tree() && camera->get_viewport()) {
        auto own = SeenEntries{};
        const auto result = seenBy(host, *camera, own);
        if (result != Result::Ok) {
            withdrawPostProcessEntries(player);
            return result;
        }
        // #125: a picture over the UI would get a flash or a vignette as a rectangle, and what lies behind it nothing.
        if (render_views::warnInPlace(camera->get_viewport(), *this, "a Post Process card")) {
            withdrawPostProcessEntries(player);
            return Result::Ok;
        }
        // A camera that gets nothing takes nothing from the others.
        if (own.count != 0) {
            seen.push_back(own);
            ensurePostProcessEffect(camera);
        }
    }
    if (const auto world = everyView ? worldOf(*this) : godot::Ref<godot::World3D>{}; world.is_valid()) {
        for (const auto id : viewports::drawing()) {
            const auto* viewport = godot::Object::cast_to<godot::Viewport>(godot::ObjectDB::get_instance(godot::ObjectID(id)));
            auto* other = viewport && viewport->find_world_3d() == world ? viewport->get_camera_3d() : nullptr;
            if (!other || other == camera || !other->is_inside_tree() || render_views::isPlace(viewport)) continue;
            auto item = SeenEntries{};
            if (const auto result = seenBy(host, *other, item); result != Result::Ok) return result;
            if (item.count == 0) continue;
            seen.push_back(item);
            ensurePostProcessEffect(other);
        }
    }
    publishPostProcessEntries(player, seen);
    return Result::Ok;
}

}
