#pragma once

// #135 visibility skip (docs/design/sort-order.md §4) in Godot. Libera's draws are RenderingServer instances, not
// nodes, and Godot does not report whether an instance was drawn; the adapter tests each draw's bounds (the AABB the
// engine culls with) against the frustum of the camera current in the player's viewport and, when that one does not see
// it, of the camera of every other viewport that draws the same world (#386), once per frame before the draw's render
// data is built. The Core tracker applies the grace frames and the thinned refresh builds.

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

namespace godot { class Camera3D; }

namespace liberafx::godot_adapter::visibility {

class Tracker final {
public:
    // Reads the frustum of the camera current in node's viewport (none: every draw counts as seen).
    // frame: DrawVisibilityTracker::beginFrame.
    void beginFrame(const godot::Node& node, std::uint64_t frame, bool enabled);
    // Whether a box (local to toWorld) is inside the frustum of the player's viewport or, only looked at when it is not,
    // of another drawing viewport of its world (LiberaFxGodotViewports.h).
    auto sees(const godot::AABB& local, const godot::Transform3D& toWorld) const -> bool;
    // The same for one camera and a box in the world's axes.
    static auto seenBy(const godot::Camera3D& camera, const godot::AABB& box) -> bool;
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
    auto labelOf(std::uint64_t key) -> Label&; // a new one is empty; those of the draws that the tracker forgot go
    std::unordered_map<std::uint64_t, Label> labels_;
    std::size_t sweepLabelsAt_ = 32;
    using Planes = std::vector<godot::Plane>;
    static auto inside(const Planes& planes, const godot::AABB& box) -> bool;
    void readOthers() const;

    Planes planes_;                       // the player's viewport; empty: no camera, everything counts as seen
    std::uint64_t viewport_ = 0;          // its ObjectID
    mutable std::vector<Planes> others_;  // read at most once per frame, by the first box planes_ does not see
    mutable bool othersRead_ = false;
};

}
