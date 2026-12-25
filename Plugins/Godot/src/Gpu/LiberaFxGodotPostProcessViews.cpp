// Post Process views (#112): the players' Screen entries per drawing camera, merged per view, and how the
// composite effect gets onto a camera's compositor.
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotPostProcessBloom.h"
#include "LiberaFxGodotPostProcessController.h"
#include "LiberaFxGodotRenderTargetLayerPass.h"
#include "LiberaFxGodotRenderTargetSlots.h"
#include "LiberaFxGodotScreenDraw.h"
#include "LiberaFxGodotScreenEffect.h"
#include "LiberaFxGodotScreenRect.h"
#include "LiberaFxGodotScreenValues.h"
#include "LiberaFxGodotViewports.h"
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <limits>
#include <map>
#include <mutex>
#include <vector>

namespace liberafx::godot_adapter {
using namespace godot;

namespace {
struct View final {
    Transform3D cameraTransform;
    std::map<std::uint64_t, std::vector<post_process::Entry>> players;
    std::map<std::uint64_t, std::vector<post_process::ModuleEntry>> modules; // #526
};

struct Views final {
    std::mutex mutex;
    std::map<std::uint64_t, View> cameras;
    std::vector<Transform3D> others; // drawing cameras that no effect sends to
    bool following = false; // beforeDraw is connected; main thread
};

Views& views()
{
    static Views state;
    return state;
}

// Caller holds the mutex.
void removePlayer(Views& state, std::uint64_t player)
{
    for (auto camera = state.cameras.begin(); camera != state.cameras.end();) {
        camera->second.players.erase(player);
        camera->second.modules.erase(player);
        if (camera->second.players.empty() && camera->second.modules.empty()) {
            camera = state.cameras.erase(camera);
        } else {
            ++camera;
        }
    }
}

auto distance(const Transform3D& a, const Transform3D& b) -> real_t
{
    return a.origin.distance_squared_to(b.origin) + (a.basis.get_column(2) - b.basis.get_column(2)).length_squared();
}

// Caller holds the mutex.
auto merged(const View& view, post_process::Block& block) -> bool
{
    auto entries = std::vector<post_process::Entry>{};
    for (const auto& [player, items] : view.players) {
        entries.insert(entries.end(), items.begin(), items.end());
    }
    auto active = std::uint32_t{};
    block = post_process::merge(entries.data(), entries.size(), active);
    return active > 0;
}

// frame_pre_draw (main thread), while an effect sends Screens: everything has moved, so the cameras are where the
// picture is drawn from, and the bloom of all effects is known.
void beforeDraw()
{
    auto& state = views();
    auto blooms = std::vector<std::pair<Camera3D*, float>>{};
    {
        const auto lock = std::lock_guard{state.mutex};
        for (auto view = state.cameras.begin(); view != state.cameras.end();) {
            auto* camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(ObjectID(view->first)));
            if (!camera || !camera->is_inside_tree()) {
                view = state.cameras.erase(view);
                continue;
            }
            view->second.cameraTransform = camera->get_camera_transform().orthonormalized();
            auto block = post_process::Block{};
            if (merged(view->second, block) && block[post_process::Bloom] != 0) {
                blooms.emplace_back(camera, block[post_process::Bloom]);
            }
            ++view;
        }
        state.others.clear();
        for (const auto id : viewports::drawing()) {
            const auto* viewport = Object::cast_to<Viewport>(ObjectDB::get_instance(ObjectID(id)));
            const auto* camera = viewport ? viewport->get_camera_3d() : nullptr;
            if (camera && camera->is_inside_tree() && state.cameras.count(camera->get_instance_id()) == 0) {
                state.others.push_back(camera->get_camera_transform().orthonormalized());
            }
        }
    }
    for (const auto& [camera, delta] : blooms) {
        bloom::apply(*camera, delta);
    }
    bloom::endFrame();
    if (state.cameras.empty() && !bloom::active()) {
        state.following = false;
        RenderingServer::get_singleton()->disconnect("frame_pre_draw", callable_mp_static(&beforeDraw));
    }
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
    auto& state = views();
    {
        const auto lock = std::lock_guard{state.mutex};
        removePlayer(state, player);
        for (const auto& item : seen) {
            auto& view = state.cameras[item.camera];
            if (item.count != 0) view.players[player].assign(item.entries.begin(), item.entries.begin() + item.count);
            if (item.moduleCount != 0) view.modules[player].assign(item.modules.begin(), item.modules.begin() + item.moduleCount);
        }
    }
    auto* server = RenderingServer::get_singleton();
    if (!seen.empty() && !state.following && server) {
        state.following = server->connect("frame_pre_draw", callable_mp_static(&beforeDraw)) == OK;
    }
}

void withdrawPostProcessEntries(std::uint64_t player)
{
    auto& state = views();
    const auto lock = std::lock_guard{state.mutex};
    removePlayer(state, player);
}

void moduleEntries(std::uint64_t camera, std::vector<post_process::ModuleEntry>& entries)
{
    auto& state = views();
    const auto lock = std::lock_guard{state.mutex};
    const auto found = state.cameras.find(camera);
    if (found == state.cameras.end()) return;
    for (const auto& [player, items] : found->second.modules) entries.insert(entries.end(), items.begin(), items.end());
}

bool mergedPostProcessBlock(std::uint64_t camera, const Transform3D& renderTransform, post_process::Block& block)
{
    auto& state = views();
    const auto lock = std::lock_guard{state.mutex};
    if (camera != 0) {
        const auto found = state.cameras.find(camera);
        return found != state.cameras.end() && merged(found->second, block);
    }
    // A shared compositor (WorldEnvironment) or one the user added: the view drawn from this transform.
    const View* chosen = nullptr;
    auto nearest = std::numeric_limits<real_t>::max();
    for (const auto& [id, view] : state.cameras) {
        const auto away = distance(view.cameraTransform, renderTransform);
        if (away < nearest) {
            nearest = away;
            chosen = &view;
        }
    }
    for (const auto& other : state.others) {
        if (distance(other, renderTransform) < nearest) {
            return false;
        }
    }
    return chosen && merged(*chosen, block);
}

namespace {

// The WorldEnvironment's compositor in the camera's scene, read as a property (WorldEnvironment is not generated in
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
        if (!node) {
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
    auto& state = views();
    if (auto* server = RenderingServer::get_singleton(); server && state.following) {
        server->disconnect("frame_pre_draw", callable_mp_static(&beforeDraw));
    }
    state.following = false;
    bloom::shutdown();
    screen_values::shutdown();
    screen_draw::release();
}

}
