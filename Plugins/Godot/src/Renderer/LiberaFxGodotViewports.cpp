#include "LiberaFxGodotViewports.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace liberafx::godot_adapter::viewports {

namespace {

std::vector<std::uint64_t> list;
std::uint64_t collectedFrame = ~0ull;

auto draws(const godot::Viewport& viewport) -> bool
{
    if (viewport.is_3d_disabled()) return false;
    if (const auto* sub = godot::Object::cast_to<godot::SubViewport>(&viewport))
        return sub->get_update_mode() != godot::SubViewport::UPDATE_DISABLED;
    const auto* window = godot::Object::cast_to<godot::Window>(&viewport);
    return !window || window->is_visible();
}

} // namespace

auto drawing() -> const std::vector<std::uint64_t>&
{
    const auto frame = godot::Engine::get_singleton()->get_process_frames();
    if (frame == collectedFrame) return list;
    collectedFrame = frame;
    list.clear();
    auto* tree = godot::Object::cast_to<godot::SceneTree>(godot::Engine::get_singleton()->get_main_loop());
    auto* root = tree ? tree->get_root() : nullptr;
    if (!root) return list;
    list.push_back(static_cast<std::uint64_t>(root->get_instance_id()));
    // Every viewport in the tree joins this group itself; reading it costs the same in a scene of any size. The name is
    // Godot's own, so should a version drop it, the tree is searched instead.
    const auto grouped = root->is_in_group("_viewports");
    const auto nodes = grouped ? tree->get_nodes_in_group("_viewports") : root->find_children("*", "Viewport", true, false);
    for (auto index = 0; index < nodes.size(); ++index)
        if (auto* viewport = godot::Object::cast_to<godot::Viewport>(nodes[index]); viewport && viewport != root && draws(*viewport))
            list.push_back(static_cast<std::uint64_t>(viewport->get_instance_id()));
    return list;
}

void changed() { collectedFrame = ~0ull; }

} // namespace liberafx::godot_adapter::viewports
