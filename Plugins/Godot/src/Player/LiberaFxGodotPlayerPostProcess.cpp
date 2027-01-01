// LiberaFxEffect and the engine's post process (#526, docs/design/post-process.md §3): after each advance, what the effect asks of the modules
// as each camera sees it goes to the shared views (LiberaFxGodotPostProcess), which LiberaFxGodotScreenValues merges for the Controller.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotCameraProjection.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotScreenValues.h"
#include "LiberaFxGodotViewports.h"
#include "LiberaFxGodotWorld.h"
#include <godot_cpp/core/math.hpp>

#include <algorithm>
#include <vector>

namespace liberafx::godot_adapter {

namespace {

// What `camera` sees; count 0: nothing, or the camera has no projection.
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
    seen.blur.clear();
    auto result = host.postProcessModules(lanes.data(), projection.data(), seen.modules, seen.count);
    if (result == Result::Ok) result = host.radialBlurPoints(lanes.data(), projection.data(), seen.blur);
    if (result != Result::Ok) {
        seen.count = 0;
        seen.blur.clear();
    }
    return result == Result::NotReady ? Result::Ok : result;
}

// Whether the effect asks for anything at all, whatever any camera sees of it: with a camera that is always valid.
auto asks(SpawnableHost& host, std::size_t& count) -> Result
{
    constexpr auto camera = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto entries = std::array<post_process::ModuleEntry, post_process::kLbModules>{};
    const auto result = host.postProcessModules(camera.data(), defaultHostProjection().data(), entries, count);
    if (result != Result::Ok) count = 0;
    return result == Result::NotReady ? Result::Ok : result;
}

} // namespace

godot::PackedStringArray LiberaFxEffect::_get_configuration_warnings() const
{
    auto warnings = godot::PackedStringArray{};
    if (!is_inside_tree() || screen_values::controllerOf(*this)) return warnings;
    const auto& ports = packagePorts();
    if (std::any_of(ports.begin(), ports.end(), [](const auto& port) { return post_process::propertyIndex(port.name.c_str()) >= 0; }))
        warnings.push_back("This effect changes the screen, but the scene has no Controller for it, so nothing is seen of that. Add the node "
            "LiberaPostProcessController to the scene.");
    return warnings;
}

Result LiberaFxEffect::publishPostProcess(SpawnableHost& host) const
{
    const auto player = static_cast<std::uint64_t>(get_instance_id());
    // An effect that asks for nothing ends here: it does not look for cameras.
    auto count = std::size_t{};
    const auto asked = asks(host, count);
    if (const auto result = asked; result != Result::Ok || (count == 0 && !host.hasRadialBlurCards())) {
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
    // #128: a root scope in another Render View merges what it asks for into the camera that draws that view.
    if (playback_ && playback_->renderer && playback_->renderer->rootRenderView() != "Game") {
        camera = render_views::cameraFor(playback_->renderer->rootRenderView(), this, nullptr);
        everyView = false;
    }
    // #125: a picture over the UI would get a flash or a vignette as a rectangle, and what lies behind it nothing.
    if (camera && camera->get_viewport() && render_views::warnInPlace(camera->get_viewport(), *this, "a change of the screen")) {
        withdrawPostProcessEntries(player);
        return Result::Ok;
    }
    if (!screen_values::controllerOf(*this)) {
        screen_values::reportMissing(*this);
        withdrawPostProcessEntries(player);
        return Result::Ok;
    }
    auto seen = std::vector<SeenEntries>{};
    if (camera && camera->is_inside_tree() && camera->get_viewport()) {
        auto own = SeenEntries{};
        const auto result = seenBy(host, *camera, own);
        if (result != Result::Ok) {
            withdrawPostProcessEntries(player);
            return result;
        }
        // A camera that gets nothing takes nothing from the others.
        if (own.count != 0 || !own.blur.empty()) seen.push_back(own);
    }
    if (const auto world = everyView ? worldOf(*this) : godot::Ref<godot::World3D>{}; world.is_valid()) {
        for (const auto id : viewports::drawing()) {
            const auto* viewport = godot::Object::cast_to<godot::Viewport>(godot::ObjectDB::get_instance(godot::ObjectID(id)));
            auto* other = viewport && viewport->find_world_3d() == world ? viewport->get_camera_3d() : nullptr;
            if (!other || other == camera || !other->is_inside_tree() || render_views::isPlace(viewport)) continue;
            auto item = SeenEntries{};
            if (const auto result = seenBy(host, *other, item); result != Result::Ok) return result;
            if (item.count != 0 || !item.blur.empty()) seen.push_back(item);
        }
    }
    publishPostProcessEntries(player, seen);
    return Result::Ok;
}

}
