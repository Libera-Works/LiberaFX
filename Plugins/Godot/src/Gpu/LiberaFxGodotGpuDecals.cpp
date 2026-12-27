// #175 GPU Decal Renderer in Godot. See LiberaFxGodotGpuDecals.h.
#include "LiberaFxGodotGpuDecals.h"
#include "LiberaFxGodotGpuDetail.h"
#include "../Renderer/LiberaFxGodotLodViews.h"
#include "../Renderer/Decal/LiberaFxGodotDecalBox.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/world3d.hpp>

#include <algorithm>
#include <cmath>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;


void attachGpuDecals(Emitter& emitter)
{
    auto& resources = emitter.particleResources();
    if (!resources.decals) resources.decals = std::make_shared<GpuDecalState>();
    auto& state = *resources.decals;
    if (auto* material = Object::cast_to<BaseMaterial3D>(emitter.spriteMaterial.engine.ptr()))
    {
        state.albedo = material->get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
        state.normal = material->get_texture(BaseMaterial3D::TEXTURE_NORMAL);
        state.emission = material->get_texture(BaseMaterial3D::TEXTURE_EMISSION);
        state.tint = material->get_albedo();
    }
    if (state.albedo.is_null()) state.albedo = decal_box::filledTexture();
    // Max angle as Godot's normal fade (the CPU rule): beyond 90 degrees Godot projects on every surface.
    state.normalFade = emitter.decalMaxAngle < 90
        ? static_cast<float>(std::clamp(std::cos(emitter.decalMaxAngle * 3.14159265358979323846 / 180), 0.0, 0.999)) : 0.0f;
}

namespace gpu_decals_detail {

// The LOD view layers of one decal (#146/#185; Godot culls decals by the camera's cull mask, so they are updated every
// frame because the cameras move).
void applyLayers(const RID& instance, Emitter& emitter, const GpuDecalState& state)
{
    if (emitter.sort.levels.table)
        draw_order::applyInstance(instance, emitter.sort, emitter.lodUnitsPerMetre, &emitter.sortAnchor, emitter.lodTier, state.lodKey);
}

void placeRows(Emitter& emitter, Node3D& root, GpuDecalState& state)
{
    for (auto index = std::uint32_t{}; index < state.active && index < state.instances.size(); ++index)
        applyLayers(state.instances[index], emitter, state);
    auto rows = std::vector<float>{};
    if (!takeRows(state, rows)) return;
    const auto stride = static_cast<std::size_t>(emitter.renderStride);
    const auto& slots = emitter.modelSlots; // position, xAxis, yAxis, zAxis, size, color (the model renderer's order)
    // Effect world to the GPU root's space: the coordinate basis, then the instance origin (#144 stage 5).
    const auto& e = emitter.effectToHost;
    const auto toHost = Transform3D(Basis(Vector3(e[0], e[4], e[8]), Vector3(e[1], e[5], e[9]), Vector3(e[2], e[6], e[10])),
        Vector3(static_cast<real_t>(e[3] + emitter.originHost[0]), static_cast<real_t>(e[7] + emitter.originHost[1]),
            static_cast<real_t>(e[11] + emitter.originHost[2])));
    auto* server = RenderingServer::get_singleton();
    if (!server) return;
    const auto world = root.get_world_3d();
    const auto scenario = world.is_valid() ? world->get_scenario() : RID{};
    const auto rootTransform = root.get_global_transform();
    auto shown = std::uint32_t{};
    for (auto row = std::size_t{}; stride > 0 && row + stride <= rows.size(); row += stride)
    {
        const auto* values = rows.data() + row;
        const auto read = [&](std::size_t slot) { return Vector3(values[slots[slot]], values[slots[slot] + 1], values[slots[slot] + 2]); };
        const auto size = read(4);
        const auto basis = toHost.basis * Basis(read(1) * size.x, read(2) * size.y, read(3) * size.z); // columns: the box axes
        const auto center = toHost.xform(read(0));
        const auto determinant = basis.determinant();
        if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12 || !center.is_finite()) continue; // a dead slot's zero row
        if (shown >= state.decals.size())
        {
            const auto decal = server->decal_create();
            const auto instance = server->instance_create();
            if (!decal.is_valid() || !instance.is_valid()) break;
            server->decal_set_texture(decal, RenderingServer::DECAL_TEXTURE_ALBEDO, state.albedo->get_rid());
            if (state.normal.is_valid()) server->decal_set_texture(decal, RenderingServer::DECAL_TEXTURE_NORMAL, state.normal->get_rid());
            if (state.emission.is_valid())
                server->decal_set_texture(decal, RenderingServer::DECAL_TEXTURE_EMISSION, state.emission->get_rid());
            server->decal_set_normal_fade(decal, state.normalFade);
            server->decal_set_fade(decal, 0, 0); // no fade towards the box's top and bottom
            server->instance_set_base(instance, decal);
            state.decals.push_back(decal);
            state.instances.push_back(instance);
            state.placed.emplace_back();
            state.sizes.emplace_back();
        }
        const auto placed = rootTransform * Transform3D(basis, center);
        decal_box::setColor(*server, state.decals[shown],
            Color(values[slots[5]], values[slots[5] + 1], values[slots[5] + 2], values[slots[5] + 3]), state.tint);
        server->instance_set_scenario(state.instances[shown], scenario);
        decal_box::place(*server, state.decals[shown], state.instances[shown], state.sizes[shown], placed);
        applyLayers(state.instances[shown], emitter, state);
        server->instance_set_visible(state.instances[shown], root.is_visible_in_tree());
        state.placed[shown] = placed;
        ++shown;
    }
    for (auto index = shown; index < state.instances.size(); ++index) server->instance_set_visible(state.instances[index], false);
    state.active = shown;
}

} // namespace gpu_decals_detail

void placeGpuDecals(Emitter& emitter, Node3D& root)
{
    const auto& shared = emitter.particleResources().decals;
    if (!shared) return;
    if (shared->lodKey == 0) shared->lodKey = lod_views::nextDrawKey();
    gpu_decals_detail::placeRows(emitter, root, *shared);
    if (shared->active > 0)
        lod_views::warnDecalCameras(root, emitter.viewDependent, shared->lodKey, emitter.sort.viewLayer); // #285
}

void releaseGpuDecals(GpuDecalState* state)
{
    if (!state) return;
    if (auto* server = RenderingServer::get_singleton())
    {
        for (const auto& instance : state->instances) server->free_rid(instance);
        for (const auto& decal : state->decals) server->free_rid(decal);
    }
    state->instances.clear();
    state->decals.clear();
    state->placed.clear();
    state->sizes.clear();
    state->active = 0;
}

} // namespace liberafx::godot_adapter::gpu_detail
