#include "../Host/LiberaFxGodotEditor.h"
#include "LiberaFxGodotSceneLight.h"
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/light3d.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <vector>

namespace liberafx::godot_adapter::fluid3d {
namespace {
using namespace godot;
using liberafx::gpu::Fluid3DSceneLight;

struct WorldLight final {
    std::uint64_t world = 0, frame = 0;
    Fluid3DSceneLight value{};
};

struct Lights final {
    // The directional lights of the trees: searched once per tree, then kept by the tree's node_added.
    std::vector<ObjectID> trees, nodes;
    std::vector<WorldLight> worlds;
    bool reportedUnits = false, reportedSky = false;
};

auto lights() -> Lights&
{
    static Lights value;
    return value;
}

void remember(Node* node)
{
    if (!node || !node->is_class("DirectionalLight3D")) return;
    const auto id = ObjectID(node->get_instance_id());
    auto& nodes = lights().nodes;
    if (std::find(nodes.begin(), nodes.end(), id) == nodes.end()) nodes.push_back(id);
}

void follow(SceneTree& tree)
{
    auto& value = lights();
    const auto id = ObjectID(tree.get_instance_id());
    if (std::find(value.trees.begin(), value.trees.end(), id) != value.trees.end()) return;
    value.trees.push_back(id);
    tree.connect("node_added", callable_mp_static(&remember));
    const auto found = tree.get_root()->find_children("*", "DirectionalLight3D", true, false);
    for (auto index = std::int64_t{}; index < found.size(); ++index) remember(Object::cast_to<Node>(found[index]));
}

auto linear(const Color& color, double scale, float* out) -> void
{
    const auto c = color.srgb_to_linear();
    out[0] = float(c.r * scale);
    out[1] = float(c.g * scale);
    out[2] = float(c.b * scale);
}

auto brightness(const float* c) -> float { return std::max({c[0], c[1], c[2]}); }

// Godot's directional light: a white matte surface that faces it shows colour x energy (without physical light units).
auto shines(const Light3D& light, float* out) -> bool
{
    if (!light.is_inside_tree() || !light.is_visible_in_tree() || light.is_negative()) return false;
    if (light.is_editor_only() && !inEditor()) return false;
    if (int(light.get("sky_mode")) == 2) return false; // SKY_MODE_SKY_ONLY
    linear(light.get_color(), light.get_param(Light3D::PARAM_ENERGY), out);
    return brightness(out) > 0;
}

auto use(const Light3D& light, Fluid3DSceneLight& out) -> bool
{
    float colour[3];
    if (!shines(light, colour)) return false;
    // A Godot light shines along its -Z, so +Z points towards it.
    const auto towards = light.get_global_transform().basis.get_column(2);
    for (auto k = 0; k < 3; ++k)
    {
        out.towards[k] = float(towards[k]);
        out.sun[k] = colour[k];
    }
    return true;
}

// False: the ambient light comes from a sky, which is not readable here.
auto ambient(const Ref<Environment>& environment, float* out) -> bool
{
    const auto clear = [&](double scale) {
        linear(ProjectSettings::get_singleton()->get_setting("rendering/environment/defaults/default_clear_color"), scale, out);
        return true;
    };
    if (environment.is_null()) return clear(1);
    const auto energy = double(environment->get_ambient_light_energy());
    auto source = environment->get_ambient_source();
    if (source == Environment::AMBIENT_SOURCE_DISABLED)
    {
        out[0] = out[1] = out[2] = 0;
        return true;
    }
    if (source == Environment::AMBIENT_SOURCE_COLOR)
    {
        linear(environment->get_ambient_light_color(), energy, out);
        return true;
    }
    if (source == Environment::AMBIENT_SOURCE_SKY) return false;
    const auto background = environment->get_background();
    const auto multiplier = double(environment->get_bg_energy_multiplier());
    if (background == Environment::BG_CLEAR_COLOR) return clear(multiplier);
    if (background != Environment::BG_COLOR) return false;
    linear(environment->get_bg_color(), multiplier, out);
    return true;
}

auto find(Viewport& viewport, const Ref<World3D>& world) -> Fluid3DSceneLight
{
    auto& value = lights();
    auto result = Fluid3DSceneLight{};
    if (bool(ProjectSettings::get_singleton()->get_setting("rendering/lights_and_shadows/use_physical_light_units")))
    {
        if (!value.reportedUnits)
            UtilityFunctions::print("LIBERA FX: with physical light units a Fluid 3D is lit by its own light; the scene's light cannot be read.");
        value.reportedUnits = true;
        return result;
    }
    result.known = liberafx::gpu::kLbFluid3DSunKnown;
    auto strongest = 0.0f;
    for (auto node = value.nodes.begin(); node != value.nodes.end();)
    {
        auto* light = Object::cast_to<Light3D>(ObjectDB::get_instance(*node));
        if (!light)
        {
            node = value.nodes.erase(node);
            continue;
        }
        ++node;
        auto candidate = result;
        if (!light->is_inside_tree() || light->get_world_3d() != world || !use(*light, candidate) || brightness(candidate.sun) <= strongest) continue;
        strongest = brightness(candidate.sun);
        result = candidate;
    }
    auto* camera = viewport.get_camera_3d();
    auto environment = camera ? camera->get_environment() : Ref<Environment>{};
    if (environment.is_null()) environment = world->get_environment();
    if (environment.is_null()) environment = world->get_fallback_environment();
    if (ambient(environment, result.ambient)) result.known |= liberafx::gpu::kLbFluid3DAmbientKnown;
    else if (!value.reportedSky)
    {
        value.reportedSky = true;
        UtilityFunctions::print("LIBERA FX: the ambient light of a sky cannot be read; a lit Fluid 3D uses its own \"light from all around\".");
    }
    return result;
}
} // namespace

auto sceneLight(Node& owner, Viewport& viewport) -> Fluid3DSceneLight
{
    const auto world = viewport.find_world_3d();
    if (world.is_null() || !owner.is_inside_tree()) return {};
    follow(*owner.get_tree());
    auto& worlds = lights().worlds;
    const auto id = std::uint64_t(world->get_instance_id());
    const auto frame = Engine::get_singleton()->get_process_frames() + 1;
    auto known = std::find_if(worlds.begin(), worlds.end(), [&](const auto& item) { return item.world == id; });
    if (known == worlds.end())
    {
        // Worlds that were not asked for in the last frame are gone or no longer lit.
        worlds.erase(std::remove_if(worlds.begin(), worlds.end(), [&](const auto& item) { return item.frame + 1 < frame; }), worlds.end());
        worlds.push_back({id, 0, {}});
        known = std::prev(worlds.end());
    }
    if (known->frame != frame)
    {
        known->value = find(viewport, world);
        known->frame = frame;
    }
    auto result = known->value;
    if (!(result.known & liberafx::gpu::kLbFluid3DSunKnown)) return result;
    const auto path = NodePath(owner.get("fluid_light"));
    if (path.is_empty()) return result;
    auto* chosen = Object::cast_to<Light3D>(owner.get_node_or_null(path));
    if (!chosen || !chosen->is_class("DirectionalLight3D")) return result;
    // The author chose this light: switched off it gives none.
    if (!use(*chosen, result)) result.sun[0] = result.sun[1] = result.sun[2] = 0;
    return result;
}

void releaseSceneLights()
{
    auto& value = lights();
    for (const auto& id : value.trees)
        if (auto* tree = Object::cast_to<SceneTree>(ObjectDB::get_instance(id)))
            if (tree->is_connected("node_added", callable_mp_static(&remember))) tree->disconnect("node_added", callable_mp_static(&remember));
    value = Lights{};
}

} // namespace liberafx::godot_adapter::fluid3d
