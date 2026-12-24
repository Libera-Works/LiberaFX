// Post Process views (#112): the players' Screen entries per drawing camera, merged per view, and how the
// composite effect gets onto a camera's compositor.
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotPostProcessBloom.h"
#include "LiberaFxGodotRenderTargetLayerPass.h"
#include "LiberaFxGodotRenderTargetSlots.h"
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
        if (camera->second.players.empty()) {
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
            state.cameras[item.camera].players[player].assign(item.entries.begin(), item.entries.begin() + item.count);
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
    effects.append(effect);
    compositor->set_compositor_effects(effects);
}

void registerPostProcessClasses()
{
    ClassDB::register_class<LiberaPostProcessEffect>();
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
}

}
