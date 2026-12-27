// #290 (docs/design/game-api.md §11): what the game gave the Input Properties. The values belong to the node, not to one play:
// they wait for play(), and stay until clear_property().
#include "LiberaFxGodotGameValue.h"
#include "LiberaFxGodotPlayer.h"
#include "liberafx/engine/Live/LbLiveGame.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace liberafx::godot_adapter {

std::optional<SpatialValueKind> spatialKindOf(const NamedIoPort* port)
{
    if (port && port->width == 16) return SpatialValueKind::Transform;
    if (port && port->width == 3 && port->isWorld) return SpatialValueKind::Position;
    return std::nullopt;
}

static auto give(SpawnableHost& host, const GameName& name, const GameValue& value, int kind) -> Result
{
    if (kind < 0 && value.spatial)
        if (const auto declared = spatialKindOf(host.gameValuePort(name.id))) kind = static_cast<int>(*declared);
    return kind >= 0
        ? host.setGameSpatialProperty(name.id, static_cast<SpatialValueKind>(kind), value.lanes.data(), value.width)
        : host.setGameProperty(name.id, value.lanes.data(), value.width);
}

static auto typeName(std::size_t width, bool isBool, bool isColor) -> String
{
    if (isBool) return "bool";
    if (isColor) return "Color";
    return width == 1 ? String("float") : width == 16 ? String("Transform3D") : "Vector" + String::num_uint64(width);
}

static auto fits(const std::vector<PackageGameIoPort>& ports, const GameName& name, std::size_t width, String& problem) -> Result
{
    const auto port = std::find_if(ports.begin(), ports.end(), [&](const auto& item) {
        return !item.signalValue && item.kind == static_cast<std::uint8_t>(NamedIoKind::InputProperty) && NameId(std::string_view(item.name)) == name.id;
    });
    problem = "The effect has no Input Property " + name.shown() + ".";
    if (port == ports.end()) return Result::NodeNotFound;
    problem = "The Input Property " + String::utf8(port->name.c_str()) + " is a " + typeName(port->width, port->isBool, port->isColor) + ", and the value is a " +
        typeName(width, false, false) + ".";
    return port->width == width ? Result::Ok : Result::InvalidValueType;
}

int LiberaFxEffect::refuseProperty(Result result, const String& problem) const
{
    godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), ": ", problem);
    return code(result);
}

// Without a package the value waits for one.
int LiberaFxEffect::keepGameValue(const GameName& name, const GameValue& value, int kind)
{
    if (playback_ && playback_->packageHost) {
        if (const auto result = give(*playback_->packageHost, name, value, kind); result != Result::Ok) return code(result);
    } else {
        const auto finite = std::all_of(value.lanes.begin(), value.lanes.begin() + value.width, [](double lane) { return std::isfinite(lane); });
        if (!name.id || !finite || (value.width != 16 && (value.width < 1 || value.width > 4)))
            return refuseProperty(Result::InvalidArgument, "A property needs a name and 1, 2, 3, 4 or 16 finite numbers.");
        auto problem = String{};
        if (const auto& ports = packagePorts(); !ports.empty())
            if (const auto result = fits(ports, name, value.width, problem); result != Result::Ok) return refuseProperty(result, problem);
    }
    auto item = std::find_if(gameValues_.begin(), gameValues_.end(), [&](const auto& entry) { return entry.name.id == name.id; });
    if (item == gameValues_.end()) item = gameValues_.insert(gameValues_.end(), KeptValue{name});
    if (item->name.text.is_empty()) item->name.text = name.text; // for the log
    item->value = value;
    item->kind = kind;
    item->toldOf = 0;
    return code(Result::Ok);
}

int LiberaFxEffect::setProperty(const GameName& name, const godot::Variant& value)
{
    if (wrongThread("set_property")) return code(Result::Busy);
    auto given = GameValue{};
    return readGameValue(value, given) ? keepGameValue(name, given, -1) : code(Result::InvalidValueType);
}

int LiberaFxEffect::setPropertySpatial(const GameName& name, int kind, const PackedFloat64Array& values)
{
    if (wrongThread("set_property_spatial")) return code(Result::Busy);
    if (kind < 0 || !validSpatialWidth(static_cast<SpatialValueKind>(kind), static_cast<std::size_t>(values.size()))) return code(Result::InvalidArgument);
    auto given = GameValue{};
    given.width = static_cast<std::size_t>(values.size());
    for (auto index = 0; index < values.size(); ++index) given.lanes[index] = values[index];
    return keepGameValue(name, given, kind);
}

// What a script action answers belongs to this play only.
bool LiberaFxEffect::giveScriptResult(const String& name, const godot::Variant& result)
{
    auto given = GameValue{};
    return playback_ && playback_->packageHost && readGameValue(result, given) && give(*playback_->packageHost, name, given, -1) == Result::Ok;
}

int LiberaFxEffect::clearProperty(const GameName& name)
{
    if (wrongThread("clear_property")) return code(Result::Busy);
    const auto kept = std::find_if(gameValues_.begin(), gameValues_.end(), [&](const auto& entry) { return entry.name.id == name.id; });
    const auto removed = kept != gameValues_.end();
    if (removed) gameValues_.erase(kept);
    if (playback_ && playback_->packageHost) return code(playback_->packageHost->clearGameProperty(name.id));
    auto problem = String{};
    const auto& ports = packagePorts();
    if (removed || ports.empty() || fits(ports, name, 0, problem) != Result::NodeNotFound) return code(Result::Ok);
    return refuseProperty(Result::NodeNotFound, problem);
}

int LiberaFxEffect::clear_properties()
{
    if (wrongThread("clear_properties")) return code(Result::Busy);
    if (playback_ && playback_->packageHost)
        for (const auto& item : gameValues_) static_cast<void>(playback_->packageHost->clearGameProperty(item.name.id));
    gameValues_.clear();
    return code(Result::Ok);
}

// Before the first step, so what is born at time 0 has them.
void LiberaFxEffect::applyGameValues(SpawnableHost& host, const std::uint8_t* package, std::size_t count)
{
    if (gameValues_.empty()) return;
    auto ports = std::vector<PackageGameIoPort>{};
    static_cast<void>(readPackageGameIo(package, count, ports));
    const auto played = package_.is_valid() ? static_cast<std::uint64_t>(package_->get_instance_id()) : 1u;
    for (auto& item : gameValues_) {
        auto problem = String{};
        if (fits(ports, item.name, item.value.width, problem) == Result::Ok) {
            const auto result = give(host, item.name, item.value, item.kind);
            if (result == Result::Ok) continue;
            problem = "Setting the property " + item.name.shown() + " failed: " + liberafx::host::resultName(result).c_str() + ".";
        }
        if (std::exchange(item.toldOf, played) == played) continue;
        godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), ": ", problem, " The value waits for a package that takes it.");
    }
}

} // namespace liberafx::godot_adapter
