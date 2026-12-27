// Render target slots, bindings and the draw registry in Godot (docs/design/post-process.md §1.3, §2.1, #131).
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotRenderTargetSlots.h"
#include "LiberaFxGodotRenderTarget.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotScreenValues.h"
#include "../Player/LiberaFxGodotGlobals.h"
#include "liberafx/engine/Renderer/LbTargetSlotBlock.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <map>
#include <mutex>

namespace liberafx::godot_adapter::render_targets {

namespace {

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

// The slots of a block (#589). No bytes: the default slots.
auto readBlock(const godot::PackedByteArray& bytes, std::vector<SlotDefinition>& out, std::string& error) -> bool
{
    auto block = draw::TargetSlotBlock{};
    if (!block.load(bytes.is_empty() ? nullptr : bytes.ptr(), static_cast<std::size_t>(bytes.size()), error)) return false;
    out.clear();
    for (auto index = std::size_t{}; index < block.slots().size(); ++index) out.push_back(draw::targetSlotOf(block.slots(), index));
    return true;
}

auto convert(const godot::String& json, godot::PackedByteArray& out, std::string& error) -> bool
{
    auto slots = std::vector<SlotDefinition>{};
    auto bytes = std::vector<std::uint8_t>{};
    if (!draw::readTargetSlots(json.utf8().get_data(), slots, error) || !draw::writeTargetSlots(slots, bytes, error)) return false;
    out.resize(static_cast<std::int64_t>(bytes.size()));
    std::copy(bytes.begin(), bytes.end(), out.ptrw());
    return true;
}

// The slots of the project's project.lfxsettings. An exported game has them as a block beside it (liberafx_export_plugin.gd); one that runs
// from the editor converts them here, as nothing was exported.
auto projectSlots() -> std::vector<SlotDefinition>
{
    auto slots = std::vector<SlotDefinition>{};
    auto error = std::string{};
    const auto path = static_cast<godot::String>(godot::ProjectSettings::get_singleton()->get_setting(kLbProjectSettingsFileSetting, ""));
    if (!path.is_empty())
    {
        auto block = godot::PackedByteArray{};
        const auto exported = path + godot::String(kLbSlotBlockExtension);
        if (!godot::OS::get_singleton()->has_feature("editor"))
        {
            block = godot::FileAccess::get_file_as_bytes(exported);
            if (block.is_empty()) error = "the exported game has no list of them. Export it with the LIBERA FX plugin enabled";
        }
        else if (const auto text = godot::FileAccess::get_file_as_string(path); text.is_empty()) error = "the file is missing or empty";
        else convert(text, block, error);
        if (error.empty() && readBlock(block, slots, error)) return slots;
        godot::UtilityFunctions::push_error("LIBERA FX: the render target slots of ", path, " (", kLbProjectSettingsFileSetting,
            ") cannot be used, so the default slot is: ", godot::String::utf8(error.c_str()));
    }
    readBlock({}, slots, error);
    return slots;
}

// Under the lock: the project's slots on first use, and their automatic bindings while auto-create is on.
void ensureLoaded(State& value)
{
    if (value.loaded) return;
    value.loaded = true;
    value.definitions = projectSlots();
    if (!value.autoCreate) return;
    for (const auto& slot : value.definitions)
        value.bindings[slot.name] = Binding{slot.format, 1.0f, godot::RID{}, true};
}

auto find(const State& value, const std::string& name) -> const SlotDefinition*
{
    for (const auto& slot : value.definitions)
        if (slot.name == name) return &slot;
    return nullptr;
}

void useSlots(std::vector<SlotDefinition>&& slots)
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    value.loaded = true;
    value.definitions = std::move(slots);
    // The format of an automatic texture is its slot's.
    for (auto binding = value.bindings.begin(); binding != value.bindings.end();)
        binding = !binding->second.automatic && find(value, binding->first) ? std::next(binding) : value.bindings.erase(binding);
    if (value.autoCreate)
        for (const auto& slot : value.definitions)
            if (!value.bindings.count(slot.name)) value.bindings[slot.name] = Binding{slot.format, 1.0f, godot::RID{}, true};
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
    // #125: in a place it bends the effect alone.
    if (slot_ == draw::kLbDistortionSlot && !render_views::warnInPlace(viewport, node, "a Distortion draw") && !screen_values::controllerOf(node))
        screen_values::reportMissing(node);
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
        return slot && slot->name == draw::kLbDistortionSlot && value.bindings.count(name) != 0 && (scenario == 0 || own == 0 || own == scenario);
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
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("set_slot_definitions", "block"), &LiberaRenderTargets::set_slot_definitions);
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("reset_slot_definitions"), &LiberaRenderTargets::reset_slot_definitions);
    godot::ClassDB::bind_static_method(name, godot::D_METHOD("convert_slot_definitions", "json"), &LiberaRenderTargets::convert_slot_definitions);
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

bool LiberaRenderTargets::set_slot_definitions(const godot::PackedByteArray& block)
{
    auto slots = std::vector<SlotDefinition>{};
    auto error = std::string{"The list is empty."};
    if (block.is_empty() || !readBlock(block, slots, error))
    {
        godot::UtilityFunctions::push_error(godot::String("LiberaFX: invalid render target slot definitions: ") + godot::String::utf8(error.c_str()));
        return false;
    }
    useSlots(std::move(slots));
    return true;
}

void LiberaRenderTargets::reset_slot_definitions()
{
    useSlots(projectSlots());
}

godot::PackedByteArray LiberaRenderTargets::convert_slot_definitions(const godot::String& json)
{
    auto block = godot::PackedByteArray{};
    auto error = std::string{};
    if (convert(json, block, error)) return block;
    godot::UtilityFunctions::push_error(godot::String("LiberaFX: invalid render target slot definitions: ") + godot::String::utf8(error.c_str()));
    return {};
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
            if (!value.bindings.count(slot.name)) value.bindings[slot.name] = Binding{slot.format, 1.0f, godot::RID{}, true};
}

bool LiberaRenderTargets::get_auto_create_default_slots()
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    return value.autoCreate;
}

bool LiberaRenderTargets::register_render_target_format(const godot::String& slot, int format, double resolution_scale)
{
    const auto scale = draw::targetSlotScale(resolution_scale);
    if (format < 0 || format > static_cast<int>(Format::RGBA8) || scale == 0) return false;
    const auto name = std::string(slot.utf8().get_data());
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    ensureLoaded(value);
    if (!find(value, name)) return false;
    value.bindings[name] = Binding{static_cast<Format>(format), scale, godot::RID{}, false};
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
    value.bindings[name] = Binding{definition->format, 1.0f, texture, false};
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
