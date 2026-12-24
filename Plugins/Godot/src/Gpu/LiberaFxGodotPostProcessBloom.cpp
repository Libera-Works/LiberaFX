#include "LiberaFxGodotPostProcessBloom.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace liberafx::godot_adapter::bloom {
using namespace godot;

namespace {

struct Copy final {
    Ref<Environment> environment;
    bool used = false;
};

struct State final {
    std::map<std::uint64_t, Copy> cameras; // by the camera's ObjectID
    std::vector<StringName> properties; // what an Environment keeps
};

State& state()
{
    static State value;
    return value;
}

// What the camera draws with, as Godot chooses it; null: no Environment at all.
auto environmentOf(const Camera3D& camera) -> Ref<Environment>
{
    if (const auto own = camera.get_environment(); own.is_valid()) return own;
    const auto* viewport = camera.get_viewport();
    const auto world = viewport ? viewport->find_world_3d() : Ref<World3D>{};
    if (world.is_null()) return {};
    const auto shared = world->get_environment();
    return shared.is_valid() ? shared : world->get_fallback_environment();
}

void collectProperties(Environment& environment, std::vector<StringName>& names)
{
    const auto list = environment.get_property_list();
    for (auto index = std::int64_t{}; index < list.size(); ++index)
    {
        const auto property = Dictionary(list[index]);
        const auto name = String(property["name"]);
        if ((std::int64_t(property["usage"]) & PROPERTY_USAGE_STORAGE) != 0 && !name.begins_with("resource_") && name != "script")
            names.push_back(name);
    }
}

// The game may change its Environment while the effect plays, so the copy follows it; only what differs is set.
void follow(const Environment& source, Environment& copy, const std::vector<StringName>& names, float delta)
{
    const auto enabled = StringName("glow_enabled"), intensity = StringName("glow_intensity");
    const auto wanted = std::max(0.0f, (source.is_glow_enabled() ? source.get_glow_intensity() : 0.0f) + delta);
    for (const auto& name : names)
    {
        if (name == enabled || name == intensity) continue;
        const auto value = source.get(name);
        if (copy.get(name) != value) copy.set(name, value);
    }
    if (copy.is_glow_enabled() != (wanted > 0)) copy.set_glow_enabled(wanted > 0);
    if (copy.get_glow_intensity() != wanted) copy.set_glow_intensity(wanted);
}

void restore(std::uint64_t id)
{
    auto* server = RenderingServer::get_singleton();
    const auto* camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(ObjectID(id)));
    if (!server || !camera) return;
    const auto own = camera->get_environment();
    server->camera_set_environment(camera->get_camera_rid(), own.is_valid() ? own->get_rid() : RID{});
}

} // namespace

void apply(Camera3D& camera, float delta)
{
    auto* server = RenderingServer::get_singleton();
    if (!server || !std::isfinite(delta) || delta == 0) return;
    auto& value = state();
    auto& copy = value.cameras[camera.get_instance_id()];
    if (copy.environment.is_null())
    {
        copy.environment.instantiate();
        if (value.properties.empty()) collectProperties(**copy.environment, value.properties);
    }
    if (const auto source = environmentOf(camera); source.is_valid()) follow(**source, **copy.environment, value.properties, delta);
    else
    {
        // No Environment: as a camera without one draws, and only the glow.
        copy.environment->set_ambient_source(Environment::AMBIENT_SOURCE_DISABLED);
        copy.environment->set_reflection_source(Environment::REFLECTION_SOURCE_DISABLED);
        copy.environment->set_glow_enabled(delta > 0);
        copy.environment->set_glow_intensity(std::max(0.0f, delta));
    }
    copy.used = true;
    // Every frame: a game that gives the camera another Environment would take the copy away.
    server->camera_set_environment(camera.get_camera_rid(), copy.environment->get_rid());
}

void endFrame()
{
    auto& cameras = state().cameras;
    for (auto camera = cameras.begin(); camera != cameras.end();)
    {
        if (camera->second.used)
        {
            camera->second.used = false;
            ++camera;
            continue;
        }
        restore(camera->first);
        camera = cameras.erase(camera);
    }
}

auto active() -> bool { return !state().cameras.empty(); }

void shutdown()
{
    for (const auto& [id, copy] : state().cameras) restore(id);
    state().cameras.clear();
    state().properties.clear();
}

}
