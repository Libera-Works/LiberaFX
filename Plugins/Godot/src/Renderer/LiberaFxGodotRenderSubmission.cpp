#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotWorld.h"
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <cmath>
#include <iterator>

namespace liberafx::godot_adapter {

void LiberaRenderScopeNode::setRenderer(PackageRenderRenderer* renderer)
{
    renderer_ = renderer;
    set_notify_transform(renderer != nullptr);
    set_process_mode(godot::Node::PROCESS_MODE_ALWAYS);
    set_process_internal(renderer != nullptr);
}

void LiberaRenderScopeNode::_notification(int what)
{
    if (!renderer_) {
        return;
    }
    if (what == NOTIFICATION_INTERNAL_PROCESS || what == NOTIFICATION_TRANSFORM_CHANGED ||
        what == NOTIFICATION_VISIBILITY_CHANGED || what == NOTIFICATION_ENTER_WORLD) {
        renderer_->synchronizePresentation();
    } else if (what == NOTIFICATION_EXIT_WORLD || what == NOTIFICATION_EXIT_TREE) {
        renderer_->synchronizePresentation(true);
    }
}

void PackageRenderRenderer::updateInstance(const OwnedRenderingRid& instance,
    godot::Node3D& scope, const godot::Transform3D& localTransform, bool visible, bool exiting)
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || !instance.isValid()) {
        return;
    }
    if (exiting || !scope.is_inside_tree()) {
        server->instance_set_visible(instance.get(), false);
        server->instance_set_scenario(instance.get(), godot::RID{});
        return;
    }
    auto world = worldOf(scope);
    server->instance_set_scenario(instance.get(),
        world.is_valid() ? world->get_scenario() : godot::RID{});
    server->instance_set_transform(instance.get(), scope.get_global_transform() * localTransform);
    server->instance_set_visible(instance.get(), visible && scope.is_visible_in_tree());
}

void PackageRenderRenderer::synchronizeScope(godot::Node3D& scope,
    std::vector<RenderInstance>& renderables, bool enabled, bool exiting)
{
    for (auto& renderable : renderables) {
        if (renderable.ribbon) {
            renderable.ribbon->synchronize(scope, enabled, exiting);
        }
    }
}

void PackageRenderRenderer::synchronizeCpuScope(godot::Node3D& scope,
    std::vector<CpuParticleRenderInstance>& renderables, bool enabled, bool exiting)
{
    // #249 (§8.2.8) a draw's render data per group of cameras follow it.
    auto all = std::vector<CpuParticleRenderInstance*>{};
    for (auto& renderable : renderables)
    {
        all.push_back(&renderable);
        for (auto& variant : renderable.viewVariants)
            if (variant) all.push_back(variant.get());
    }
    for (auto* pointer : all)
    {
        auto& renderable = *pointer;
        if (renderable.project.card) continue; // #302: what it draws are nodes under the scope
        if (renderable.lights)
        {
            showCpuLights(renderable, scope, enabled, exiting); // #150
            continue;
        }
        if (!renderable.decals.empty())
        {
            showCpuDecals(renderable, scope, enabled, exiting); // #171
            continue;
        }
        // #265: a batched draw of a hidden or exiting scope leaves its batch until it is shown again.
        if (renderable.batchMember)
        {
            const auto shown = enabled && !exiting && scope.is_inside_tree() && scope.is_visible_in_tree();
            if (renderable.batchMember->shown != shown)
            {
                renderable.batchMember->shown = shown;
                cpu_sprite_batches::touch(*renderable.batchMember);
            }
        }
        // A hidden or exiting scope draws nothing into its render target slots (#131).
        if (renderable.renderTarget && (!enabled || exiting)) renderable.renderTarget->clear();
        // Outside the tree (spawned before entering it, or exiting) the scope has no global transform. After an
        // update the instance keeps that update's placement (draw_order::place): its positions are relative to it.
        const auto inTree = scope.is_inside_tree();
        const auto transform = renderable.hasPlaced ? renderable.placed
            : inTree ? scope.get_global_transform() : godot::Transform3D{};
        if (inTree && (!renderable.boundsValid ||
            renderable.boundsBasis != transform.basis))
        {
            renderable.boundsValid = updateCpuBounds(renderable, transform);
        }
        updateInstance(renderable.instance, scope, godot::Transform3D{},
            enabled && renderable.boundsValid, exiting);
        if (!exiting && renderable.hasPlaced && renderable.instance.isValid())
            godot::RenderingServer::get_singleton()->instance_set_transform(renderable.instance.get(), transform);
        updateInstance(renderable.mirrorInstance, scope, kMirror,
            enabled && renderable.boundsValid && renderable.mirrorCount > 0, exiting);
        // #285: a placed batch's mirrored instance is its placement times kMirror, as updateCpuParticleDraw sets it.
        if (!exiting && renderable.hasPlaced && renderable.mirrorInstance.isValid())
            godot::RenderingServer::get_singleton()->instance_set_transform(renderable.mirrorInstance.get(), transform * kMirror);
        if (!exiting && renderable.hasPlaced && renderable.mirrorInstance.isValid())
            godot::RenderingServer::get_singleton()->instance_set_transform(renderable.mirrorInstance.get(), transform * kMirror);
    }
}

