// #135 visibility skip of GPU emitters (docs/design/sort-order.md §4). Each emitter's node carries the box Godot
// culls with (its Fixed package box; gpuDrawBounds and ignore-culling without one, which is always in view). On the
// main thread, before present, the box is tested against the current camera's frustum; an emitter the Core tracker
// skips keeps its simulation and particle publication, and present skips its Render Graph and instance writes.
#include "../Render/LiberaFxGodotLodFadeMaterial.h"
#include "LiberaFxGodotGpuImpl.h"
#include "../Render/LiberaFxGodotLodViews.h"

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/core/object.hpp>

#include <algorithm>

namespace liberafx::godot_adapter {

void PackageGpuRenderer::Impl::decideVisibility(godot::Node3D* root, bool budgetHidden)
{
    if (root) visibility.beginFrame(*root, skipUnseen);
    for (auto& emitter : emitters)
    {
        auto seen = true;
        auto* node = godot::Object::cast_to<godot::GeometryInstance3D>(
            godot::ObjectDB::get_instance(emitter.particleResources().visualId));
        // Slot draws (#131, #132) are drawn by Libera's own pass or a layer view: always build. A hidden node is not drawn.
        if (node && !emitter.target.renderTexture)
            seen = node->is_visible_in_tree() && visibility.sees(node->get_aabb(), node->get_global_transform());
        const auto kind = emitter.metaball ? 5u : 4u;
        const auto* container = emitter.instanceId != 0 ? emitter.containerId.data() : nullptr;
        // #236 (quality-lod.md §8.1.5): no camera's band draws the emitter this frame (the same key and anchor as the
        // layer mask placeSortedDraws just set, which hides it). Decals and slot draws follow LOD themselves.
        // #249: a Render Graph that reads LOD Fade takes part in the transition window and gets the draw's value.
        // §8.2.8: per group of cameras that see different values (LiberaFxGodotGpuLodFade.cpp).
        // #285 (§8.2.9): or its material reads it, as a value of each group's instance.
        emitter.materialReadsLodFade = materialReadsLodFade(emitter);
        if (node && (emitter.readsLodFade || emitter.materialReadsLodFade)) lod_views::markFades(static_cast<std::uint64_t>(node->get_instance_id()));
        updateFadeVariants(emitter, node);
        if (emitter.decal) gpu_detail::updateGpuDecalGroups(emitter); // #258 one decal set per group of cameras
        // GPU ribbons: each topology node's own LOD Fade; #258 one copy per further group of cameras (quality-lod.md
        // §8.2.8, LiberaFxGodotGpuTopologyFade.cpp). Surfaces read the strongest camera's value.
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
            topology.renderSkipped = draw.links == 0 && std::none_of(emitter.pointSetPublishes.begin(),
                emitter.pointSetPublishes.end(), [index](const auto& publish) { return publish.topology == index; });
            // #285: a Render Graph that reads the camera, one copy per camera that draws it (the same copies).
            if (!draw.readsLodFade && !draw.perCamera() || topology.visualId == 0) continue;
            if (draw.readsLodFade) lod_views::markFades(topology.visualId);
            gpu_detail::updateTopologyFadeVariants(emitter.topologyDraws[index], topology);
        }
        // #233: an effect the budget hides builds nothing either (the same Off path; it keeps simulating).
        const auto lodOff = budgetHidden || node && !emitter.decal && !emitter.target.renderTexture &&
            !draw_order::drawnAnywhere(emitter.sort, static_cast<std::uint64_t>(node->get_instance_id()), emitter.lodUnitsPerMetre,
                emitter.sortAnchor, emitter.lodTier);
        emitter.buildRender = visibility.build(
            visibility::Tracker::key(emitter.nodeId.data(), container, emitter.instanceId, kind), seen,
            emitter.metaball ? "gpuMetaball" : "gpuParticle", emitter.nodeId.data(), lodOff);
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
