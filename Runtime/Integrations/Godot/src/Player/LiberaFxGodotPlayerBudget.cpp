// #233 budget and significance (docs/design/quality-lod.md §8.3): the shared world ranks the players it advances
// against the platform profile's budget. Before each advance it gets the budget (from the first player's profile, when
// that changed) and the camera position of the first player's viewport (Godot world space, the hosts' coordinates);
// after it, a Hidden player hides its own render roots (it keeps simulating and draws nothing).
#include "LiberaFxGodotPlayer.h"
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <array>

namespace liberafx::godot_adapter {

void LiberaSharedEffectWorld::beforeBudget(LiberaEffectPlayer* first)
{
    if (!world_) return;
    if (first) {
        const auto id = static_cast<uint64_t>(first->get_instance_id());
        if (id != budgetPlayer_ || first->runtime_profile_revision() != budgetRevision_) {
            const auto& profile = first->runtime_profile();
            auto tables = std::array<BudgetTable, profile::kLbTierCount>{};
            if (profile)
                for (auto tier = 0u; tier < tables.size(); ++tier)
                    tables[tier] = profile::budget(*profile, static_cast<HostQualityTier>(tier));
            if ((profile ? world_->setBudget(tables.data(), tables.size()) : world_->setBudget(nullptr, 0)) == Result::Ok) {
                budgetPlayer_ = id;
                budgetRevision_ = first->runtime_profile_revision();
            }
        }
    }
    auto* camera = first && first->is_inside_tree() && first->get_viewport() ? first->get_viewport()->get_camera_3d() : nullptr;
    if (!camera) {
        (void)world_->setViews(nullptr, 0);
        return;
    }
    const auto position = camera->get_global_position();
    const double view[3] = {position.x, position.y, position.z};
    (void)world_->setViews(view, 1);
}

void LiberaEffectPlayer::apply_budget_visibility(bool hidden)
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
