// #135 visibility skip of GPU emitters (docs/design/sort-order.md §4). Each emitter's node carries the box Godot
// culls with (its Fixed package box; gpuDrawBounds and ignore-culling without one, which is always in view). On the
// main thread, before present, the box is tested against the current camera's frustum; an emitter the Core tracker
// skips keeps its simulation and particle publication, and present skips its Render Graph and instance writes.
#include "../Renderer/LiberaFxGodotLodFadeMaterial.h"
#include "LiberaFxGodotGpuImpl.h"
#include "../Renderer/LiberaFxGodotLodViews.h"

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/core/object.hpp>

#include <algorithm>

namespace liberafx::godot_adapter {

void PackageGpuRenderer::Impl::decideVisibility(godot::Node3D* root, bool budgetHidden)
{
    if (root) visibility.beginFrame(*root, ++visibilitySteps, skipUnseen); // asked after a step only
    lightRoot = root ? static_cast<std::uint64_t>(root->get_instance_id()) : 0;
    for (auto& emitter : emitters)
    {
        auto seen = true;
        auto* node = godot::Object::cast_to<godot::GeometryInstance3D>(
            godot::ObjectDB::get_instance(emitter.particleResources().visualId));
        // Slot draws (#131, #132) are drawn by Libera's own pass or a layer view: always build. A hidden node is not drawn.
        if (node && !emitter.target.renderTexture)
            seen = node->is_visible_in_tree() && visibility.sees(node->get_aabb(), node->get_global_transform());
        if (const auto& lights = emitter.particleResources().lights) // #150
            seen = needsGpuLights(emitter, !root || (root->is_visible_in_tree() && visibility.sees(lights->box, godot::Transform3D())));
        const auto kind = (emitter.metaball ? 5u : 4u) | emitter.borrows << 8; // #562: a program has a draw for each renderer
        const auto* container = emitter.instanceId != 0 ? emitter.containerId.data() : nullptr;
        // #236 (quality-lod.md §8.1.5): no camera's band draws the emitter this frame (the same key and anchor as the
        // layer mask placeSortedDraws just set, which hides it). Decals and slot draws follow LOD themselves.
        // #285: one set of render data per camera for a draw that reads the camera, and per LOD Fade its cameras see for a
        // draw whose material reads it (LiberaFxGodotGpuViews.cpp).
        emitter.materialReadsLodFade = materialReadsLodFade(emitter);
        if (node && emitter.materialReadsLodFade) lod_views::markFades(static_cast<std::uint64_t>(node->get_instance_id()));
        updateViewVariants(emitter, node);
        auto& topologies = emitter.particleResources().topologies;
        for (auto index = std::size_t{}; index < topologies.size() && index < emitter.topologyDraws.size(); ++index)
        {
            auto& topology = topologies[index];
            const auto& draw = emitter.topologyDraws[index];
            // #254: no camera's band draws the ribbon (its node's LOD layers are empty): no arguments, image or copies;
            // its Render Graph only while a Point Set or a link reads the built points.
            topology.drawSkipped = topology.visualId != 0 && !draw.surface() && !draw.target.renderTexture &&
                draw.sort.levels.table && !draw_order::drawnAnywhere(draw.sort, topology.visualId, emitter.lodUnitsPerMetre,
                    emitter.sortAnchor, emitter.lodTier);
            // Listed with the other cards: "off (quality/LOD)" while skipped.
            if (topology.visualId != 0 && !draw.publishOnly)
                visibility.build(visibility::Tracker::key(emitter.nodeId.data(), container,
                                     emitter.instanceId, 7u | static_cast<std::uint32_t>(index) << 8),
                    true, "gpuRibbon", emitter.nodeId.data(), topology.drawSkipped);
            topology.renderSkipped = draw.links == 0 && std::none_of(emitter.simulated().pointSetPublishes.begin(),
                emitter.simulated().pointSetPublishes.end(), [index](const auto& publish) { return publish.topology == index; });
            // #285: a Render Graph that reads the camera, one copy per camera that draws it. #341: a material that reads
            // LOD Fade, one per value.
            topology.materialFades = topology.visualId != 0 && draw.valuesMaterial() && !draw.target.renderTexture &&
                draw.sort.levels.table && draw.sort.levels.entry >= 0 && lod_fade_material::reads(godot::Ref<godot::Material>(topology.material));
            if (topology.materialFades) lod_views::markFades(topology.visualId);
            if (topology.visualId == 0 || (!draw.perCamera() && !topology.materialFades)) continue;
            gpu_detail::updateTopologyViewVariants(emitter.topologyDraws[index], topology);
        }
        // #233: an effect the budget hides builds nothing either (the same Off path; it keeps simulating).
        const auto lodOff = budgetHidden || node && !emitter.withoutNode() && !emitter.target.renderTexture &&
            !draw_order::drawnAnywhere(emitter.sort, static_cast<std::uint64_t>(node->get_instance_id()), emitter.lodUnitsPerMetre,
                emitter.sortAnchor, emitter.lodTier);
        const auto lightsOff = emitter.light && emitter.particleResources().lights && emitter.sort.levels.table && emitter.sort.levels.entry >= 0 &&
            !draw_order::drawnAnywhere(emitter.sort, emitter.particleResources().lights->key, emitter.lodUnitsPerMetre, emitter.sortAnchor, emitter.lodTier);
        emitter.buildRender = emitter.nothing || visibility.build(
            visibility::Tracker::key(emitter.nodeId.data(), container, emitter.instanceId, kind), seen,
            emitter.light ? "gpuLight" : emitter.metaball ? "gpuMetaball" : "gpuParticle", emitter.nodeId.data(), lodOff || lightsOff);
    }
}

void PackageGpuRenderer::setSkipUnseenDraws(bool skip) noexcept
{
    if (impl_) impl_->skipUnseen = skip;
}

auto PackageGpuRenderer::drawVisibility() const -> godot::Array
{
    return impl_ ? impl_->visibility.list() : godot::Array{};
}

void PackageGpuRenderer::drawVisibilityTotals(std::int64_t& built, std::int64_t& skipped, std::int64_t& skipping) const
{
    built = skipped = skipping = 0;
    if (!impl_) return;
    built = static_cast<std::int64_t>(impl_->visibility.totals().built);
    skipped = static_cast<std::int64_t>(impl_->visibility.totals().skipped);
    skipping = static_cast<std::int64_t>(impl_->visibility.skipping());
}

}
