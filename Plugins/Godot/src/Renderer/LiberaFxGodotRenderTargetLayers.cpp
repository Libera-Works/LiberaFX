// Render target layer views in Godot (#132): the layer handles and the per-camera layer viewports. See
// LiberaFxGodotRenderTargetLayers.h.
#include "LiberaFxGodotRenderTargetLayers.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotRenderTargetLayerPass.h"
#include "LiberaFxGodotRenderTargetSlots.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotScreenValues.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/light3d.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <algorithm>
#include <map>
#include <memory>
#include <vector>

namespace liberafx::godot_adapter::render_targets {

namespace {
using namespace godot;

constexpr auto firstLayerBit = 20;

struct View final {
    std::uint64_t camera = 0; // the main Camera3D
    std::string slot;
    RID viewport, layerCamera, environment;
    Ref<Compositor> compositor;
    bool used = false, active = false;
};

// A scene light copied onto a slot's layer (mirrorLights): its own light base (Godot lights one instance per base) and
// instance.
struct MirroredLight final {
    ObjectID node;
    RID base, instance;
};

// The scene's lights mirrored onto one slot's layer in one scenario. One set per scenario and slot, whatever the number
// of cameras, so no light is counted twice.
struct LightMirror final {
    std::uint64_t scenario = 0;
    std::string slot;
    std::vector<MirroredLight> lights;
    std::uint64_t generation = ~std::uint64_t{};
    std::uint64_t frame = 0; // the sync that last updated it
};

struct Manager final {
    std::map<std::uint64_t, std::pair<ObjectID, std::string>> handles; // layer key -> node, slot
    std::vector<View> views;
    std::vector<LightMirror> mirrors;
    std::uint64_t frame = 0; // sync count
    bool connected = false;
    // Bumped when a scene tree changes (lights added, removed or moved): the views look for lights again.
    std::uint64_t lightGeneration = 0;
    std::vector<ObjectID> trees; // scene trees whose tree_changed bumps it
};

auto manager() -> Manager&
{
    static Manager value;
    return value;
}

void releaseLights(LightMirror& mirror)
{
    if (auto* server = RenderingServer::get_singleton())
        for (const auto& light : mirror.lights)
            for (const auto& rid : {light.instance, light.base})
                if (rid.is_valid()) server->free_rid(rid);
    mirror.lights.clear();
}

void release(View& view)
{
    if (auto* server = RenderingServer::get_singleton())
        for (auto* rid : {&view.viewport, &view.layerCamera, &view.environment})
            if (rid->is_valid()) server->free_rid(*rid);
    view.viewport = view.layerCamera = view.environment = RID{};
    view.compositor.unref();
}

void lightsChanged()
{
    ++manager().lightGeneration;
}

auto effect(std::int32_t callback, std::uint64_t camera, const std::string& slot, bool capture) -> Ref<LiberaRenderTargetLayerEffect>
{
    auto value = Ref<LiberaRenderTargetLayerEffect>{};
    value.instantiate();
    value->configure(callback, camera, slot, capture);
    return value;
}

auto create(RenderingServer& server, Viewport& parent, std::uint64_t camera, const std::string& slot) -> View
{
    auto view = View{};
    view.camera = camera;
    view.slot = slot;
    auto definition = SlotDefinition{};
    slotDefinition(slot, definition);
    // The slot's depth test: the main view's depth goes into the layer before its opaque and its transparent pass.
    auto effects = TypedArray<CompositorEffect>{};
    if (definition.depthTest)
    {
        effects.append(effect(CompositorEffect::EFFECT_CALLBACK_TYPE_PRE_OPAQUE, camera, slot, false));
        effects.append(effect(CompositorEffect::EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT, camera, slot, false));
    }
    effects.append(effect(CompositorEffect::EFFECT_CALLBACK_TYPE_POST_TRANSPARENT, camera, slot, true));
    view.compositor.instantiate();
    view.compositor->set_compositor_effects(effects);
    // A black, transparent background and no ambient light: untouched texels stay zero.
    view.environment = server.environment_create();
    server.environment_set_background(view.environment, RenderingServer::ENV_BG_COLOR);
    server.environment_set_bg_color(view.environment, Color(0, 0, 0, 0));
    server.environment_set_ambient_light(view.environment, Color(0, 0, 0), RenderingServer::ENV_AMBIENT_SOURCE_DISABLED, 0.0f, 0.0f,
        RenderingServer::ENV_REFLECTION_SOURCE_DISABLED);
    view.layerCamera = server.camera_create();
    server.camera_set_cull_mask(view.layerCamera, layerMask(slot));
    server.camera_set_environment(view.layerCamera, view.environment);
    server.camera_set_compositor(view.layerCamera, view.compositor->get_rid());
    view.viewport = server.viewport_create();
    // A child of the main viewport renders before it, so the main view composites this frame's layer.
    server.viewport_set_parent_viewport(view.viewport, parent.get_viewport_rid());
    server.viewport_set_transparent_background(view.viewport, true);
    server.viewport_set_disable_2d(view.viewport, true);
    server.viewport_set_msaa_3d(view.viewport, RenderingServer::VIEWPORT_MSAA_DISABLED);
    server.viewport_set_positional_shadow_atlas_size(view.viewport, 0);
    server.viewport_attach_camera(view.viewport, view.layerCamera);
    server.viewport_set_update_mode(view.viewport, RenderingServer::VIEWPORT_UPDATE_ALWAYS);
    return view;
}

void mirrorLights(RenderingServer& server, const std::string& slot, Viewport& parent, Camera3D& camera, const RID& scenario);

// The layer camera follows the main camera; the layer viewport its viewport's size, 3D scale and world.
void follow(RenderingServer& server, View& view, Viewport& parent, Camera3D& camera)
{
    switch (camera.get_projection())
    {
    case Camera3D::PROJECTION_ORTHOGONAL:
        server.camera_set_orthogonal(view.layerCamera, camera.get_size(), camera.get_near(), camera.get_far());
        break;
    case Camera3D::PROJECTION_FRUSTUM:
        server.camera_set_frustum(view.layerCamera, camera.get_size(), camera.get_frustum_offset(), camera.get_near(), camera.get_far());
        break;
    default:
        server.camera_set_perspective(view.layerCamera, camera.get_fov(), camera.get_near(), camera.get_far());
        break;
    }
    server.camera_set_use_vertical_aspect(view.layerCamera, camera.get_keep_aspect_mode() == Camera3D::KEEP_WIDTH);
    server.camera_set_transform(view.layerCamera, camera.get_camera_transform());
    const auto size = parent.get_visible_rect().size;
    server.viewport_set_size(view.viewport, std::max(int(size.x), 1), std::max(int(size.y), 1));
    server.viewport_set_scaling_3d_scale(view.viewport, parent.get_scaling_3d_scale());
    if (const auto world = parent.find_world_3d(); world.is_valid())
    {
        server.viewport_set_scenario(view.viewport, world->get_scenario());
        mirrorLights(server, view.slot, parent, camera, world->get_scenario());
    }
}

// The layer camera sees only the slot's layer, so on its own it would also cull every light of the scene (a light is
// drawn for the cameras whose cull mask holds one of its layers) and lit materials would come out black. Each light
// of the camera's world that the main camera sees is mirrored onto the slot's layer, so the layer view is lit as the
// main view is (ambient stays off). Godot lights only one instance per light base, so a mirror is a light of its own
// whose settings are copied every frame (copyLight). Main cameras with Godot's default cull mask (layers 1-20) never
// see the mirrors. The lights are looked up again when a scene tree changes.
void copyLight(RenderingServer& server, const Light3D& light, const RID& base)
{
    auto color = light.get_color();
    // Light3D::set_color: with physical light units the colour carries the light's temperature.
    if (ProjectSettings::get_singleton()->get_setting("rendering/lights_and_shadows/use_physical_light_units"))
        color = (color.srgb_to_linear() * light.get_correlated_color().srgb_to_linear()).linear_to_srgb();
    server.light_set_color(base, color);
    for (auto param = 0; param < Light3D::PARAM_MAX; ++param) // Light3D::Param is RenderingServer::LightParam
        server.light_set_param(base, RenderingServer::LightParam(param), light.get_param(Light3D::Param(param)));
    server.light_set_shadow(base, light.has_shadow());
    server.light_set_negative(base, light.is_negative());
    server.light_set_cull_mask(base, light.get_cull_mask());
    server.light_set_shadow_caster_mask(base, light.get_shadow_caster_mask());
    server.light_set_reverse_cull_face_mode(base, light.get_shadow_reverse_cull_face());
    server.light_set_distance_fade(base, light.is_distance_fade_enabled(), light.get_distance_fade_begin(),
        light.get_distance_fade_shadow(), light.get_distance_fade_length());
    const auto projector = light.get_projector();
    server.light_set_projector(base, projector.is_valid() ? projector->get_rid() : RID{});
    if (light.is_class("DirectionalLight3D"))
    {
        server.light_directional_set_shadow_mode(base,
            RenderingServer::LightDirectionalShadowMode(int(light.get("directional_shadow_mode"))));
        server.light_directional_set_blend_splits(base, bool(light.get("directional_shadow_blend_splits")));
        server.light_directional_set_sky_mode(base, RenderingServer::LightDirectionalSkyMode(int(light.get("sky_mode"))));
    }
    else if (light.is_class("OmniLight3D"))
    {
        server.light_omni_set_shadow_mode(base, RenderingServer::LightOmniShadowMode(int(light.get("omni_shadow_mode"))));
    }
}

void mirrorLights(RenderingServer& server, const std::string& slot, Viewport& parent, Camera3D& camera, const RID& scenario)
{
    auto& value = manager();
    auto mirror = std::find_if(value.mirrors.begin(), value.mirrors.end(),
        [&](const auto& entry) { return entry.scenario == std::uint64_t(scenario.get_id()) && entry.slot == slot; });
    if (mirror == value.mirrors.end())
    {
        value.mirrors.push_back(LightMirror{std::uint64_t(scenario.get_id()), slot});
        mirror = std::prev(value.mirrors.end());
    }
    // Another camera of this world already did this frame (its cull mask decides which lights show).
    if (mirror->frame == value.frame) return;
    mirror->frame = value.frame;
    if (auto* tree = parent.get_tree())
    {
        const auto id = tree->get_instance_id();
        if (std::find(value.trees.begin(), value.trees.end(), ObjectID(id)) == value.trees.end())
        {
            tree->connect("tree_changed", callable_mp_static(&lightsChanged));
            value.trees.push_back(ObjectID(id));
            ++value.lightGeneration;
        }
    }
    const auto mask = layerMask(slot);
    if (mirror->generation != value.lightGeneration)
    {
        auto found = std::vector<MirroredLight>{};
        const auto world = parent.find_world_3d();
        const auto nodes = parent.find_children("*", "Light3D", true, false);
        for (auto index = std::int64_t{}; index < nodes.size(); ++index)
        {
            auto* light = Object::cast_to<Light3D>(nodes[index]);
            if (!light || light->get_world_3d() != world) continue;
            const auto id = ObjectID(light->get_instance_id());
            auto kept = std::find_if(mirror->lights.begin(), mirror->lights.end(), [&](const auto& entry) { return entry.node == id; });
            if (kept != mirror->lights.end())
            {
                found.push_back(*kept);
                *kept = MirroredLight{};
                continue;
            }
            auto base = RID{};
            if (light->is_class("DirectionalLight3D")) base = server.directional_light_create();
            else if (light->is_class("OmniLight3D")) base = server.omni_light_create();
            else if (light->is_class("SpotLight3D")) base = server.spot_light_create();
            if (!base.is_valid()) continue; // a light type the layer view does not mirror
            const auto instance = server.instance_create2(base, scenario);
            server.instance_set_layer_mask(instance, mask);
            found.push_back({id, base, instance});
        }
        releaseLights(*mirror);
        mirror->lights = std::move(found);
        mirror->generation = value.lightGeneration;
    }
    for (const auto& light : mirror->lights)
    {
        auto* node = Object::cast_to<Light3D>(ObjectDB::get_instance(light.node));
        const auto shown = node && node->is_inside_tree() && node->is_visible_in_tree() &&
            (node->get_layer_mask() & camera.get_cull_mask()) != 0;
        server.instance_set_visible(light.instance, shown);
        if (!shown) continue;
        server.instance_set_transform(light.instance, node->get_global_transform());
        copyLight(server, *node, light.base);
    }
}

// A main camera leaves the tree: its layer views go while its world (the views' scenario) still exists.
void releaseCamera(std::uint64_t camera)
{
    auto& views = manager().views;
    for (auto view = views.begin(); view != views.end();)
    {
        if (view->camera != camera)
        {
            ++view;
            continue;
        }
        release(*view);
        view = views.erase(view);
    }
}

// frame_pre_draw (main thread): which layer renderers draw, and a layer view per camera and slot that shows them.
void sync()
{
    auto* server = RenderingServer::get_singleton();
    if (!server) return;
    auto& value = manager();
    ++value.frame;
    for (auto& view : value.views) view.used = false;
    for (const auto& [key, handle] : value.handles)
    {
        auto active = false;
        auto scenario = std::uint64_t{};
        auto* node = Object::cast_to<Node>(ObjectDB::get_instance(handle.first));
        auto* spatial = Object::cast_to<Node3D>(node);
        auto* viewport = node && node->is_inside_tree() ? node->get_viewport() : nullptr;
        auto* camera = viewport ? viewport->get_camera_3d() : nullptr;
        if (camera && camera->is_inside_tree() && (!spatial || spatial->is_visible_in_tree()))
        {
            active = true;
            ensurePostProcessEffect(camera); // the main view's slot pass composites the layer
            if (const auto world = viewport->find_world_3d(); world.is_valid()) scenario = world->get_scenario().get_id();
            const auto id = std::uint64_t(camera->get_instance_id());
            auto found = std::find_if(value.views.begin(), value.views.end(),
                [id, slot = handle.second](const auto& view) { return view.camera == id && view.slot == slot; });
            if (found == value.views.end())
            {
                const auto exiting = callable_mp_static(&releaseCamera).bind(id);
                if (!camera->is_connected("tree_exiting", exiting)) camera->connect("tree_exiting", exiting);
                if (handle.second == "Distortion" && !render_views::warnInPlace(viewport, *node, "a Distortion draw") && // #125
                    !screen_values::controllerOf(*node)) screen_values::reportMissing(*node);
                value.views.push_back(create(*server, *viewport, id, handle.second));
                found = std::prev(value.views.end());
            }
            if (!found->used) follow(*server, *found, *viewport, *camera);
            found->used = true;
        }
        setLayerState(key, active, scenario);
    }
    for (auto view = value.views.begin(); view != value.views.end();)
    {
        // Views of freed cameras go; unused views stop rendering until a renderer shows up again.
        if (!ObjectDB::get_instance(ObjectID(view->camera)))
        {
            release(*view);
            view = value.views.erase(view);
            continue;
        }
        if (view->active != view->used) server->viewport_set_active(view->viewport, view->used);
        view->active = view->used;
        ++view;
    }
    // Mirrored lights of worlds and slots no layer view showed this frame go.
    for (auto mirror = value.mirrors.begin(); mirror != value.mirrors.end();)
    {
        if (mirror->frame == value.frame)
        {
            ++mirror;
            continue;
        }
        releaseLights(*mirror);
        mirror = value.mirrors.erase(mirror);
    }
}

void connect()
{
    auto& value = manager();
    auto* server = RenderingServer::get_singleton();
    if (value.connected || !server) return;
    server->connect("frame_pre_draw", callable_mp_static(&sync));
    value.connected = true;
}

} // namespace

auto layerMask(const std::string& slot) -> std::uint32_t
{
    const auto index = slotIndex(slot);
    return index < 0 ? 0u : 1u << (firstLayerBit + index);
}

LayerHandle::LayerHandle(const Target& target, const Node& node)
    : key_(addLayer(target.slot, target.blend, target.order)), mask_(layerMask(target.slot))
{
    manager().handles[key_] = std::make_pair(ObjectID(node.get_instance_id()), target.slot);
    connect();
}

LayerHandle::~LayerHandle()
{
    manager().handles.erase(key_);
    removeLayer(key_);
}

void LayerHandle::apply(const RID& instance) const
{
    if (auto* server = RenderingServer::get_singleton(); server && instance.is_valid()) server->instance_set_layer_mask(instance, mask_);
}

void shutdownLayers()
{
    auto& value = manager();
    if (auto* server = RenderingServer::get_singleton(); server && value.connected)
        server->disconnect("frame_pre_draw", callable_mp_static(&sync));
    value.connected = false;
    for (const auto& id : value.trees)
        if (auto* tree = Object::cast_to<SceneTree>(ObjectDB::get_instance(id)))
            if (tree->is_connected("tree_changed", callable_mp_static(&lightsChanged)))
                tree->disconnect("tree_changed", callable_mp_static(&lightsChanged));
    value.trees.clear();
    for (auto& view : value.views) release(view);
    value.views.clear();
    for (auto& mirror : value.mirrors) releaseLights(mirror);
    value.mirrors.clear();
}

} // namespace liberafx::godot_adapter::render_targets
