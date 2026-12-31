#include "LiberaFxGodotScreenValues.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotPostProcessController.h"
#include "LiberaFxGodotRenderTargetSlots.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotScreenRect.h"
#include "LiberaFxGodotViewports.h"
#include "LiberaFxGodotWorld.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <limits>
#include <map>
#include <mutex>

namespace liberafx::godot_adapter::screen_values {
using namespace godot;

namespace {

struct State final
{
    std::mutex mutex;
    std::vector<View> views; // guarded
    // Main thread, in the order in which they came.
    std::vector<LiberaPostProcessController*> controllers;
    std::vector<LiberaScreenRect*> rects;
    std::map<std::uint64_t, std::uint64_t> prepared; // a camera and the compositor that it was prepared with
    bool following = false, toldMissing = false;
};

auto state() -> State&
{
    static auto value = State{};
    return value;
}

auto distance(const Transform3D& a, const Transform3D& b) -> real_t
{
    return a.origin.distance_squared_to(b.origin) + (a.basis.get_column(2) - b.basis.get_column(2)).length_squared();
}

auto lane(post_process::Module module) -> std::size_t { return static_cast<std::size_t>(module) - 1; }

void collect(View& view, const Viewport& viewport, const LiberaPostProcessController& controller)
{
    using post_process::Module;
    view.controlled = true;
    auto weights = std::array<float, post_process::kLbModules>{};
    for (auto index = std::size_t{}; index < weights.size(); ++index)
        weights[index] = static_cast<float>(controller.weightOf(static_cast<Module>(index + 1)));
    auto entries = std::vector<post_process::ModuleEntry>{};
    moduleEntries(view.camera, entries, view.blur);
    auto merged = std::array<post_process::ModuleEntry, post_process::kLbModules>{};
    const auto count = post_process::mergeModules(entries.data(), entries.size(), weights.data(), weights.size(), merged.data());
    for (auto index = std::size_t{}; index < count; ++index) view.modules[lane(merged[index].module)] = merged[index];
    auto& blur = view.modules[lane(Module::RadialBlur)];
    blur = {};
    const auto all = post_process::mergeRadialBlur(view.blur, weights[lane(Module::RadialBlur)]);
    if (!view.blur.empty())
    {
        blur.module = Module::RadialBlur;
        blur.values = {all.strength, all.u, all.v};
        view.blurOpacity = all.opacity;
        view.blurTaps = static_cast<float>(controller.get_radial_blur_taps());
    }
    const auto world = viewport.find_world_3d();
    const auto strength = weights[lane(Module::Distortion)];
    if (strength > 0 && world.is_valid() && render_targets::drawsDistortion(world->get_scenario().get_id()))
    {
        auto& distortion = view.modules[lane(Module::Distortion)];
        distortion.module = Module::Distortion;
        distortion.values[0] = strength;
    }
}

// frame_pre_draw (main thread), while there is a Controller: everything has moved, so the cameras are where the picture is drawn from.
void update()
{
    auto& all = state();
    auto views = std::vector<View>{};
    auto prepared = std::map<std::uint64_t, std::uint64_t>{};
    auto seen = std::vector<const LiberaScreenRect*>{};
    for (const auto id : viewports::drawing())
    {
        auto* viewport = Object::cast_to<Viewport>(ObjectDB::get_instance(ObjectID(id)));
        auto* camera = viewport ? viewport->get_camera_3d() : nullptr;
        if (!camera || !camera->is_inside_tree()) continue;
        auto view = View{};
        view.camera = camera->get_instance_id();
        view.transform = camera->get_camera_transform().orthonormalized();
        // A picture over the UI (#125) would get a flash or a vignette as a rectangle.
        const auto* controller = render_views::isPlace(viewport) ? nullptr : controllerOf(*viewport);
        if (controller) collect(view, *viewport, *controller);
        for (auto* rect : all.rects)
        {
            if (rect->get_viewport() != viewport) continue;
            rect->update(view);
            seen.push_back(rect);
        }
        const auto used = std::any_of(view.modules.begin(), view.modules.end(), [](const auto& item) { return item.module != post_process::Module{}; });
        if (used)
        {
            const auto own = [&] { const auto compositor = camera->get_compositor(); return compositor.is_valid() ? compositor->get_instance_id() : std::uint64_t{}; };
            const auto known = all.prepared.find(view.camera);
            if (known == all.prepared.end() || known->second != own()) ensureScreenEffects(camera, view.rects != 0);
            prepared[view.camera] = own();
        }
        views.push_back(std::move(view));
    }
    all.prepared = std::move(prepared);
    for (auto* rect : all.rects)
    {
        auto none = View{};
        if (std::find(seen.begin(), seen.end(), rect) == seen.end()) rect->update(none);
    }
    const auto lock = std::lock_guard{all.mutex};
    all.views = std::move(views);
}

void follow(bool on)
{
    auto& all = state();
    auto* server = RenderingServer::get_singleton();
    if (!server || on == all.following) return;
    if (on)
    {
        all.following = server->connect("frame_pre_draw", callable_mp_static(&update)) == OK;
        return;
    }
    server->disconnect("frame_pre_draw", callable_mp_static(&update));
    all.following = false;
    const auto lock = std::lock_guard{all.mutex};
    all.views.clear();
}

} // namespace

auto View::on(post_process::Module module) const -> const post_process::ModuleEntry*
{
    const auto index = lane(module);
    return index < modules.size() && modules[index].module == module ? &modules[index] : nullptr;
}

auto find(std::uint64_t camera, const Transform3D& transform, View& view) -> bool
{
    auto& all = state();
    const auto lock = std::lock_guard{all.mutex};
    auto found = all.views.end();
    if (camera != 0)
        found = std::find_if(all.views.begin(), all.views.end(), [&](const auto& item) { return item.camera == camera; });
    else
        found = std::min_element(all.views.begin(), all.views.end(), [&](const auto& a, const auto& b) { return distance(a.transform, transform) < distance(b.transform, transform); });
    if (found == all.views.end()) return false;
    view = *found;
    return true;
}

auto controllerOf(const Node& node) -> const LiberaPostProcessController*
{
    const auto& all = state().controllers;
    if (all.empty()) return nullptr;
    const auto world = worldOf(node);
    if (world.is_null()) return nullptr;
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto* item) { return item->isEnabled() && worldOf(*item) == world; });
    return found == all.end() ? nullptr : *found;
}

