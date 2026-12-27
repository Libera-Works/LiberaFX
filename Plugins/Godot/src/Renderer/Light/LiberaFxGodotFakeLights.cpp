// #150 stage 2, main thread: which fake lights each camera sees, and how the pass gets onto a camera. The pass itself is in
// LiberaFxGodotFakeLightPass.cpp.
#include "LiberaFxGodotFakeLights.h"
#include "liberafx/engine/Renderer/LbFakeLight.h"
#include "LiberaFxGodotDrawVisibility.h"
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

auto unsupported() -> const char*
{
    auto* server = RenderingServer::get_singleton();
    if (!server || !server->get_rendering_device()) return "the Compatibility renderer cannot draw them.";
    if (server->get_current_rendering_method() != "mobile") return nullptr;
    for (const auto id : viewports::drawing())
        if (const auto* viewport = Object::cast_to<Viewport>(ObjectDB::get_instance(id)); viewport && viewport->get_msaa_3d() != Viewport::MSAA_DISABLED)
            return "the Mobile renderer cannot draw them while MSAA is on.";
    return nullptr;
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

namespace {
// Main thread, kept: every card asks every frame.
std::vector<Shown> cameras;
std::vector<lod_views::CameraGroup> groups;

// The cameras that draw the card, in `cameras`; box: only those whose view it touches.
void findCameras(const Node3D& node, std::uint64_t instanceKey, std::uint32_t viewLayer, const AABB* box)
{
    cameras.clear();
    const auto world = worldOf(node);
    lod_views::cameraGroups(instanceKey, viewLayer, groups);
    for (const auto& group : groups)
    {
        auto* camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(group.camera));
        if (!camera || !camera->is_inside_tree() || camera->get_world_3d() != world) continue;
        if (box && !visibility::Tracker::seenBy(*camera, *box)) continue;
        ensureEffect(*camera);
        cameras.push_back({group.camera, camera->get_camera_transform()});
    }
}
} // namespace

void show(Set& set, const Node3D& node, std::uint64_t instanceKey, std::uint32_t viewLayer, const GpuRows& rows, const AABB& box,
    double unitsPerMetre)
{
    findCameras(node, instanceKey, viewLayer, box.size == Vector3() ? nullptr : &box);
    const auto guard = std::lock_guard(set.mutex);
    set.cameras = cameras;
    set.rows = rows;
    set.unitsPerMetre = static_cast<float>(unitsPerMetre);
}

void show(Set& set, const Node3D& node, std::uint64_t instanceKey, std::uint32_t viewLayer, const std::vector<draw::Light>& lights,
    double unitsPerMetre)
{
    if (lights.empty()) cameras.clear();
    else findCameras(node, instanceKey, viewLayer, nullptr);
    const auto guard = std::lock_guard(set.mutex);
    set.cameras = cameras;
    set.lights = lights;
    set.unitsPerMetre = static_cast<float>(unitsPerMetre);
}

void hide(Set& set)
{
    const auto guard = std::lock_guard(set.mutex);
    set.cameras.clear();
    set.lights.clear();
    set.rows = {};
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
    out.gpu.clear();
    out.limit = false;
    auto& all = state();
    const auto guard = std::lock_guard(all.mutex);
    if (camera == 0) camera = nearestCamera(all, transform);
    const auto toCamera = transform.affine_inverse();
    auto lanes = std::array<double, 12>{};
    for (auto row = 0; row < 3; ++row)
    {
        const auto turn = row == 2 ? -1.0 : 1.0; // Godot's camera looks along -z
        for (auto column = 0; column < 3; ++column) lanes[static_cast<std::size_t>(row * 4 + column)] = turn * toCamera.basis.rows[row][column];
        lanes[static_cast<std::size_t>(row * 4 + 3)] = turn * toCamera.origin[row];
    }
    for (const auto& item : all.sets)
    {
        const auto set = item.lock();
        if (!set) continue;
        const auto inner = std::lock_guard(set->mutex);
        if (std::none_of(set->cameras.begin(), set->cameras.end(), [&](const auto& shown) { return shown.camera == camera; })) continue;
        const auto unit = set->unitsPerMetre;
        out.unitsPerMetre = unit;
        if (set->rows.outputs.is_valid())
        {
            out.gpu.push_back({set->rows, unit});
            out.gpu.back().rows.toWorld = toCamera * set->rows.toWorld;
        }
        draw::addFakeLights(set->lights.data(), set->lights.size(), lanes, unit, out.rows, out.limit);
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
