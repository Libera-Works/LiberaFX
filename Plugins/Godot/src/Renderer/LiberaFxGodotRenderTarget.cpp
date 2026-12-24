#include "LiberaFxGodotRenderTarget.h"
#include "LiberaFxGodotRenderTargetSlots.h"

#include <godot_cpp/variant/utility_functions.hpp>


namespace liberafx::godot_adapter::render_targets {


auto blendIndex(const std::string& name) -> std::int8_t
{
    if (name == "Add") return 0;
    if (name == "Max") return 1;
    if (name == "Alpha") return 2;
    if (name == "Multiply") return 3;
    return -1;
}

auto fromCore(const draw::Target& in, bool layer, Target& out) -> bool
{
    out = Target{};
    out.order = static_cast<std::int32_t>(in.order);
    if (in.kind != draw::TargetKind::RenderTexture) return true;
    out.renderTexture = true;
    out.slot = in.slot;
    out.blend = static_cast<std::int8_t>(static_cast<int>(in.blend) - 1); // Slot -1, Add 0, Max 1, Alpha 2, Multiply 3
    out.layer = layer;
    if (!slotDefined(out.slot))
    {
        godot::UtilityFunctions::push_error(godot::String("LiberaFX: this project has no render target slot '") + out.slot.c_str() +
            "' (LiberaRenderTargets.set_slot_definitions or the plugin's RenderTargets.json): define it as in the editor's project settings.");
        return false;
    }
    auto definition = SlotDefinition{};
    out.adds = layer && (out.blend >= 0 ? out.blend : slotDefinition(out.slot, definition) ? definition.blend : std::int8_t{}) == 0;
    return true;
}

} // namespace liberafx::godot_adapter::render_targets
