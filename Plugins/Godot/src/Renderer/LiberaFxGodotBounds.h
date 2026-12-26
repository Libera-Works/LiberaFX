#pragma once

#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <array>
#include <vector>

namespace godot {
class Node;
}

namespace liberafx::godot_adapter::bounds {

// Bounds per renderer (docs/design/bounds.md, #133): a renderer's bounds, read by Core next to its target.
// Godot keeps the true box (its sort uses the instance origin and sorting offset, not the AABB, sort-order.md §2):
// the box is the instance's custom AABB in the instance's own space (the draw basis at the sort anchor).
struct Box final {
    bool present = false; // false: the engine's own bounds (a GPU renderer without bounds, a flat fixed box)
    bool fixed = false; // Fixed or Camera: a fixed-size box from the package
    bool camera = false; // Camera (#128): the box sits at the drawing camera on effect axes, no owner rotation
    double padding = 0; // metres on every side
    // Fixed: centre and half size, metres, in the scope owner's effect space. Camera: the same around the camera.
    std::array<double, 3> center{};
    std::array<double, 3> extent{};
    // #128: the scope's Render View; a Camera box of another view follows the camera that draws it.
    godot::String view = "Game";

    bool operator==(const Box& other) const
    {
        return present == other.present && fixed == other.fixed && camera == other.camera && padding == other.padding &&
            center == other.center && extent == other.extent && view == other.view;
    }
};

// The scope owner's frame: its host transform (the nearest Node3D at or above the effect, the sort anchor's node)
// and the coordinate basis that maps effect metres into it. camera: the drawing camera's world position (the
// viewport's current Camera3D; the owner's position without one), refreshed with the owner on every update.
struct Owner final {
    godot::Transform3D transform;
    godot::Vector3 camera;
    std::vector<godot::Vector3> cameras; // #571: those of the other viewports that draw this world (split screen)
    bool inPlace = false; // #125: in a View Place, whose camera draws every view of the effect
    CoordinateBasis coordinates = CoordinateBasis::godot();
};

// A renderer's bounds as Core describes them (draw::Bounds), in the scope's Render View. A Fixed or Camera box with a
// flat axis draws with the engine's own bounds.
auto fromCore(const draw::Bounds& in, const godot::String& view) -> Box;
// A Node3D's transform as Core takes it (row-major, column vectors).
auto hostMatrix(const godot::Transform3D& transform) -> host::HostTransform;
// The place of the camera that a Camera box goes with (the effect's own viewport; resolve also holds the others).
auto cameraOf(const Box& box, const Owner& owner) -> godot::Vector3;
auto ownerOf(const godot::Node* start, const CoordinateBasis& coordinates) -> Owner;

// The box to give an instance whose transform is `instance`: Fixed = centre +- half size in the owner's space,
// Camera = centre +- half size on world (effect) axes at the camera position, both re-expressed in the instance's space and grown by the padding; Auto = measured (in the instance's space) grown by
// the padding; absent = measured. False (and out unchanged) when the box cannot be expressed (singular transforms).
auto resolve(const Box& box, const Owner& owner, const godot::Transform3D& instance, const godot::AABB& measured,
    godot::AABB& out) -> bool;

} // namespace liberafx::godot_adapter::bounds
