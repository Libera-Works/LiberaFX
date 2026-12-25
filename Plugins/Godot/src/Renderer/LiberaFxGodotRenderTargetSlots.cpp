// Render target slots, bindings and the draw registry in Godot (docs/design/post-process.md §1.3, §2.1, #131).
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotRenderTargetSlots.h"
#include "LiberaFxGodotRenderTarget.h"
#include "LiberaRenderTargetDefaults.h"
#include "LiberaFxGodotPostProcess.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <mutex>

namespace liberafx::godot_adapter::render_targets {

namespace {

constexpr auto maximumSlots = std::size_t{8};
constexpr auto distortionComposite = "builtin:distortion-composite";

struct Binding final {
    Format format = Format::RG16F;
    float scale = 1.0f;
    godot::RID texture;
    bool automatic = false; // made by auto-create (default slots), not by the game
};

struct State final {
    std::mutex mutex;
    bool loaded = false;
    bool autoCreate = true;
    std::vector<SlotDefinition> definitions;
    std::map<std::string, Binding> bindings;
    std::uint64_t lastKey = 0;
    std::map<std::uint64_t, std::shared_ptr<const Sprites>> sprites;
    struct Layer final { std::string slot; std::int8_t blend = -1; std::int32_t order = 0; bool active = false; std::uint64_t scenario = 0; };
    std::map<std::uint64_t, Layer> layers; // #132
};

auto state() -> State&
{
    static State value;
    return value;
}

auto validName(const std::string& name) -> bool
{
    if (name.empty() || name.size() > 64 || !std::isalpha(static_cast<unsigned char>(name[0]))) return false;
    return std::all_of(name.begin(), name.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

auto lower(std::string text) -> std::string
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

auto number(const godot::Variant& value, double& out) -> bool
{
    if (value.get_type() != godot::Variant::INT && value.get_type() != godot::Variant::FLOAT) return false;
    out = static_cast<double>(value);
    return std::isfinite(out);
}

auto readSlot(const godot::Variant& value, SlotDefinition& slot, std::string& error) -> bool
{
    if (value.get_type() != godot::Variant::DICTIONARY)
    {
        error = "A render target slot is an object.";
        return false;
    }
    const auto object = godot::Dictionary(value);
    const auto nameValue = object.get("name", godot::Variant{});
    slot.name = nameValue.get_type() == godot::Variant::STRING ? godot::String(nameValue).utf8().get_data() : "";
    if (!validName(slot.name))
    {
        error = "A render target slot name starts with a letter and has only letters, digits and '_' (at most 64).";
        return false;
    }
    const auto channels = object.get("channels", godot::Variant{});
    if (channels.get_type() != godot::Variant::ARRAY || godot::Array(channels).size() != 4)
    {
        error = "Render target slot '" + slot.name + "' needs four channels (R, G, B, A).";
        return false;
    }
    slot.usedChannels = 0;
    for (auto index = 0; index < 4; ++index)
    {
        const auto channel = godot::Array(channels)[index];
        if (channel.get_type() != godot::Variant::DICTIONARY)
        {
            error = "Render target slot '" + slot.name + "': each channel is signed or unit.";
            return false;
        }
        const auto range = godot::Dictionary(channel).get("range", godot::Variant{});
        if (range.get_type() != godot::Variant::NIL && range != godot::Variant("signed") && range != godot::Variant("unit"))
        {
            error = "Render target slot '" + slot.name + "': each channel is signed or unit.";
            return false;
        }
        const auto label = godot::Dictionary(channel).get("label", godot::Variant{});
        if (label.get_type() == godot::Variant::STRING && !godot::String(label).is_empty()) slot.usedChannels = index + 1;
    }
    const auto blend = object.get("blend", godot::Variant{});
    slot.blend = blend.get_type() == godot::Variant::STRING ? blendIndex(godot::String(blend).utf8().get_data()) : -1;
    if (slot.blend < 0)
    {
        error = "Render target slot '" + slot.name + "' blends Add, Max, Alpha or Multiply.";
        return false;
    }
    const auto clearMode = object.get("clearMode", godot::Variant("EveryFrame"));
    if (clearMode != godot::Variant("EveryFrame") && clearMode != godot::Variant("InUse"))
    {
        error = "Render target slot '" + slot.name + "' clears EveryFrame or InUse.";
        return false;
    }
    slot.inUse = clearMode == godot::Variant("InUse");
    const auto clear = object.get("clear", godot::Variant{});
    if (clear.get_type() != godot::Variant::ARRAY || godot::Array(clear).size() != 4)
    {
        error = "Render target slot '" + slot.name + "' needs a finite RGBA clear value.";
        return false;
    }
    for (auto index = 0; index < 4; ++index)
    {
        auto component = 0.0;
        if (!number(godot::Array(clear)[index], component) || std::abs(component) > 65504)
        {
            error = "Render target slot '" + slot.name + "' needs a finite RGBA clear value.";
            return false;
        }
        slot.clear[static_cast<std::size_t>(index)] = static_cast<float>(component);
    }
    const auto depthTest = object.get("depthTest", true);
    slot.depthTest = depthTest.get_type() != godot::Variant::BOOL || static_cast<bool>(depthTest);
    const auto consumer = object.get("consumer", godot::Variant{});
    const auto consumerText = consumer.get_type() == godot::Variant::STRING ? std::string(godot::String(consumer).utf8().get_data()) : "";
    if (!consumerText.empty() && consumerText != distortionComposite)
    {
        error = "Render target slot '" + slot.name + "': unknown consumer '" + consumerText + "'. Known: " + distortionComposite + ".";
        return false;
    }
    slot.distortion = consumerText == distortionComposite;
    return true;
}

// A slot list: a RenderTargets.json object ("defaultSlots"), the editor's project.lfxsettings ("renderTargetSlots",
// #216) or a slot array.
auto parseSlots(const godot::String& json, std::vector<SlotDefinition>& slots, std::string& error) -> bool
{
    slots.clear();
    const auto root = godot::JSON::parse_string(json);
    auto list = godot::Array{};
    if (root.get_type() == godot::Variant::DICTIONARY)
    {
        const auto object = godot::Dictionary(root);
        const auto value = object.has("renderTargetSlots") ? object.get("renderTargetSlots", godot::Variant{})
                                                           : object.get("defaultSlots", godot::Variant{});
        if (value.get_type() != godot::Variant::ARRAY)
        {
            error = "A slot list object needs \"defaultSlots\" (RenderTargets.json) or \"renderTargetSlots\" (project.lfxsettings).";
            return false;
        }
        list = value;
    }
    else if (root.get_type() == godot::Variant::ARRAY)
    {
        list = root;
    }
    else
    {
        error = "A slot list is an array or a RenderTargets.json object.";
        return false;
    }
    if (static_cast<std::size_t>(list.size()) > maximumSlots)
    {
        error = "A project defines at most 8 render target slots.";
        return false;
    }
    for (auto index = 0; index < list.size(); ++index)
    {
        auto slot = SlotDefinition{};
        if (!readSlot(list[index], slot, error))
        {
            slots.clear();
            return false;
        }
        // Names compare without case, as the editor's rule.
        if (std::any_of(slots.begin(), slots.end(), [&](const auto& item) { return lower(item.name) == lower(slot.name); }))
        {
            error = "Render target slot '" + slot.name + "' is defined twice.";
            slots.clear();
            return false;
        }
        slots.push_back(std::move(slot));
    }
    return true;
}

auto defaultFormat(const SlotDefinition& slot) -> Format
{
    return slot.usedChannels <= 2 ? Format::RG16F : Format::RGBA16F;
}

// Under the lock: the plugin's slots on first use, and their automatic bindings while auto-create is on.
void ensureLoaded(State& value)
{
    if (value.loaded) return;
    value.loaded = true;
    auto error = std::string{};
    if (!parseSlots(godot::String::utf8(defaultSlotsJson), value.definitions, error))
        godot::UtilityFunctions::push_error(godot::String("LiberaFX: invalid built-in render target slots: ") + error.c_str());
    if (!value.autoCreate) return;
    for (const auto& slot : value.definitions)
        value.bindings[slot.name] = Binding{defaultFormat(slot), 1.0f, godot::RID{}, true};
}

auto find(const State& value, const std::string& name) -> const SlotDefinition*
{
    for (const auto& slot : value.definitions)
        if (slot.name == name) return &slot;
    return nullptr;
}

} // namespace

auto slotDefined(const std::string& name) -> bool
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    return find(value, name) != nullptr;
}

auto slotIndex(const std::string& name) -> int
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    for (auto index = std::size_t{}; index < value.definitions.size(); ++index)
        if (value.definitions[index].name == name) return static_cast<int>(index);
    return -1;
}

auto slotDefinition(const std::string& name, SlotDefinition& out) -> bool
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    const auto* slot = find(value, name);
    if (slot) out = *slot;
    return slot != nullptr;
}

