// #131 render targets (docs/design/post-process.md §1.2–§1.4, §2.1): GPU sprites under a Render Texture target. Their
// MultiMesh node stays hidden; the sprite instance kernel still writes its buffers every frame (three host affine rows
// relative to the sort anchor, then the colour: exactly the RenderTargetSprite Instances layout, and channels 4-19 in
// spriteCustom), and the slot pass reads both buffers on the render thread.
#include "LiberaFxGodotGpuImpl.h"
#include "LiberaFxGodotRenderTargetMaterial.h"

#include <godot_cpp/classes/world3d.hpp>

#include <algorithm>
#include <cstdio>

namespace liberafx::godot_adapter {

namespace {

auto emitterKey(const Emitter& emitter) -> std::string
{
    auto key = std::string{};
    char hex[3];
    for (const auto byte : emitter.containerId)
    {
        std::snprintf(hex, sizeof(hex), "%02x", byte);
        key += hex;
    }
    key += ':' + std::to_string(emitter.instanceId) + ':';
    for (const auto byte : emitter.nodeId)
    {
        std::snprintf(hex, sizeof(hex), "%02x", byte);
        key += hex;
    }
    return key;
}

} // namespace

void PackageGpuRenderer::submitRenderTargets()
{
    auto& handles = impl_->renderTargetHandles.byEmitter;
    auto* root = Object::cast_to<Node3D>(ObjectDB::get_instance(impl_->rootId));
    auto* server = RenderingServer::get_singleton();
    auto live = std::vector<std::string>{};
    for (auto& emitter : impl_->emitters)
    {
        if (!emitter.target.renderTexture || emitter.model || emitter.metaball) continue;
        const auto key = emitterKey(emitter);
        live.push_back(key);
        auto& entry = handles[key];
        if (!entry.handle) entry.handle = std::make_unique<render_targets::Handle>(emitter.target.slot, emitter.target.blend, emitter.target.order);
        auto& handle = entry.handle;
        const auto& resources = emitter.particleResources();
        const auto parts = spriteParts(emitter);
        if (!server || !root || !root->is_inside_tree() || !root->is_visible_in_tree() || resources.multiMesh.is_null() ||
            !resources.spriteCustom.is_valid() || emitter.capacity == 0)
        {
            handle->clear();
            continue;
        }
        handle->ensureView(*root);
        auto sprites = render_targets::Sprites{};
        if (entry.multiMesh != resources.multiMesh->get_rid())
        {
            entry.multiMesh = resources.multiMesh->get_rid();
            entry.buffer = server->multimesh_get_buffer_rd_rid(entry.multiMesh);
        }
        sprites.gpuInstances = entry.buffer;
        sprites.gpuCustom = resources.spriteCustom;
        sprites.count = emitter.capacity * std::max(1u, parts);
        sprites.customStride = 4;
        // Instance i is part i % parts of particle slot i / parts; with one part the particle index is i.
        sprites.particlesPerPart = parts <= 1 ? emitter.capacity : 0u;
        sprites.origin = {emitter.sortAnchor.x, emitter.sortAnchor.y, emitter.sortAnchor.z};
        if (const auto world = root->get_world_3d(); world.is_valid()) sprites.scenario = world->get_scenario().get_id();
        if (!emitter.proceduralMaterial.empty()) render_targets::readMaterialBinding(resources.material, sprites.material);
        if (!sprites.gpuInstances.is_valid())
        {
            handle->clear();
            continue;
        }
        handle->submit(std::move(sprites));
    }
    for (auto item = handles.begin(); item != handles.end();)
        item = std::find(live.begin(), live.end(), item->first) == live.end() ? handles.erase(item) : std::next(item);
}

} // namespace liberafx::godot_adapter
