#include "LiberaFxGodotRenderTarget.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <set>

namespace liberafx::godot_adapter::render_targets {

namespace {

// Slots whose skip notice the current package already printed (packages load on the main thread).
auto noticed() -> std::set<std::string>&
{
    static auto slots = std::set<std::string>{};
    return slots;
}

} // namespace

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
    return true;
}

auto skips(const godot::Dictionary& renderer, bool& skip) -> bool
{
    auto target = Target{};
    skip = false;
    if (!read(renderer, target)) return false;
    skip = target.renderTexture;
    if (skip && noticed().insert(target.slot).second)
        godot::UtilityFunctions::push_warning(godot::String("LiberaFX: render target '") + target.slot.c_str() +
            "' not supported in this engine yet; renderer skipped");
    return true;
}

void beginPackage()
{
    noticed().clear();
}

} // namespace liberafx::godot_adapter::render_targets
