// LiberaFxEffect: the Signals and properties of its package, and what this node gives its Input Properties to start with
// (#424). The Inspector shows them as "properties/<name>", with the package's Initial value as the value to go back to.
#include "LiberaFxGodotAssetOverride.h"
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotGameValue.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include <algorithm>
#include <string>

namespace liberafx::godot_adapter {

static constexpr const char* kLbPrefix = "properties/";

static auto propertyName(const godot::StringName& property) -> String
{
    const auto text = String(property);
    return text.begins_with(kLbPrefix) ? text.substr(String(kLbPrefix).length()) : String{};
}

static auto findSettable(const std::vector<PackageGameIoPort>& ports, const String& name) -> const PackageGameIoPort*
{
    const auto text = std::string(name.utf8().get_data());
    for (const auto& port : ports)
        if (port.settable && port.name == text) return &port;
    return nullptr;
}

// The value as the type that the Inspector edits.
static auto portVariant(const PackageGameIoPort& port, const std::array<double, 16>& lanes) -> godot::Variant
{
    if (port.isBool) return lanes[0] != 0;
    switch (port.width) {
    case 1: return lanes[0];
    case 2: return godot::Vector2(lanes[0], lanes[1]);
    case 3: return godot::Vector3(lanes[0], lanes[1], lanes[2]);
    default: break;
    }
    if (port.isColor) return godot::Color(lanes[0], lanes[1], lanes[2], lanes[3]);
    return godot::Vector4(lanes[0], lanes[1], lanes[2], lanes[3]);
}

const std::vector<PackageGameIoPort>& LiberaFxEffect::packagePorts() const
{
    auto bytes = PackedByteArray{};
    if (package_.is_valid()) bytes = package_->get("package_bytes");
    if (playback_ && !playback_->package.is_empty()) bytes = playback_->package;
    // The array is shared, not copied, so the same address is the same package.
    if (bytes.ptr() == packagePortsOf_.ptr() && bytes.size() == packagePortsOf_.size()) return packagePorts_;
    packagePortsOf_ = bytes;
    packagePorts_.clear();
    auto plan = std::shared_ptr<const host::EffectPlan>{};
    auto problem = std::string{};
    if (!bytes.is_empty() && readPlan(bytes, {bytes.ptr(), static_cast<std::size_t>(bytes.size()), nullptr}, plan, problem) == Result::Ok) {
        packagePorts_ = plan->gameIoPorts();
        if (!playing()) holdPlan(plan); // the play that comes finds it
    }
    return packagePorts_;
}

Array LiberaFxEffect::get_game_io_ports() const
{
    auto ports = Array{};
    if (wrongThread("get_game_io_ports")) return ports;
    for (const auto& port : packagePorts()) {
        auto item = Dictionary{};
        item["name"] = String::utf8(port.name.c_str());
        item["kind"] = static_cast<std::int64_t>(port.kind);
        item["kind_name"] = ioKindName(port.kind);
        item["width"] = static_cast<std::int64_t>(port.width);
        item["is_color"] = port.isColor;
        item["is_bool"] = port.isBool;
        if (port.settable) item["initial_value"] = portVariant(port, port.initial);
        ports.push_back(item);
    }
    return ports;
}

void LiberaFxEffect::_get_property_list(godot::List<godot::PropertyInfo>* list) const
{
    for (const auto& port : packagePorts()) {
        if (!port.settable) continue;
        const auto name = String::utf8(port.name.c_str());
        // Only what this node changes is saved, so the others follow the package.
        const auto usage = godot::PROPERTY_USAGE_EDITOR | (initialProperties_.has(name) ? godot::PROPERTY_USAGE_STORAGE : godot::PROPERTY_USAGE_NONE);
        list->push_back(godot::PropertyInfo(portVariant(port, port.initial).get_type(), kLbPrefix + name, godot::PROPERTY_HINT_NONE, "", usage));
    }
}

bool LiberaFxEffect::_get(const godot::StringName& property, godot::Variant& value) const
{
    const auto name = propertyName(property);
    if (name.is_empty()) return false;
    if (initialProperties_.has(name)) {
        value = initialProperties_[name];
        return true;
    }
    return _property_get_revert(property, value);
}

bool LiberaFxEffect::_set(const godot::StringName& property, const godot::Variant& value)
{
    const auto name = propertyName(property);
    if (name.is_empty()) return false;
    // The value to go back to: this node follows the package again. A scene that loads may set a value before the package.
    auto initial = godot::Variant{};
    const auto same = _property_get_revert(property, initial) && initial == value;
    return (same ? clear_initial_property(name) : set_initial_property(name, value)) == code(Result::Ok);
}

bool LiberaFxEffect::_property_can_revert(const godot::StringName& property) const
{
    const auto name = propertyName(property);
    return !name.is_empty() && initialProperties_.has(name) && findSettable(packagePorts(), name);
}

bool LiberaFxEffect::_property_get_revert(const godot::StringName& property, godot::Variant& value) const
{
    const auto* port = findSettable(packagePorts(), propertyName(property));
    if (!port) return false;
    value = portVariant(*port, port->initial);
    return true;
}

int LiberaFxEffect::set_initial_property(const String& name, const godot::Variant& value)
{
    if (wrongThread("set_initial_property")) return code(Result::Busy);
    auto given = GameValue{};
    if (!readGameValue(value, given) || given.width > 4) return code(Result::InvalidValueType);
    // Without a package the value waits for one.
    if (const auto& ports = packagePorts(); !ports.empty()) {
        const auto* port = findSettable(ports, name);
        if (!port) return code(Result::NodeNotFound);
        if (port->width != given.width) return code(Result::InvalidValueType);
    }
    if (playing()) {
        const auto result = playing()->setStartGameProperty(name.utf8().get_data(), given.lanes.data(), given.width);
        if (result != Result::Ok) return code(result);
    }
    const auto added = !initialProperties_.has(name);
    initialProperties_[name] = value;
    if (added) notify_property_list_changed();
    return code(Result::Ok);
}

int LiberaFxEffect::clear_initial_property(const String& name)
{
    if (wrongThread("clear_initial_property")) return code(Result::Busy);
    if (!initialProperties_.has(name)) return code(Result::Ok);
    initialProperties_.erase(name);
    if (playing())
        static_cast<void>(playing()->setStartGameProperty(name.utf8().get_data(), nullptr, 0));
    notify_property_list_changed();
    return code(Result::Ok);
}

// A value for a property that this package does not have, or has with another type, waits for a package that does.
void LiberaFxEffect::applyInitialProperties(SpawnableHost& host) const
{
    const auto names = initialProperties_.keys();
    for (auto index = 0; index < names.size(); ++index) {
        const auto name = static_cast<String>(names[index]);
        auto given = GameValue{};
        if (readGameValue(initialProperties_[name], given))
            static_cast<void>(host.setStartGameProperty(name.utf8().get_data(), given.lanes.data(), given.width));
    }
}

} // namespace liberafx::godot_adapter
