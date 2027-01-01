// #233 budget and significance (docs/design/quality-lod.md §8.3): the shared world ranks the players it advances
// against the platform profile's budget. Before each advance it gets the budget (of the game's profile, when
// that changed) and the camera positions of the drawing viewports with the World3D each shows (#386; Godot world space,
// the hosts' coordinates), so an effect counts as near when any player of a split screen is near, and one that a View
// Place shows (#125: a viewport of the same world) counts with the distance to the place's camera too;
// after it, a Hidden player hides its own render roots (it keeps simulating and draws nothing).
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotGlobals.h"
#include "../Renderer/LiberaFxGodotViewports.h"
#include "../Renderer/LiberaFxGodotWorld.h"
#include <algorithm>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <array>

namespace liberafx::godot_adapter {

auto LiberaSharedEffectWorld::sceneOf(const Node& node) -> uint64_t
{
    const auto world = worldOf(node);
    return world.is_valid() ? static_cast<uint64_t>(world->get_instance_id()) : 0;
}

auto LiberaSharedEffectWorld::beforeBudget(LiberaFxEffect* first) -> bool
{
    if (!world_) return false;
    if (const auto& profile = LiberaFxGlobals::get_singleton()->profile; profile.revision() != budgetRevision_) {
        budgetRevision_ = profile.revision();
        budgeted_ = profile::setBudget(*world_, profile.get());
    }
    if (!budgeted_) return false; // nothing is ranked, so nobody asks for a distance
    auto positions = std::array<double, kLbMaxBudgetViews * 3>{};
    auto scenes = std::array<std::uint64_t, kLbMaxBudgetViews>{};
    auto count = std::size_t{};
    const auto add = [&](const godot::Viewport* viewport) {
        const auto* camera = viewport ? viewport->get_camera_3d() : nullptr;
        if (!camera || !camera->is_inside_tree() || count == kLbMaxBudgetViews) return;
        const auto position = camera->get_global_position();
        positions[count * 3] = position.x;
        positions[count * 3 + 1] = position.y;
        positions[count * 3 + 2] = position.z;
        scenes[count++] = sceneOf(*camera);
    };
    // The first player's own viewport counts even while it does not draw (an effect stepped for one later picture).
    const auto* own = first && first->is_inside_tree() ? first->get_viewport() : nullptr;
    add(own);
    for (const auto id : viewports::drawing())
        if (const auto* viewport = godot::Object::cast_to<godot::Viewport>(godot::ObjectDB::get_instance(id)); viewport != own)
            add(viewport);
    (void)world_->setViews(positions.data(), count, scenes.data());
    return count > 1;
}

void LiberaFxEffect::apply_budget_visibility(bool hidden)
{
    // Every frame while hidden: render roots a restart made since are hidden too. Only the player's own roots.
    if (!hidden && !budgetHidden_) return;
    budgetHidden_ = hidden;
    for (auto i = 0; i < get_child_count(); ++i)
        if (auto* node = godot::Object::cast_to<godot::Node3D>(get_child(i));
            node && String(node->get_name()).begins_with("LiberaFx") && node->is_visible() == hidden)
            node->set_visible(!hidden);
}

} // namespace liberafx::godot_adapter
