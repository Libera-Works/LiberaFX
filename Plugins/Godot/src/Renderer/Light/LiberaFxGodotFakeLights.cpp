// #150 stage 2, main thread: which fake lights each camera sees, and how the pass gets onto a camera. The pass itself is in
// LiberaFxGodotFakeLightPass.cpp.
#include "LiberaFxGodotFakeLights.h"
#include "LiberaFxGodotLodViews.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotWorld.h"
#include "LiberaFxGodotViewports.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <string>
#include <utility>

namespace liberafx::godot_adapter::fake_lights {
using namespace godot;

namespace {
struct State final {
    std::mutex mutex;
    std::vector<std::weak_ptr<Set>> sets;
    std::map<std::uint64_t, std::uint32_t> steps; // camera -> n of its last picture
    double resolution = 0;
    bool resolutionRead = false;
};

auto state() -> State&
{
    static State value;
    return value;
}

auto apart(const Transform3D& a, const Transform3D& b) -> double
{
    return a.origin.distance_squared_to(b.origin) + (a.basis.get_column(2) - b.basis.get_column(2)).length_squared();
}

// Once in a run for each reason.
void note(bool& said, const char* text)
{
    if (!std::exchange(said, true)) UtilityFunctions::print("LIBERA FX: a fake light is drawn as an engine light: ", text);
}

// Main thread: camera -> the frame its compositor was looked at last.
std::map<std::uint64_t, std::uint64_t> lookedAt;
constexpr auto kLbLookAgainFrames = std::uint64_t{30};

void ensureEffect(Camera3D& camera)
{
    const auto id = static_cast<std::uint64_t>(camera.get_instance_id());
    const auto frame = Engine::get_singleton()->get_process_frames();
    const auto known = lookedAt.find(id);
    if (known != lookedAt.end() && frame - known->second < kLbLookAgainFrames) return;
    for (auto it = lookedAt.begin(); it != lookedAt.end();) // cameras that are gone
        it = frame - it->second > 60 * kLbLookAgainFrames ? lookedAt.erase(it) : std::next(it);
    lookedAt[id] = frame;
    auto shared = false;
    const auto compositor = drawingCompositor(&camera, shared);
    if (compositor.is_null()) return;
    auto effects = compositor->get_compositor_effects();
    for (auto index = std::int64_t{}; index < effects.size(); ++index)
        if (auto* effect = Object::cast_to<LiberaFakeLightEffect>(effects[index].operator Object*());
            effect && (effect->camera() == 0 || effect->camera() == id))
            return effect->need(true);
    auto effect = Ref<LiberaFakeLightEffect>{};
    effect.instantiate();
    effect->setCamera(shared ? 0 : id);
    effect->need(true);
    effects.append(effect);
    compositor->set_compositor_effects(effects);
}
} // namespace

auto supported() -> bool
{
    static auto saidRenderer = false;
    static auto saidMsaa = false;
    auto* server = RenderingServer::get_singleton();
    if (!server || !server->get_rendering_device())
    {
        note(saidRenderer, "the Compatibility renderer cannot draw a fake one.");
        return false;
    }
    if (server->get_current_rendering_method() != "mobile") return true;
    for (const auto id : viewports::drawing())
        if (const auto* viewport = Object::cast_to<Viewport>(ObjectDB::get_instance(id)); viewport && viewport->get_msaa_3d() != Viewport::MSAA_DISABLED)
        {
            note(saidMsaa, "the Mobile renderer cannot draw a fake one while MSAA is on.");
            return false;
        }
    return true;
}

auto create() -> std::shared_ptr<Set>
{
    auto made = std::make_shared<Set>();
    auto& all = state();
    const auto guard = std::lock_guard(all.mutex);
    all.sets.erase(std::remove_if(all.sets.begin(), all.sets.end(), [](const auto& item) { return item.expired(); }), all.sets.end());
    all.sets.push_back(made);
    return made;
}

void show(Set& set, const Node3D& node, std::uint64_t instanceKey, std::uint32_t viewLayer, const std::vector<draw::Light>& lights,
    double unitsPerMetre)
{
    auto cameras = std::vector<Shown>{};
    if (!lights.empty())
    {
        const auto world = worldOf(node);
        auto groups = std::vector<lod_views::CameraGroup>{};
        lod_views::cameraGroups(instanceKey, viewLayer, groups);
        for (const auto& group : groups)
        {
            auto* camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(group.camera));
            if (!camera || !camera->is_inside_tree() || camera->get_world_3d() != world) continue;
            ensureEffect(*camera);
            cameras.push_back({group.camera, camera->get_camera_transform()});
        }
    }
    const auto guard = std::lock_guard(set.mutex);
    set.cameras = std::move(cameras);
    set.lights = lights;
    set.unitsPerMetre = static_cast<float>(unitsPerMetre);
}

