#include "LiberaFxGodotRenderViews.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <array>
#include <chrono>
#include <mutex>
#include <string>

namespace liberafx::godot_adapter::render_views {

namespace {

constexpr std::uint64_t unseenBeforeLog = 5000; // milliseconds (about 300 frames)

// Namespace-scope state: no godot types here. Their constructors would run when the library loads, before
// godot-cpp is initialised, and the library would fail to load (Windows error 1114).
struct View final {
    std::string name; // UTF-8
    std::uint64_t mappedCamera = 0; // ObjectID of the last camera an effect mapped to it
    std::uint64_t lastCamera = 0; // ObjectID of the camera cameraFor found last (lookups without a tree)
    std::uint64_t firstFrame = 0, drawnFrame = 0;
    bool reported = false;
};

std::mutex lock;
std::array<View, kLbViewLayerCount> views;
bool reportedFull = false;

auto now() -> std::uint64_t
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// The slot of view (allocated when allocate); -1 for Game or when none is left.
auto slotOf(const godot::String& view, bool allocate) -> int
{
    if (view.is_empty() || view == "Game") return -1;
    const auto utf8 = std::string(view.utf8().get_data());
    for (auto index = 0; index < kLbViewLayerCount; ++index)
        if (views[static_cast<std::size_t>(index)].name == utf8) return index;
    if (!allocate) return -1;
    for (auto index = 0; index < kLbViewLayerCount; ++index)
    {
        auto& slot = views[static_cast<std::size_t>(index)];
        if (!slot.name.empty()) continue;
        slot.name = utf8;
        slot.firstFrame = slot.drawnFrame = now();
        return index;
    }
    if (!reportedFull)
    {
        reportedFull = true;
        godot::UtilityFunctions::push_warning("LiberaFX: more than ", kLbViewLayerCount,
            " Render Views; Render View '", view, "' draws into Game.");
    }
    return -1;
}

auto bitOf(int slot) -> std::uint32_t { return slot < 0 ? 0u : 1u << (kLbFirstViewLayerBit + slot); }

void addBit(godot::Camera3D* camera, std::uint32_t bit)
{
    if (camera && bit != 0 && (camera->get_cull_mask() & bit) == 0) camera->set_cull_mask(camera->get_cull_mask() | bit);
}

} // namespace

auto groupName(const godot::String& view) -> godot::String { return godot::String("libera_view_") + view; }

auto layerBit(const godot::String& view) -> std::uint32_t
{
    const auto guard = std::lock_guard(lock);
    return bitOf(slotOf(view, true));
}

void map(const godot::String& view, godot::Camera3D* camera)
{
    if (!camera) return;
    const auto guard = std::lock_guard(lock);
    const auto slot = slotOf(view, false); // only views some scope draws into hold a layer
    if (slot < 0) return;
    views[static_cast<std::size_t>(slot)].mappedCamera = camera->get_instance_id();
    addBit(camera, bitOf(slot));
}

auto cameraFor(const godot::String& view, const godot::Node* context, godot::Camera3D* fallback) -> godot::Camera3D*
{
    const auto guard = std::lock_guard(lock);
    const auto slot = slotOf(view, true);
    if (slot < 0) return fallback;
    auto& entry = views[static_cast<std::size_t>(slot)];
    const auto bit = bitOf(slot);
    auto* found = static_cast<godot::Camera3D*>(nullptr);
    if (entry.mappedCamera != 0)
    {
        found = godot::Object::cast_to<godot::Camera3D>(godot::ObjectDB::get_instance(entry.mappedCamera));
        if (!found || !found->is_inside_tree()) { found = nullptr; entry.mappedCamera = 0; }
        addBit(found, bit);
    }
    auto* tree = context && context->is_inside_tree() ? context->get_tree() : nullptr;
    if (tree)
    {
        const auto tagged = tree->get_nodes_in_group(groupName(view));
        for (auto index = 0; index < tagged.size(); ++index)
        {
            auto* camera = godot::Object::cast_to<godot::Camera3D>(tagged[index]);
            if (!camera) continue;
            addBit(camera, bit);
            if (!found) found = camera;
        }
    }
    if (!found && !tree && entry.lastCamera != 0)
    {
        found = godot::Object::cast_to<godot::Camera3D>(godot::ObjectDB::get_instance(entry.lastCamera));
        if (found && !found->is_inside_tree()) found = nullptr;
        return found ? found : fallback;
    }
    entry.lastCamera = found ? found->get_instance_id() : 0;
    const auto time = now();
    if (found) { entry.drawnFrame = time; entry.reported = false; }
    else if (!entry.reported && time > entry.drawnFrame + unseenBeforeLog)
    {
        entry.reported = true;
        godot::UtilityFunctions::push_warning("LiberaFX: Render View '", view, "' has no camera: add a Camera3D to group '",
            groupName(view), "' or map one with set_camera_view.");
    }
    return found ? found : fallback;
}

auto viewPosition(const godot::String& view, const godot::Node* context, const godot::Vector3& fallback) -> godot::Vector3
{
    auto* camera = cameraFor(view, context, nullptr);
    return camera && camera->is_inside_tree() ? camera->get_global_transform().origin : fallback;
}

} // namespace liberafx::godot_adapter::render_views
