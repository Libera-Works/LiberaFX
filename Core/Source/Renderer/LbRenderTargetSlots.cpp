#include "liberafx/engine/Renderer/LbRenderTargetSlots.h"
#include "liberafx/engine/Package/LbJson.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace liberafx::draw {
namespace render_target_slots_detail {

constexpr std::size_t kLbMaxLabel = 64;
constexpr double kLbMaxClear = 65504; // the largest 16-bit float

auto isLetter(char c) noexcept -> bool { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
auto lower(char c) noexcept -> char { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

auto validName(std::string_view name) noexcept -> bool
{
    return !name.empty() && name.size() <= kLbMaxTargetSlotName && isLetter(name.front()) &&
        std::all_of(name.begin(), name.end(), [](char c) { return isLetter(c) || (c >= '0' && c <= '9') || c == '_'; });
}

auto sameName(std::string_view a, std::string_view b) noexcept -> bool
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lower(x) == lower(y); });
}

// The member called name, or null when the object has none (a JSON null is a value here).
auto member(const json::Value& object, std::string_view name) noexcept -> const json::Value*
{
    for (const auto& [key, value] : object.members())
        if (key == name) return &value;
    return nullptr;
}

// What stands in the list, for a message: 'Subtract', 70000, null, an array.
auto shown(const json::Value* value) -> std::string
{
    if (!value) return "nothing";
    switch (value->kind())
    {
    case json::Kind::Null: return "null";
    case json::Kind::Bool: return value->boolean() ? "true" : "false";
    case json::Kind::Array: return "an array";
    case json::Kind::Object: return "an object";
    case json::Kind::Number:
    {
        char number[32];
        std::snprintf(number, sizeof number, "%g", value->number());
        return number;
    }
    case json::Kind::String: break;
    }
    auto text = std::string("'");
    for (const auto c : value->string())
    {
        const auto byte = static_cast<unsigned char>(c);
        if (text.size() > 80 && (byte & 0xc0) != 0x80) return text + "...'";
        text += byte < 0x20 || byte == 0x7f ? '?' : c;
    }
    return text + "'";
}

// At most 64 UTF-16 units, as the editor counts them, and no control character.
auto validLabel(std::string_view label) noexcept -> bool
{
    auto units = std::size_t{};
    for (auto index = std::size_t{}; index < label.size(); ++index)
    {
        const auto byte = static_cast<unsigned char>(label[index]);
        if (byte < 0x20 || byte == 0x7f) return false;
        if (byte == 0xc2 && index + 1 < label.size() && static_cast<unsigned char>(label[index + 1]) < 0xa0) return false;
        if ((byte & 0xc0) != 0x80) units += byte >= 0xf0 ? 2 : 1;
    }
    return units <= kLbMaxLabel;
}

constexpr const char* kLbChannels[] = {"R", "G", "B", "A"};

// These return what is wrong, or nothing.
auto readChannels(const json::Value& slot, TargetSlot& out) -> std::string
{
    const auto* channels = member(slot, "channels");
    if (!channels || !channels->isArray()) return ", not " + shown(channels);
    if (channels->size() != 4) return ", not " + std::to_string(channels->size());
    for (auto index = std::size_t{}; index < 4; ++index)
    {
        const auto& channel = channels->at(index);
        const auto name = std::string(kLbChannels[index]);
        if (!channel.isObject()) return ", not " + shown(&channel) + " for " + name;
        if (const auto* range = member(channel, "range"); range && range->string() != "signed" && range->string() != "unit")
            return ", each signed or unit: the range of " + name + " is " + shown(range);
        const auto* label = member(channel, "label");
        if (!label) continue;
        if (!label->isString() || !validLabel(label->string()))
            return ", each with a label of at most 64 characters and no control character: that of " + name + " is " + shown(label);
        if (!label->string().empty()) out.usedChannels = static_cast<std::uint8_t>(index + 1);
    }
    return {};
}

auto readClear(const json::Value& slot, TargetSlot& out) -> std::string
{
    const auto* clear = member(slot, "clear");
    if (!clear || !clear->isArray()) return ", not " + shown(clear);
    if (clear->size() != 4) return ", not " + std::to_string(clear->size()) + " numbers";
    for (auto index = std::size_t{}; index < 4; ++index)
    {
        const auto& value = clear->at(index);
        if (!value.isNumber() || !(std::abs(value.number()) <= kLbMaxClear))
            return ", each from -65504 to 65504: " + std::string(kLbChannels[index]) + " is " + shown(&value);
        out.clear[index] = static_cast<float>(value.number());
    }
    return {};
}