void hide(Set& set)
{
    const auto guard = std::lock_guard(set.mutex);
    set.cameras.clear();
    set.lights.clear();
}

void setResolution(double resolution)
{
    if (!std::isfinite(resolution) || resolution < 0) return;
    auto& all = state();
    const auto guard = std::lock_guard(all.mutex);
    all.resolution = resolution;
    all.resolutionRead = true;
}

auto resolution() -> double
{
    auto& all = state();
    {
        const auto guard = std::lock_guard(all.mutex);
        if (all.resolutionRead) return all.resolution;
    }
    auto* settings = ProjectSettings::get_singleton();
    const auto wanted = settings ? static_cast<double>(settings->get_setting(kLbResolutionSetting, 0.0)) : 0.0;
    const auto guard = std::lock_guard(all.mutex);
    if (!std::exchange(all.resolutionRead, true) && std::isfinite(wanted) && wanted > 0) all.resolution = wanted;
    return all.resolution;
}

auto usedResolution(std::uint64_t camera) -> double
{
    auto& all = state();
    const auto guard = std::lock_guard(all.mutex);
    const auto found = all.steps.find(camera);
    return found == all.steps.end() ? 0.0 : 1.0 / found->second;
}

namespace {
// Caller holds the state's mutex. The published camera a shared compositor draws now.
auto nearestCamera(const State& all, const Transform3D& transform) -> std::uint64_t
{
    auto best = std::uint64_t{};
    auto least = std::numeric_limits<double>::max();
    for (const auto& item : all.sets)
        if (const auto set = item.lock())
        {
            const auto guard = std::lock_guard(set->mutex);
            for (const auto& shown : set->cameras)
                if (const auto distance = apart(shown.transform, transform); distance < least)
                {
                    least = distance;
                    best = shown.camera;
                }
        }
    return best;
}
} // namespace

void collect(std::uint64_t camera, const Transform3D& transform, CameraList& out)
{
    out.rows.clear();
    auto& all = state();
    const auto guard = std::lock_guard(all.mutex);
    if (camera == 0) camera = nearestCamera(all, transform);
    const auto toCamera = transform.affine_inverse();
    for (const auto& item : all.sets)
    {
        const auto set = item.lock();
        if (!set) continue;
        const auto inner = std::lock_guard(set->mutex);
        if (std::none_of(set->cameras.begin(), set->cameras.end(), [&](const auto& shown) { return shown.camera == camera; })) continue;
        const auto unit = set->unitsPerMetre;
        out.smallest = 0.2f * unit;
        for (const auto& light : set->lights)
        {
            const auto at = toCamera.xform(Vector3(static_cast<real_t>(light.position[0]), static_cast<real_t>(light.position[1]),
                static_cast<real_t>(light.position[2])));
            if (at.z >= light.radius) continue; // behind the camera
            const auto strength = unit * unit;  // of a light at one host unit
            out.rows.insert(out.rows.end(), {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(-at.z), light.radius,
                light.color[0] * strength, light.color[1] * strength, light.color[2] * strength, 0.0f});
        }
    }
}

void used(std::uint64_t camera, const Transform3D& transform, std::uint32_t step)
{
    auto& all = state();
    const auto guard = std::lock_guard(all.mutex);
    if (camera == 0) camera = nearestCamera(all, transform);
    if (step == 0) all.steps.erase(camera);
    else if (camera != 0) all.steps[camera] = step;
}

void registerClasses()
{
    ClassDB::register_internal_class<LiberaFakeLightEffect>();
}

} // namespace liberafx::godot_adapter::fake_lights
