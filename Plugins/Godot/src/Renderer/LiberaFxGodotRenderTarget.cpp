#include "LiberaFxGodotRenderTarget.h"
#include "LiberaFxGodotRenderTargetSlots.h"

#include <godot_cpp/variant/utility_functions.hpp>


namespace liberafx::godot_adapter::render_targets {


auto blendIndex(draw::SlotBlend blend) -> std::int8_t
{
    return static_cast<std::int8_t>(static_cast<int>(blend) - 1);
}

auto fromCore(const draw::Target& in, bool layer, Target& out) -> bool
{
    out = Target{};
    out.order = static_cast<std::int32_t>(in.order);
    if (in.kind != draw::TargetKind::RenderTexture) return true;
    out.renderTexture = true;
    out.slot = in.slot;
    out.blend = blendIndex(in.blend);
    out.layer = layer;
    if (!slotDefined(out.slot))
    {
        godot::UtilityFunctions::push_error(godot::String("LiberaFX: this project has no render target slot '") + out.slot.c_str() +
            "': define it in the editor's project settings, and name their project.lfxsettings in Project Settings > Libera Fx > Runtime > Project Settings File (or call LiberaRenderTargets.set_slot_definitions).");
        return false;
    }
    auto definition = SlotDefinition{};
    out.adds = layer && (out.blend >= 0 ? out.blend : slotDefinition(out.slot, definition) ? blendIndex(definition.blend) : std::int8_t{}) == 0;
    return true;
}

} // namespace liberafx::godot_adapter::render_targets
