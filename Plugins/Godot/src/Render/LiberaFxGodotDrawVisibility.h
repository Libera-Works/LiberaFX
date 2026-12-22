#pragma once

// #135 visibility skip (docs/design/sort-order.md §4) in Godot. Libera's draws are RenderingServer instances, not
// nodes, and Godot does not report whether an instance was drawn; the adapter tests each draw's bounds (the AABB the
// engine culls with) against the frustum of the camera current in the player's viewport, once per frame before the
// draw's render data is built. The Core tracker applies the grace frames and the thinned refresh builds.

#include "liberafx/engine/Renderer/LbDrawVisibility.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/plane.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace liberafx::godot_adapter::visibility {

class Tracker final {
public:
    // Reads the frustum of the camera current in node's viewport (none: every draw counts as seen).
    void beginFrame(const godot::Node& node, bool enabled);
    // Whether a box (local to toWorld) is inside the current frustum.
    auto sees(const godot::AABB& local, const godot::Transform3D& toWorld) const -> bool;
    // One call per frame and draw: true when its render data must be built. kind is the debugger label. lodOff (#236,
    // quality-lod.md §8.1.5): no camera draws it at its quality tier and LOD band, so nothing is built (state Off).
    auto build(std::uint64_t key, bool seen, const char* kind, const std::uint8_t* nodeId, bool lodOff = false) -> bool;
    // Per draw: {"kind", "node_id", "state" ("drawn", "unseen", "skipped (not visible)", "off (quality/LOD)"), "built",
    // "skipped"}.
    auto list() const -> godot::Array;
    auto totals() const -> liberafx::visibility::DrawCounters { return tracker_.totals(); }
    auto skipping() const -> std::uint32_t { return tracker_.skippingDraws(); }

    static auto key(const std::uint8_t* nodeId, const std::uint8_t* containerId, std::uint64_t instanceId,
        std::uint32_t kind) -> std::uint64_t;

private:
    struct Label final {
        std::string kind;
        std::string nodeId;
    };
    liberafx::visibility::DrawVisibilityTracker tracker_;
    std::unordered_map<std::uint64_t, Label> labels_;
    std::vector<godot::Plane> planes_;
};

}