auto addLayer(const std::string& slot, std::int8_t blend, std::int32_t order) -> std::uint64_t
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    const auto key = ++value.lastKey;
    value.layers[key] = State::Layer{slot, blend, order};
    return key;
}

void setLayerState(std::uint64_t key, bool active, std::uint64_t scenario)
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    const auto layer = value.layers.find(key);
    if (layer == value.layers.end()) return;
    layer->second.active = active;
    layer->second.scenario = scenario;
}

void removeLayer(std::uint64_t key)
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    value.layers.erase(key);
}

Handle::Handle(std::string slot, std::int8_t blend, std::int32_t order)
    : slot_(std::move(slot)), blend_(blend), order_(order)
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    key_ = ++value.lastKey;
}

Handle::~Handle()
{
    clear();
}

void Handle::submit(Sprites&& sprites)
{
    sprites.slot = slot_;
    sprites.blend = blend_;
    sprites.order = order_;
    sprites.key = key_;
    auto shared = std::make_shared<const Sprites>(std::move(sprites));
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    value.sprites[key_] = std::move(shared);
    submitted_ = true;
}

void Handle::ensureView(godot::Node& node)
{
    auto* viewport = node.is_inside_tree() ? node.get_viewport() : nullptr;
    auto* camera = viewport ? viewport->get_camera_3d() : nullptr;
    if (!camera || camera->get_instance_id() == camera_) return;
    camera_ = camera->get_instance_id();
    if (slot_ == "Distortion") (void)render_views::warnInPlace(viewport, node, "a Distortion draw"); // #125: it bends the effect alone
    ensurePostProcessEffect(camera);
}

