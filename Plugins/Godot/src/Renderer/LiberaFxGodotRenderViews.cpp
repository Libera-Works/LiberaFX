#include "LiberaFxGodotRenderViews.h"
#include "liberafx/Numbers.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <string>

namespace liberafx::godot_adapter::render_views {

namespace {

// Namespace-scope state: no godot types here. Their constructors would run when the library loads, before
// godot-cpp is initialised, and the library would fail to load (Windows error 1114).
struct View final {
    std::string name; // UTF-8
    std::uint64_t mappedCamera = 0; // ObjectID of the last camera an effect mapped to it
    std::uint64_t lastCamera = 0; // ObjectID of the camera cameraFor found last (lookups without a tree)
    std::uint64_t firstFrame = 0, drawnFrame = 0;
    bool reported = false;
};

struct Place final {
    std::uint64_t viewport = 0, camera = 0; // ObjectIDs
    std::string view;
};
struct Playing final {
    std::uint64_t effect = 0;
    std::uint32_t layers = 0;
};

std::mutex lock;
std::vector<Place> places;
std::atomic<int> placeCount{0}; // without a place the questions below cost no lock
std::vector<Playing> playing;
std::array<View, kLbViewLayerCount> views;
std::atomic<std::uint64_t> effectPlace{kLbNoEffect};
struct Given final { std::uint64_t camera = 0; std::uint32_t layers = 0; };
std::mutex givenLock; // apart from lock: the render thread waits for no call into the engine
std::vector<Given> given;
bool reportedFull = false;

auto now() -> std::uint64_t
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// The slot of view (allocated when allocate); -1 for Game or when none is left.
auto slotOf(const godot::String& view, bool allocate, bool report = true) -> int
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
    if (report && !reportedFull)
    {
        reportedFull = true;
        godot::UtilityFunctions::push_warning("LiberaFX: more than ", kLbViewLayerCount,
            " Render Views; Render View '", view, "' draws into Game.");
    }
    return -1;
}

auto bitOf(int slot) -> std::uint32_t { return slot < 0 ? 0u : 1u << (kLbFirstViewLayerBit + slot); }

void note(std::uint64_t camera, std::uint32_t bit)
{
    const auto guard = std::lock_guard(givenLock);
    for (auto& item : given)
        if (item.camera == camera) { item.layers |= bit; return; }
    given.erase(std::remove_if(given.begin(), given.end(), [](const Given& item) { return !godot::ObjectDB::get_instance(item.camera); }),
        given.end());
    given.push_back({camera, bit});
}

void addBit(godot::Camera3D* camera, std::uint32_t bit)
{
    if (camera && bit != 0) note(camera->get_instance_id(), bit);
    if (camera && bit != 0 && (camera->get_cull_mask() & bit) == 0) camera->set_cull_mask(camera->get_cull_mask() | bit);
}

} // namespace

auto groupName(const godot::String& view) -> godot::String { return godot::String("libera_view_") + view; }

auto layerBit(const godot::String& view) -> std::uint32_t
{
    const auto guard = std::lock_guard(lock);
    return bitOf(slotOf(view, true));
}

auto tryLayerBit(const godot::String& view) -> std::uint32_t
{
    const auto guard = std::lock_guard(lock);
    return bitOf(slotOf(view, true, false));
}

void addPlace(const godot::Viewport& viewport, const godot::String& view, const godot::Camera3D& camera)
{
    const auto guard = std::lock_guard(lock);
    places.push_back({viewport.get_instance_id(), camera.get_instance_id(), view.utf8().get_data()});
    note(camera.get_instance_id(), bitOf(slotOf(view, false)));
    placeCount = static_cast<int>(places.size());
}

void removePlace(std::uint64_t viewport)
{
    const auto guard = std::lock_guard(lock);
    places.erase(std::remove_if(places.begin(), places.end(), [&](const Place& place) { return place.viewport == viewport; }),
        places.end());
    placeCount = static_cast<int>(places.size());
}

auto isPlace(const godot::Viewport* viewport) -> bool
{
    if (placeCount == 0 || !viewport) return false;
    const auto guard = std::lock_guard(lock);
    const auto id = static_cast<std::uint64_t>(viewport->get_instance_id());
    return std::any_of(places.begin(), places.end(), [&](const Place& place) { return place.viewport == id; });
}