auto PackageRenderRenderer::drawBoundsStats() const -> godot::Array
{
    auto out = godot::Array{};
    auto* server = godot::RenderingServer::get_singleton();
    const auto add = [&out](const char* kind, const godot::AABB& aabb, const godot::Transform3D& transform) {
        auto entry = godot::Dictionary{};
        entry["kind"] = kind;
        entry["aabb"] = aabb;
        entry["transform"] = transform;
        out.push_back(entry);
    };
    const auto addCpu = [&](const std::vector<CpuParticleRenderInstance>& renderables) {
        for (const auto& renderable : renderables)
        {
            if (!renderable.hasPlaced) continue;
            if (renderable.metaballMesh.is_valid())
                add("metaball", renderable.metaballMesh->get_custom_aabb(), renderable.placed);
            else if (server && renderable.multiMesh.isValid() && renderable.activeCount > 0)
                add("cpu", server->multimesh_get_custom_aabb(renderable.multiMesh.get()), renderable.placed);
            // Godot's axes mirror the effect's, so a model that nothing mirrors is a member of the second MultiMesh. On the GPU both
            // have the same box.
            if (server && !renderable.instancesOnGpu && renderable.mirrorMultiMesh.isValid() && renderable.mirrorCount > 0)
                add("cpu", server->multimesh_get_custom_aabb(renderable.mirrorMultiMesh.get()), renderable.placed * kMirror);
        }
    };
    const auto addRibbons = [&](const std::vector<RenderInstance>& renderables) {
        for (const auto& renderable : renderables)
            if (renderable.ribbon && renderable.ribbon->vertexCount() > 0)
                add("ribbon", renderable.ribbon->cullBounds(), renderable.ribbon->placement());
    };
    addCpu(rootCpuRenderables_);
    addRibbons(rootRenderables_);
    for (const auto& child : children_)
    {
        addCpu(child.cpuRenderables);
        addRibbons(child.renderables);
    }
    return out;
}

void PackageRenderRenderer::synchronizePresentation(bool exiting)
{
    if (!root_) {
        return;
    }
    ownerVisible_ = !exiting;
    if (!exiting && root_->is_inside_tree()) {
        auto* ancestor = root_->get_parent();
        while (ancestor && !godot::Object::cast_to<godot::Node3D>(ancestor)) {
            if (godot::Object::cast_to<godot::Viewport>(ancestor)) {
                ancestor = nullptr;
                break;
            }
            ancestor = ancestor->get_parent();
        }
        auto* spatialOwner = godot::Object::cast_to<godot::Node3D>(ancestor);
        if (spatialOwner) {
            ownerVisible_ = spatialOwner->is_visible_in_tree();
        }
        // The sort anchor (sort-order.md); draws move to it at their next update.
        sortAnchor_ = spatialOwner ? spatialOwner->get_global_transform().origin : godot::Vector3{};
        drawAnchor_ = sortAnchor_;
        owner_ = bounds::ownerOf(spatialOwner, coordinates_);
        // The root scope is top level: host world under the coordinate frame, never the owner's transform.
        if (root_->get_global_transform() != coordinateFrame_) {
            root_->set_global_transform(coordinateFrame_);
        }
    }
    synchronizeScope(*root_, rootRenderables_, ownerVisible_ && !rootRibbonHidden_, exiting);
    synchronizeCpuScope(*root_, rootCpuRenderables_, ownerVisible_ && !rootRibbonHidden_, exiting);
    for (auto& child : children_) {
        if (child.node) {
            synchronizeScope(*child.node, child.renderables, ownerVisible_ && !child.ribbonHidden, exiting);
            synchronizeCpuScope(*child.node, child.cpuRenderables,
                ownerVisible_ && !child.ribbonHidden, exiting);
        }
    }
}

}
