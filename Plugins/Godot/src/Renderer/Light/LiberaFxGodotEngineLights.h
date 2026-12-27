// #150 the engine lights of one Light Renderer: OmniLight3D of the RenderingServer, one for each of Core's slots, without a node.
//
// Units: Godot's omni light with attenuation 2 gives (1 - (d / range)^4)^2 / d^2, and energy 1 lights a white matte surface at
// distance 1 to white: Core's own falloff and brightness. d is in Godot units, so the energy grows with their square.
#pragma once

#include "LiberaFxGodotRenderServer.h"
#include "liberafx/engine/Renderer/LbLights.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <vector>

namespace godot { class Node3D; }

namespace liberafx::godot_adapter {

class EngineLights final {
public:
    // These lights, and no others, in the world of node; show() makes them visible. Main thread, as everything here.
    auto place(const godot::Node3D& node, const std::vector<draw::Light>& lights) -> Result;
    void clear() { shown_.assign(lights_.size(), false); }
    void show(bool visible) const;
    void leaveWorld() const;
    auto active() const -> std::uint32_t;

private:
    std::vector<OwnedRenderingRid> lights_, instances_; // the instances last: freed first
    std::vector<bool> shown_;
};

} // namespace liberafx::godot_adapter