auto readSlot(const json::Value& value, std::size_t index, TargetSlot& out, std::string& error) -> bool
{
    const auto* name = member(value, "name");
    if (!name || !validName(name->string()))
    {
        error = "The name of render target slot " + std::to_string(index + 1) + " is " + shown(name) +
            ": it starts with a letter and has only letters, digits and '_' (at most 64).";
        return false;
    }
    out.name = std::string(name->string());
    const auto fail = [&](const std::string& text)
    {
        error = "Render target slot '" + out.name + "' " + text + ".";
        return false;
    };
    if (const auto wrong = readChannels(value, out); !wrong.empty()) return fail("needs four channels (R, G, B, A)" + wrong);
    const auto* blend = member(value, "blend");
    out.blend = blend ? slotBlend(blend->string()) : SlotBlend::Slot;
    if (out.blend == SlotBlend::Slot) return fail("blends Add, Max, Alpha or Multiply, not " + shown(blend));
    if (const auto* mode = member(value, "clearMode"))
    {
        out.inUse = mode->string() == "InUse";
        if (!out.inUse && mode->string() != "EveryFrame") return fail("clears EveryFrame or InUse, not " + shown(mode));
    }
    if (const auto wrong = readClear(value, out); !wrong.empty()) return fail("needs a finite RGBA clear value" + wrong);
    if (const auto* depth = member(value, "depthTest"))
    {
        if (!depth->isBool()) return fail("has a depthTest of true or false, not " + shown(depth));
        out.depthTest = depth->boolean();
    }
    out.format = out.usedChannels <= 2 ? SlotFormat::RG16F : SlotFormat::RGBA16F;
    return true;
}

// The list of a project that has none of its own: Editor/Assets/RenderTargets/RenderTargets.json holds the same for the editor.
auto defaultSlots() -> std::vector<TargetSlot>
{
    auto distortion = TargetSlot{};
    distortion.name = std::string(kLbDistortionSlot);
    distortion.usedChannels = 2; // U and V offset
    return {std::move(distortion)};
}

} // namespace render_target_slots_detail

using namespace render_target_slots_detail;

auto slotBlend(std::string_view name) noexcept -> SlotBlend
{
    return name == "Add" ? SlotBlend::Add : name == "Max" ? SlotBlend::Max : name == "Alpha" ? SlotBlend::Alpha
        : name == "Multiply" ? SlotBlend::Multiply : SlotBlend::Slot;
}

auto targetSlotScale(double scale) noexcept -> float
{
    return std::isfinite(scale) && scale > 0 ? static_cast<float>(std::clamp(scale, 0.0625, 1.0)) : 0.0f;
}

auto readTargetSlots(std::string_view text, std::vector<TargetSlot>& out, std::string& error) -> bool
{
    out.clear();
    error.clear();
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3); // a file's byte order mark
    auto root = json::Value{};
    if (!json::parse(text, root))
    {
        error = "The slot list is not JSON.";
        return false;
    }
    const auto* list = &root;
    if (root.isObject())
    {
        // A project that never changed its slots has no list: nothing is wrong with it. null is no list either, as in the editor.
        list = member(root, "renderTargetSlots");
        if (!list || list->isNull()) list = member(root, "defaultSlots");
        if (!list || list->isNull())
        {
            out = defaultSlots();
            return true;
        }
    }
    if (!list->isArray())
    {
        error = "A slot list is an array, or an object with one as \"renderTargetSlots\" (project.lfxsettings) or \"defaultSlots\" (RenderTargets.json), not " +
            shown(list) + ".";
        return false;
    }
    if (list->size() > kLbMaxTargetSlots)
    {
        error = "A project defines at most 8 render target slots, not " + std::to_string(list->size()) + ".";
        return false;
    }
    auto slots = std::vector<TargetSlot>{};
    for (const auto& value : list->items())
    {
        auto slot = TargetSlot{};
        if (!readSlot(value, slots.size(), slot, error)) return false;
        const auto twin = std::find_if(slots.begin(), slots.end(), [&](const TargetSlot& item) { return sameName(item.name, slot.name); });
        if (twin != slots.end())
        {
            error = "Render target slot '" + slot.name + "' is defined twice" +
                (twin->name == slot.name ? "." : ": '" + twin->name + "' is the same name.");
            return false;
        }
        slots.push_back(std::move(slot));
    }
    out = std::move(slots);
    return true;
}

} // namespace liberafx::draw