auto placeCamera(const godot::String& view, const godot::Node* context) -> godot::Camera3D*
{
    if (placeCount == 0 || !context || !context->is_inside_tree()) return nullptr;
    const auto guard = std::lock_guard(lock);
    const auto* viewport = context->get_viewport();
    const auto id = viewport ? static_cast<std::uint64_t>(viewport->get_instance_id()) : 0;
    const auto own = effectPlace.load();
    for (const auto& place : places)
        if ((place.viewport == id || place.camera == own) && view == godot::String::utf8(place.view.c_str()))
            return godot::Object::cast_to<godot::Camera3D>(godot::ObjectDB::get_instance(place.camera));
    return nullptr;
}

auto warnInPlace(const godot::Viewport* viewport, const godot::Node& node, const char* card) -> bool
{
    if (!isPlace(viewport)) return false;
    const auto* effect = &node; // or a node of its drawing below it
    while (effect->get("package").get_type() != godot::Variant::OBJECT && effect->get_parent() && effect->get_parent() != viewport)
        effect = effect->get_parent();
    const auto package = godot::Ref<godot::Resource>(effect->get("package"));
    const auto file = package.is_valid() ? package->get_path() : godot::String();
    const auto name = file.is_empty() ? godot::String(effect->get_name()) : file;
    static auto told = std::set<std::string>{};
    if (!told.insert((name + godot::String(card)).utf8().get_data()).second) return true;
    const auto* place = viewport->get_parent();
    godot::UtilityFunctions::push_warning("LIBERA FX: ", card, " of the effect '", name, "' does nothing in the View Place '",
        place ? godot::String(place->get_path()) : godot::String(),
        "'. A place shows the effect itself; it cannot change the UI or the level behind it.");
    return true;
}

ScopedPlaceCamera::ScopedPlaceCamera(std::uint64_t camera) : previous_(effectPlace.exchange(camera)) {}
ScopedPlaceCamera::~ScopedPlaceCamera() { effectPlace = previous_; }
auto currentPlaceCamera() -> std::uint64_t { return effectPlace; }

void setPlaying(std::uint64_t effect, std::uint32_t layers)
{
    const auto guard = std::lock_guard(lock);
    playing.erase(std::remove_if(playing.begin(), playing.end(), [&](const Playing& item) { return item.effect == effect; }),
        playing.end());
    if (layers != 0) playing.push_back({effect, layers});
}

void playingOn(std::uint32_t layer, std::vector<std::uint64_t>& effects)
{
    const auto guard = std::lock_guard(lock);
    for (const auto& item : playing)
        if ((item.layers & layer) != 0) effects.push_back(item.effect);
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
    if (view.is_empty() || view == "Game") return fallback;
    if (auto* own = placeCamera(view, context)) return own; // #125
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
    else if (!entry.reported && time > entry.drawnFrame + LIBERA_RENDER_VIEW_UNSEEN_MS)
    {
        entry.reported = true;
        godot::UtilityFunctions::push_warning("LiberaFX: Render View '", view, "' has no camera: add a Camera3D to group '",
            groupName(view), "' or map one with set_camera_view.");
    }
    return found ? found : fallback;
}

void reachCameras(std::uint32_t layers, const godot::Node* context)
{
    for (auto slot = 0; slot < kLbViewLayerCount; ++slot)
    {
        if ((layers & bitOf(slot)) == 0) continue;
        auto view = godot::String{};
        {
            const auto guard = std::lock_guard(lock);
            view = godot::String::utf8(views[static_cast<std::size_t>(slot)].name.c_str());
        }
        cameraFor(view, context, nullptr);
    }
}

auto layersOf(std::uint64_t camera) -> std::uint32_t
{
    if (camera == 0) return ~0u;
    const auto guard = std::lock_guard(givenLock);
    for (const auto& item : given)
        if (item.camera == camera) return item.layers;
    return 0;
}

auto camerasOf(std::uint32_t layer) -> std::vector<std::uint64_t>
{
    auto cameras = std::vector<std::uint64_t>{};
    const auto guard = std::lock_guard(givenLock);
    for (const auto& item : given)
        if ((item.layers & layer) != 0) cameras.push_back(item.camera);
    return cameras;
}

auto viewPosition(const godot::String& view, const godot::Node* context, const godot::Vector3& fallback) -> godot::Vector3
{
    auto* camera = cameraFor(view, context, nullptr);
    return camera && camera->is_inside_tree() ? camera->get_global_transform().origin : fallback;
}

} // namespace liberafx::godot_adapter::render_views
