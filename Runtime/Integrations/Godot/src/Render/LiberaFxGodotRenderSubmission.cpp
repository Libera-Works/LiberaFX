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
    for (auto& renderable : renderables)
    {
        // Outside the tree (spawned before entering it, or exiting) the scope has no global transform. After an
        // update the instance keeps that update's placement (draw_order::place): its positions are relative to it.
        const auto inTree = scope.is_inside_tree();
        const auto transform = renderable.hasPlaced ? renderable.placed
            : inTree ? scope.get_global_transform() : godot::Transform3D{};
        if (inTree && (!renderable.boundsValid ||
            renderable.boundsBasis != transform.basis))
        {
            renderable.boundsValid = updateCpuBounds(renderable, transform.basis);
        }
        updateInstance(renderable.instance, scope, godot::Transform3D{},
            enabled && renderable.boundsValid, exiting);
        if (!exiting && renderable.hasPlaced && renderable.instance.isValid())
            godot::RenderingServer::get_singleton()->instance_set_transform(renderable.instance.get(), transform);
        updateInstance(renderable.mirrorInstance, scope, kMirror,
            enabled && renderable.boundsValid && renderable.mirrorCount > 0, exiting);
        if (!exiting && renderable.hasPlaced && renderable.mirrorInstance.isValid())
            godot::RenderingServer::get_singleton()->instance_set_transform(renderable.mirrorInstance.get(), transform * kMirror);
    }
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
        // The root scope is top level: host world under the coordinate frame, never the owner's transform.
        if (root_->get_global_transform() != coordinateFrame_) {
            root_->set_global_transform(coordinateFrame_);
        }
    }
    if (procedural_)
    {
        procedural_->synchronize(ownerVisible_, exiting);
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
