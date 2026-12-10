#include "LiberaFxGodotRenderTarget.h"
#include "LiberaFxGodotRenderTargetSlots.h"

#include <godot_cpp/variant/utility_functions.hpp>

#include <cmath>

namespace liberafx::godot_adapter::render_targets {


auto blendIndex(const std::string& name) -> std::int8_t
{
    if (name == "Add") return 0;
    if (name == "Max") return 1;
    if (name == "Alpha") return 2;
    if (name == "Multiply") return 3;
    return -1;
}

auto read(const godot::Dictionary& renderer, Target& out) -> bool
{
    out = Target{};
    const auto value = renderer.get("target", godot::Variant{});
    if (value.get_type() == godot::Variant::NIL) return true;
    if (value.get_type() != godot::Variant::DICTIONARY) return false;
    const auto target = godot::Dictionary(value);
    const auto kind = target.get("kind", godot::Variant{});
    if (kind == godot::Variant("framebuffer")) return !target.has("slot");
    if (kind != godot::Variant("renderTexture")) return false;
    const auto slot = target.get("slot", godot::Variant{});
    if (slot.get_type() != godot::Variant::STRING) return false;
    const auto text = godot::String(slot);
    if (text.is_empty() || text.length() > 256) return false;
    out.renderTexture = true;
    out.slot = text.utf8().get_data();
    const auto blend = target.get("blend", godot::Variant{});
    if (blend.get_type() != godot::Variant::NIL)
    {
        if (blend.get_type() != godot::Variant::STRING) return false;
        out.blend = blendIndex(godot::String(blend).utf8().get_data());
        if (out.blend < 0) return false;
    }
    const auto order = target.get("order", godot::Variant{});
    if (order.get_type() == godot::Variant::INT || order.get_type() == godot::Variant::FLOAT)
    {
        const auto number = static_cast<double>(order);
        if (std::isfinite(number) && number >= 0 && number <= 1.0e6) out.order = static_cast<std::int32_t>(number);
    }
    if (!slotDefined(out.slot))
    {
        godot::UtilityFunctions::push_error(godot::String("LiberaFX: this project has no render target slot '") + out.slot.c_str() +
            "' (LiberaRenderTargets.set_slot_definitions or the plugin's RenderTargets.json): define it as in the editor's project settings.");
        return false;
    }
    return true;
}

} // namespace liberafx::godot_adapter::render_targets
