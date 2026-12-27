#include "LiberaFxGodotEngineLights.h"
#include "LiberaFxGodotWorld.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/world3d.hpp>

#include <algorithm>
#include <utility>

namespace liberafx::godot_adapter {

auto EngineLights::place(const godot::Node3D& node, const std::vector<draw::Light>& lights) -> Result
{
    using RS = godot::RenderingServer;
    auto* server = RS::get_singleton();
    if (!server) return Result::NotReady;
    const auto needed = lights.empty() ? std::size_t{} : static_cast<std::size_t>(lights.back().slot) + 1; // ascending by slot
    while (lights_.size() < needed)
    {
        auto light = OwnedRenderingRid(server->omni_light_create());
        auto instance = OwnedRenderingRid(server->instance_create());
        if (!light.isValid() || !instance.isValid()) return Result::InsufficientWork;
        server->light_set_param(light.get(), RS::LIGHT_PARAM_ATTENUATION, 2);
        server->light_set_param(light.get(), RS::LIGHT_PARAM_VOLUMETRIC_FOG_ENERGY, 0);
        server->light_set_shadow(light.get(), false);
        server->light_set_bake_mode(light.get(), RS::LIGHT_BAKE_DISABLED); // it is never part of the scene's indirect light
        server->instance_set_base(instance.get(), light.get());
        server->instance_set_visible(instance.get(), false);
        lights_.push_back(std::move(light));
        instances_.push_back(std::move(instance));
    }
    const auto world = worldOf(node);
    const auto scenario = world.is_valid() ? world->get_scenario() : godot::RID{};
    clear();
    for (const auto& item : lights)
    {
        const auto& light = lights_[item.slot];
        const auto& instance = instances_[item.slot];
        if (!(item.strength > 0)) continue;
        // The server takes an sRGB colour of 0 to 1; the rest of the strength is the energy.
        server->light_set_color(light.get(), godot::Color(item.tint[0], item.tint[1], item.tint[2]).linear_to_srgb());
        server->light_set_param(light.get(), RS::LIGHT_PARAM_ENERGY, item.strength);
        server->light_set_param(light.get(), RS::LIGHT_PARAM_RANGE, item.radius);
        server->instance_set_scenario(instance.get(), scenario);
        server->instance_set_transform(instance.get(), godot::Transform3D(godot::Basis(),
            godot::Vector3(item.position[0], item.position[1], item.position[2])));
        shown_[item.slot] = true;
    }
    return Result::Ok;
}

void EngineLights::show(bool visible) const
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) return;
    for (auto slot = std::size_t{}; slot < instances_.size(); ++slot)
        server->instance_set_visible(instances_[slot].get(), visible && slot < shown_.size() && shown_[slot]);
}

void EngineLights::leaveWorld() const
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) return;
    for (const auto& instance : instances_) server->instance_set_scenario(instance.get(), godot::RID{});
}

auto EngineLights::active() const -> std::uint32_t
{
    return static_cast<std::uint32_t>(std::count(shown_.begin(), shown_.end(), true));
}

} // namespace liberafx::godot_adapter
