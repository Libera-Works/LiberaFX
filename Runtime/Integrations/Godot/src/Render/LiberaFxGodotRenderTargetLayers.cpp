// Render target layer views in Godot (#132): the layer handles and the per-camera layer viewports. See
// LiberaFxGodotRenderTargetLayers.h.
#include "LiberaFxGodotRenderTargetLayers.h"
#include "LiberaFxGodotRenderTargetLayerPass.h"
#include "LiberaFxGodotRenderTargetSlots.h"
#include "LiberaFxGodotPostProcess.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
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

struct Manager final {
    std::map<std::uint64_t, std::pair<ObjectID, std::string>> handles; // layer key -> node, slot
    std::vector<View> views;
    bool connected = false;
};

auto manager() -> Manager&
{
    static Manager value;
    return value;
}

void release(View& view)
{
    if (auto* server = RenderingServer::get_singleton())
        for (auto* rid : {&view.viewport, &view.layerCamera, &view.environment})
            if (rid->is_valid()) server->free_rid(*rid);
    view.viewport = view.layerCamera = view.environment = RID{};
    view.compositor.unref();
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
    server.viewport_set_use_taa(view.viewport, false);
    server.viewport_set_positional_shadow_atlas_size(view.viewport, 0);
    server.viewport_attach_camera(view.viewport, view.layerCamera);
    server.viewport_set_update_mode(view.viewport, RenderingServer::VIEWPORT_UPDATE_ALWAYS);
    return view;
}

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
    if (const auto world = parent.find_world_3d(); world.is_valid()) server.viewport_set_scenario(view.viewport, world->get_scenario());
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
                [&](const auto& view) { return view.camera == id && view.slot == handle.second; });
            if (found == value.views.end())
            {
                const auto exiting = callable_mp_static(&releaseCamera).bind(id);
                if (!camera->is_connected("tree_exiting", exiting)) camera->connect("tree_exiting", exiting);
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
    for (auto& view : value.views) release(view);
    value.views.clear();
}

} // namespace liberafx::godot_adapter::render_targets
