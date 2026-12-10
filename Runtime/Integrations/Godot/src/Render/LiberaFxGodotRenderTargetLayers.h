// Render target layer views in Godot (#132, docs/design/post-process.md §5 R4): the main-thread half.
//
// Models, ribbons, metaballs (CPU, Direct Draw and GPU) and sprites with an Engine Material under a Render Texture
// target cannot draw with the RenderTargetSprite pass: Godot draws them with their own materials. Each such renderer
// keeps its RenderingServer instances on the slot's visibility layer (bit 20 + the slot's index, layers 21-28),
// which cameras with Godot's default cull mask (layers 1-20) never see, and owns a LayerHandle. Before each frame is
// drawn (RenderingServer frame_pre_draw) the manager gives every camera that shows such a renderer one layer view per
// slot: a RenderingServer viewport (a child of the camera's viewport, so it renders first) with a camera that copies
// the main camera's transform and projection and sees only that layer, a black transparent background and no
// ambient light, and the LiberaRenderTargetLayerEffect pair on its compositor (LiberaFxGodotRenderTargetLayerPass.h).
// The main view's LiberaPostProcessEffect then composites the captured layer into the slot.
#pragma once

#include "LiberaFxGodotRenderTarget.h"

#include <godot_cpp/variant/rid.hpp>

#include <cstdint>
#include <string>

namespace godot { class Node; }

namespace liberafx::godot_adapter::render_targets {

// The visibility layer bit of a slot's layer view (bit 20 + the slot's index), or 0 when the project has no such slot.
auto layerMask(const std::string& slot) -> std::uint32_t;

// A renderer drawn through its slot's layer view for as long as it lives. `node` decides which camera shows it (its
// viewport's) and whether it draws (in the tree and visible).
class LayerHandle final {
public:
    LayerHandle(const Target& target, const godot::Node& node);
    ~LayerHandle();
    LayerHandle(const LayerHandle&) = delete;
    auto operator=(const LayerHandle&) -> LayerHandle& = delete;

    // Puts a RenderingServer instance on the slot's layer (never seen by the game's cameras).
    void apply(const godot::RID& instance) const;
    auto mask() const -> std::uint32_t { return mask_; }

private:
    std::uint64_t key_ = 0;
    std::uint32_t mask_ = 0;
};

// Extension shutdown: frees the layer views and stops listening to frame_pre_draw.
void shutdownLayers();

} // namespace liberafx::godot_adapter::render_targets
