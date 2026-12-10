#include "LiberaFxGodotRenderTarget.h"
#include "LiberaFxGodotRenderTargetSlots.h"

#include <godot_cpp/variant/utility_functions.hpp>

#include <cmath>
#include <set>

namespace liberafx::godot_adapter::render_targets {

namespace {

// Renderer kind and slot pairs whose skip notice the current package already printed (packages load on the main
// thread).
auto noticed() -> std::set<std::string>&
{
    static auto slots = std::set<std::string>{};
    return slots;
}

} // namespace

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

void noticeSkipped(const char* renderer, const std::string& slot)
{
    if (noticed().insert(std::string(renderer) + "|" + slot).second)
        godot::UtilityFunctions::print(godot::String("LiberaFX: ") + renderer + " under the render target slot '" + slot.c_str() +
            "' is not drawn yet (only sprites with Procedural or default materials draw into render targets); it is skipped "
            "and never drawn into the scene.");
}

auto skips(const godot::Dictionary& entry, const char* renderer, bool& skip) -> bool
{
    auto target = Target{};
    skip = false;
    if (!read(entry, target)) return false;
    skip = target.renderTexture;
    if (skip) noticeSkipped(renderer, target.slot);
    return true;
}

void beginPackage()
{
    noticed().clear();
}

} // namespace liberafx::godot_adapter::render_targets
