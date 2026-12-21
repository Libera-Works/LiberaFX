// #131: the slot registry entries of a package's GPU sprite renderers under Render Texture targets, by emitter
// (template, instance, program node), so Spawnable scopes keep their entry while they live.
#pragma once

#include "LiberaFxGodotRenderTargetSlots.h"
#include "LiberaFxGodotRenderTargetLayers.h"

#include <map>
#include <memory>
#include <string>

namespace liberafx::godot_adapter::gpu_detail {

struct GpuRenderTargetHandles final {
    struct Entry final {
        std::unique_ptr<render_targets::Handle> handle;
        // The MultiMesh's RenderingDevice buffer, asked once (the query waits for the render thread).
        godot::RID multiMesh, buffer;
        // #132: a model, metaball, Engine Material sprite or Ribbon renderer drawn through the slot's layer.
        std::unique_ptr<render_targets::LayerHandle> layer;
    };
    std::map<std::string, Entry> byEmitter;
};

} // namespace liberafx::godot_adapter::gpu_detail
