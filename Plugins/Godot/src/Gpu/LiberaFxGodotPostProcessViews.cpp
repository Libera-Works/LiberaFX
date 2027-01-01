// What the players ask of the modules (#526) for each drawing camera, and how LIBERA's passes get onto a camera's compositor.
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotPostProcessController.h"
#include "LiberaFxGodotRadialBlur.h"
#include "LiberaFxGodotRenderTargetLayerPass.h"
#include "LiberaFxGodotRenderTargetSlots.h"
#include "LiberaFxGodotScreenDraw.h"
#include "LiberaFxGodotScreenEffect.h"
#include "LiberaFxGodotScreenRect.h"
#include "LiberaFxGodotScreenValues.h"
#include "LiberaFxGodotWorld.h"
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <iterator>
#include <map>
#include <vector>

namespace liberafx::godot_adapter {
using namespace godot;

namespace {
// By camera, then by player. Main thread.
struct Asked final {
    std::vector<post_process::ModuleEntry> modules;
    std::vector<post_process::RadialBlurPoint> blur;
};
using Entries = std::map<std::uint64_t, Asked>;

std::map<std::uint64_t, Entries>& cameras()
{
    static std::map<std::uint64_t, Entries> state;
    return state;
}

bool hasEffectFor(const TypedArray<CompositorEffect>& effects, std::int64_t camera)
{
    for (auto i = int64_t{}; i < effects.size(); ++i) {
        const auto* effect = Object::cast_to<LiberaPostProcessEffect>(effects[i].operator Object*());
        if (effect && (effect->get_camera_id() == 0 || effect->get_camera_id() == camera)) {
            return true;
        }
    }
    return false;
}
}

void publishPostProcessEntries(std::uint64_t player, const std::vector<SeenEntries>& seen)
{
    withdrawPostProcessEntries(player);
    for (const auto& item : seen) {
        cameras()[item.camera][player] = {{item.modules.begin(), item.modules.begin() + item.count}, item.blur};
    }
}

void withdrawPostProcessEntries(std::uint64_t player)
{
    auto& all = cameras();
    for (auto camera = all.begin(); camera != all.end();) {
        camera->second.erase(player);
        camera = camera->second.empty() ? all.erase(camera) : std::next(camera);
    }
}

void moduleEntries(std::uint64_t camera, std::vector<post_process::ModuleEntry>& entries, std::vector<post_process::RadialBlurPoint>& blur)
{
    const auto found = cameras().find(camera);
    if (found == cameras().end()) return;
    for (const auto& [player, asked] : found->second) {
        entries.insert(entries.end(), asked.modules.begin(), asked.modules.end());
        blur.insert(blur.end(), asked.blur.begin(), asked.blur.end());
    }
}

namespace {

// The compositor of the WorldEnvironment of the camera's world, read as a property (WorldEnvironment is not generated in
// every godot-cpp build).
Ref<Compositor> worldEnvironmentCompositor(Camera3D* camera)
{
    auto* tree = camera->get_tree();
    if (!tree || !tree->get_root()) {
        return {};
    }
    const auto environments = tree->get_root()->find_children("*", "WorldEnvironment", true, false);
    for (auto index = int64_t{}; index < environments.size(); ++index) {
        auto* node = Object::cast_to<Node>(environments[index]);
        if (!node || worldOf(*node) != worldOf(*camera)) {
            continue;
        }
        Ref<Compositor> compositor = node->get("compositor");
        if (compositor.is_valid()) {
            return compositor;
        }
    }
    return {};
}

}

auto drawingCompositor(Camera3D* camera, bool& shared) -> Ref<Compositor>
{
    auto compositor = camera->get_compositor();
    shared = false;
    if (compositor.is_null()) {
        // The camera draws with the World3D compositor (WorldEnvironment) when it has none of its own; adding one to
        // the camera would hide that compositor's effects.
        compositor = worldEnvironmentCompositor(camera);
        shared = compositor.is_valid();
    }
    if (compositor.is_null()) {
        compositor.instantiate();
        camera->set_compositor(compositor);
    }
    return compositor;
}

void ensurePostProcessEffect(Camera3D* camera)
{
    if (!camera || !camera->is_inside_tree()) {
        return;
    }
    const auto cameraId = static_cast<std::int64_t>(camera->get_instance_id());
    auto shared = false;
    const auto compositor = drawingCompositor(camera, shared);
    auto effects = compositor->get_compositor_effects();
    if (hasEffectFor(effects, cameraId)) {
        return;
    }
    auto effect = Ref<LiberaPostProcessEffect>{};
    effect.instantiate();
    // A shared compositor draws every camera of the world: match the view by transform there.
    effect->set_camera_id(shared ? 0 : cameraId);
    if (const auto world = camera->get_world_3d(); world.is_valid()) {
        effect->setScenario(world->get_scenario().get_id());
    }
    // #526: it draws the buffers that the modules read, so it stands before them.
    auto place = effects.size();
    for (auto index = int64_t{}; index < effects.size(); ++index) {
        if (Object::cast_to<LiberaScreenEffect>(effects[index].operator Object*())) {
            place = index;
            break;
        }
    }
    effects.insert(place, effect);
    compositor->set_compositor_effects(effects);
}

auto addScreenEffects(Compositor& compositor, std::int64_t camera) -> bool
{
    auto effects = compositor.get_compositor_effects();
    auto first = false;
    auto there = std::uint32_t{};
    for (auto index = int64_t{}; index < effects.size(); ++index) {
        auto* object = effects[index].operator Object*();
        first = first || Object::cast_to<LiberaPostProcessEffect>(object);
        if (const auto* effect = Object::cast_to<LiberaScreenEffect>(object)) there |= 1u << effect->get_module();
    }
    const auto before = effects.size();
    if (!first) {
        auto effect = Ref<LiberaPostProcessEffect>{};
        effect.instantiate();
        effect->set_camera_id(camera);
        effects.insert(0, effect);
    }
    for (auto module = 1; module <= int(post_process::kLbModules); ++module) {
        if (there & (1u << module)) continue;
        auto effect = Ref<LiberaScreenEffect>{};
        effect.instantiate();
        effect->set_module(module);
        effect->setCamera(static_cast<std::uint64_t>(camera));
        effects.append(effect);
    }
    if (effects.size() == before) return false;
    compositor.set_compositor_effects(effects);
    return true;
}

void ensureScreenEffects(Camera3D* camera, bool rects)
{
    ensurePostProcessEffect(camera);
    auto shared = false;
    const auto compositor = drawingCompositor(camera, shared);
    const auto id = static_cast<std::int64_t>(camera->get_instance_id());
    const auto effects = compositor->get_compositor_effects();
    auto ours = !shared; // made by drawingCompositor: nothing in it but what this plugin put there for this camera
    auto any = false;
    for (auto index = int64_t{}; index < effects.size(); ++index) {
        auto* object = effects[index].operator Object*();
        const auto* buffers = Object::cast_to<LiberaPostProcessEffect>(object);
        ours = ours && buffers && buffers->get_camera_id() == id;
        any = any || Object::cast_to<LiberaScreenEffect>(object);
    }
    if (any) return;
    if (ours) {
        addScreenEffects(**compositor, id);
        return;
    }
    static auto told = false;
    if (rects || told) return;
    told = true;
    UtilityFunctions::push_warning("LIBERA FX: the Compositor of the camera '", camera->get_name(), "' has none of the passes that show what effects ask for on "
        "the screen. Press 'Add LIBERA passes' on the LiberaPostProcessController, or call its add_passes. This is said once.");
}

void registerPostProcessClasses()
{
    ClassDB::register_class<LiberaPostProcessEffect>();
    ClassDB::register_class<LiberaScreenEffect>(); // #526
    ClassDB::register_class<LiberaScreenRect>();
    ClassDB::register_class<LiberaPostProcessController>();
    ClassDB::register_internal_class<LiberaRenderTargetLayerEffect>(); // #132
    render_targets::registerClasses();
}

void shutdownPostProcess()
{
    cameras().clear();
    screen_values::shutdown();
    screen_draw::release();
    radial_blur::release();
}

}