void Handle::clear()
{
    if (!submitted_) return;
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    value.sprites.erase(key_);
    submitted_ = false;
}

auto snapshot(std::uint64_t scenario) -> Frame
{
    auto frame = Frame{};
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    for (const auto& definition : value.definitions)
    {
        const auto binding = value.bindings.find(definition.name);
        if (binding == value.bindings.end()) continue;
        frame.slots.push_back(SlotPass{definition, binding->second.format, binding->second.scale, binding->second.texture});
        auto& draws = frame.sprites.emplace_back();
        for (const auto& [key, sprites] : value.sprites)
            if (sprites->slot == definition.name && (scenario == 0 || sprites->scenario == 0 || sprites->scenario == scenario))
                draws.push_back(sprites);
        for (const auto& [key, layer] : value.layers)
        {
            if (!layer.active || layer.slot != definition.name || (scenario != 0 && layer.scenario != 0 && layer.scenario != scenario)) continue;
            auto entry = std::make_shared<Sprites>();
            entry->slot = layer.slot;
            entry->blend = layer.blend;
            entry->order = layer.order;
            entry->key = key;
            entry->scenario = layer.scenario;
            entry->layer = true;
            draws.push_back(std::move(entry));
        }
        std::sort(draws.begin(), draws.end(), [](const auto& left, const auto& right) { return left->key < right->key; });
        // Keys grow in submission (package) order, so a stable sort by order keeps ties in that order.
        std::stable_sort(draws.begin(), draws.end(), [](const auto& left, const auto& right) { return left->order < right->order; });
    }
    return frame;
}

auto drawsDistortion(std::uint64_t scenario) -> bool
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    const auto read = [&](const std::string& name, std::uint64_t own)
    {
        const auto* slot = find(value, name);
        return slot && slot->distortion && value.bindings.count(name) != 0 && (scenario == 0 || own == 0 || own == scenario);
    };
    return std::any_of(value.sprites.begin(), value.sprites.end(), [&](const auto& item) { return read(item.second->slot, item.second->scenario); }) ||
        std::any_of(value.layers.begin(), value.layers.end(), [&](const auto& item) { return item.second.active && read(item.second.slot, item.second.scenario); });
}

auto unboundSlotsInUse() -> std::vector<std::string>
{
    auto names = std::vector<std::string>{};
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    for (const auto& [key, sprites] : value.sprites)
        if (!value.bindings.count(sprites->slot) && std::find(names.begin(), names.end(), sprites->slot) == names.end())
            names.push_back(sprites->slot);
    for (const auto& [key, layer] : value.layers)
        if (layer.active && !value.bindings.count(layer.slot) && std::find(names.begin(), names.end(), layer.slot) == names.end())
            names.push_back(layer.slot);
    return names;
}

void registerClasses()
{
    godot::ClassDB::register_abstract_class<LiberaRenderTargets>();
}

} // namespace liberafx::godot_adapter::render_targets