auto isSecond(const LiberaPostProcessController& controller) -> bool
{
    if (!controller.is_inside_tree() || !controller.isEnabled()) return false;
    const auto* working = controllerOf(controller);
    return working && working != &controller;
}

void add(LiberaPostProcessController& controller)
{
    // That of the live preview only fills in: one of the scene comes first, whenever it is added.
    auto& all = state().controllers;
    const auto isPreview = [](const auto* item) { return item->has_meta("libera_preview"); };
    all.insert(isPreview(&controller) ? all.end() : std::find_if(all.begin(), all.end(), isPreview), &controller);
    follow(true);
}

void remove(LiberaPostProcessController& controller)
{
    auto& all = state();
    all.controllers.erase(std::remove(all.controllers.begin(), all.controllers.end(), &controller), all.controllers.end());
    if (!all.controllers.empty()) return;
    follow(false);
    for (auto* rect : all.rects)
    {
        auto none = View{};
        rect->update(none);
    }
}

void add(LiberaScreenRect& rect)
{
    state().rects.push_back(&rect);
}

void remove(LiberaScreenRect& rect)
{
    auto& all = state().rects;
    all.erase(std::remove(all.begin(), all.end(), &rect), all.end());
}

void reportMissing(const Node& effect)
{
    auto& all = state();
    if (all.toldMissing || !all.controllers.empty()) return;
    all.toldMissing = true;
    UtilityFunctions::push_warning("LIBERA FX: the effect '", effect.get_name(), "' changes the screen, but the world has no Controller for it, so nothing is "
        "seen of that. Add the node LiberaPostProcessController to the scene. This is said once.");
}

auto parameterName(const post_process::ModuleProperty& property) -> StringName
{
    const auto parts = String(property.name).split("."); // PostProcess.RadialBlur.Strength
    return StringName("libera_" + parts[1].to_snake_case() + "_" + parts[2].to_snake_case());
}

void shutdown()
{
    follow(false);
}

} // namespace liberafx::godot_adapter::screen_values
