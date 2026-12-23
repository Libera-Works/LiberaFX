// Post Process views (#112): the players' Screen entries per drawing camera, merged per view, and how the
// composite effect gets onto a camera's compositor.
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotRenderTargetLayerPass.h"
#include "LiberaFxGodotRenderTargetSlots.h"
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/class_db.hpp>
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

void publishPostProcessEntries(std::uint64_t player, std::uint64_t camera, const Transform3D& cameraTransform,
                               const post_process::Entry* entries, std::size_t count)
{
    auto& state = views();
    const auto lock = std::lock_guard{state.mutex};
    removePlayer(state, player);
    if (count == 0 || !entries || camera == 0) {
        return;
    }
    auto& view = state.cameras[camera];
    view.cameraTransform = cameraTransform;
    view.players[player].assign(entries, entries + count);
}

void withdrawPostProcessEntries(std::uint64_t player)
{
    auto& state = views();
    const auto lock = std::lock_guard{state.mutex};
    removePlayer(state, player);
}

bool mergedPostProcessBlock(std::uint64_t camera, const Transform3D& renderTransform, post_process::Block& block)
{
    auto entries = std::vector<post_process::Entry>{};
    {
        auto& state = views();
        const auto lock = std::lock_guard{state.mutex};
        const View* chosen = nullptr;
        if (camera != 0) {
            const auto found = state.cameras.find(camera);
            if (found == state.cameras.end()) {
                return false;
            }
            chosen = &found->second;
        } else {
            // A shared compositor (WorldEnvironment) or one the user added: the view drawn from this transform.
            auto nearest = std::numeric_limits<real_t>::max();
            for (const auto& [id, view] : state.cameras) {
                const auto distance = view.cameraTransform.origin.distance_squared_to(renderTransform.origin) +
                    (view.cameraTransform.basis.get_column(2) - renderTransform.basis.get_column(2)).length_squared();
                if (distance < nearest) {
                    nearest = distance;
                    chosen = &view;
                }
            }
        }
        if (!chosen) {
            return false;
        }
        for (const auto& [player, items] : chosen->players) {
            entries.insert(entries.end(), items.begin(), items.end());
        }
    }
    auto active = std::uint32_t{};
    block = post_process::merge(entries.data(), entries.size(), active);
    return active > 0;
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

}