namespace liberafx::godot_adapter {

using namespace render_targets;

void LiberaRenderTargets::_bind_methods()
{
    const auto name = get_class_static();
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("get_slot_names"), &LiberaRenderTargets::get_slot_names);
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("set_slot_definitions", "json"), &LiberaRenderTargets::set_slot_definitions);
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("set_auto_create_default_slots", "enabled"),
        &LiberaRenderTargets::set_auto_create_default_slots);
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("get_auto_create_default_slots"),
        &LiberaRenderTargets::get_auto_create_default_slots);
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("register_render_target_format", "slot", "format", "resolution_scale"),
        &LiberaRenderTargets::register_render_target_format);
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("register_render_target", "slot", "texture"),
        &LiberaRenderTargets::register_render_target);
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("unregister_render_target", "slot"), &LiberaRenderTargets::unregister_render_target);
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("is_render_target_bound", "slot"), &LiberaRenderTargets::is_render_target_bound);
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("get_unbound_slots_in_use"), &LiberaRenderTargets::get_unbound_slots_in_use);
    godot::ClassDB::bind_integer_constant(name, "", "FORMAT_RG16F", static_cast<int>(Format::RG16F));
    godot::ClassDB::bind_integer_constant(name, "", "FORMAT_RGBA16F", static_cast<int>(Format::RGBA16F));
    godot::ClassDB::bind_integer_constant(name, "", "FORMAT_RGBA8", static_cast<int>(Format::RGBA8));
}

godot::PackedStringArray LiberaRenderTargets::get_slot_names()
{
    auto names = godot::PackedStringArray{};
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    for (const auto& slot : value.definitions) names.push_back(godot::String::utf8(slot.name.c_str()));
    return names;
}

bool LiberaRenderTargets::set_slot_definitions(const godot::String& json)
{
    auto slots = std::vector<SlotDefinition>{};
    auto error = std::string{};
    if (!parseSlots(json, slots, error))
    {
        godot::UtilityFunctions::push_error(godot::String("LiberaFX: invalid render target slot definitions: ") + error.c_str());
        return false;
    }
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    value.definitions = std::move(slots);
    for (auto binding = value.bindings.begin(); binding != value.bindings.end();)
        binding = find(value, binding->first) ? std::next(binding) : value.bindings.erase(binding);
    if (value.autoCreate)
        for (const auto& slot : value.definitions)
            if (!value.bindings.count(slot.name)) value.bindings[slot.name] = Binding{defaultFormat(slot), 1.0f, godot::RID{}, true};
    return true;
}

void LiberaRenderTargets::set_auto_create_default_slots(bool enabled)
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    value.autoCreate = enabled;
    for (auto binding = value.bindings.begin(); binding != value.bindings.end();)
        binding = !enabled && binding->second.automatic ? value.bindings.erase(binding) : std::next(binding);
    if (enabled)
        for (const auto& slot : value.definitions)
            if (!value.bindings.count(slot.name)) value.bindings[slot.name] = Binding{defaultFormat(slot), 1.0f, godot::RID{}, true};
}

bool LiberaRenderTargets::get_auto_create_default_slots()
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    return value.autoCreate;
}

bool LiberaRenderTargets::register_render_target_format(const godot::String& slot, int format, double resolution_scale)
{
    if (format < 0 || format > static_cast<int>(Format::RGBA8) || !std::isfinite(resolution_scale) || resolution_scale <= 0) return false;
    const auto name = std::string(slot.utf8().get_data());
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    if (!find(value, name)) return false;
    value.bindings[name] = Binding{static_cast<Format>(format), static_cast<float>(std::clamp(resolution_scale, 0.0625, 1.0)), godot::RID{}, false};
    return true;
}

bool LiberaRenderTargets::register_render_target(const godot::String& slot, const godot::RID& texture)
{
    if (!texture.is_valid()) return false;
    const auto name = std::string(slot.utf8().get_data());
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    const auto* definition = find(value, name);
    if (!definition) return false;
    value.bindings[name] = Binding{defaultFormat(*definition), 1.0f, texture, false};
    return true;
}

void LiberaRenderTargets::unregister_render_target(const godot::String& slot)
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    value.bindings.erase(std::string(slot.utf8().get_data()));
}

bool LiberaRenderTargets::is_render_target_bound(const godot::String& slot)
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    return value.bindings.count(std::string(slot.utf8().get_data())) > 0;
}

godot::PackedStringArray LiberaRenderTargets::get_unbound_slots_in_use()
{
    auto names = godot::PackedStringArray{};
    for (const auto& name : unboundSlotsInUse()) names.push_back(godot::String::utf8(name.c_str()));
    return names;
}

} // namespace liberafx::godot_adapter
