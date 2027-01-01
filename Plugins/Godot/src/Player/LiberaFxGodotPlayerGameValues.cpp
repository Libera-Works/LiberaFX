// #290 (docs/design/game-api.md §11): what the game gave the Input Properties. The values belong to the node, not to one play:
// they wait for play(), and stay until clear_property().
#include "LiberaFxGodotGameValue.h"
#include "LiberaFxGodotPlayer.h"
#include <algorithm>
#include <optional>
#include <string>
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

// The call as Core looks at it. text: of the name, which has to live as long.
static auto gameCall(GameCallKind kind, const GameName& name, const godot::CharString& text, const GameValue* value, int space) -> GameCall
{
    auto call = GameCall{kind, name.id, text.get_data(), value ? value->lanes.data() : nullptr, value ? value->width : 0, {}};
    if (space >= 0) call.space = static_cast<SpatialValueKind>(space);
    return call;
}

// The node and its effect, for the log.
String LiberaFxEffect::shownName() const
{
    const auto effect = package_.is_valid() ? package_->get_path().get_file() : String{};
    return effect.is_empty() ? String(get_name()) : String(get_name()) + " (" + effect + ")";
}

int LiberaFxEffect::refused(GameCallKind kind, const GameName& name, const GameValue* value, int space, Result why)
{
    if (isGameCallMistake(why) && player().firstMistake(kind, name.id, why))
        godot::UtilityFunctions::push_warning("LIBERA FX ", shownName(), ": ",
            String::utf8(gameCallProblem(packagePorts(), gameCall(kind, name, name.text.utf8(), value, space), why).c_str()));
    return code(why);
}

// Without a package the value waits for one.
int LiberaFxEffect::keepGameValue(const GameName& name, const GameValue& value, int kind)
{
    const auto result = playing() ? give(*playing(), name, value, kind)
        : checkGameCall(packagePorts(), gameCall(GameCallKind::SetProperty, name, {}, &value, kind));
    if (result != Result::Ok) return refused(GameCallKind::SetProperty, name, &value, kind, result);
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
    return readGameValue(value, given) ? keepGameValue(name, given, -1) : refused(GameCallKind::SetProperty, name, nullptr, -1, Result::InvalidValueType);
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
    return playing() && readGameValue(result, given) && give(*playing(), name, given, -1) == Result::Ok;
}

int LiberaFxEffect::clearProperty(const GameName& name)
{
    if (wrongThread("clear_property")) return code(Result::Busy);
    const auto kept = std::find_if(gameValues_.begin(), gameValues_.end(), [&](const auto& entry) { return entry.name.id == name.id; });
    const auto removed = kept != gameValues_.end();
    if (removed) gameValues_.erase(kept);
    const auto result = playing() ? playing()->clearGameProperty(name.id)
        : removed ? Result::Ok : checkGameCall(packagePorts(), gameCall(GameCallKind::ClearProperty, name, {}, nullptr, -1));
    return result == Result::Ok ? code(result) : refused(GameCallKind::ClearProperty, name, nullptr, -1, result);
}

int LiberaFxEffect::clear_properties()
{
    if (wrongThread("clear_properties")) return code(Result::Busy);
    if (playing())
        for (const auto& item : gameValues_) static_cast<void>(playing()->clearGameProperty(item.name.id));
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
        const auto result = give(host, item.name, item.value, item.kind);
        if (result == Result::Ok || std::exchange(item.toldOf, played) == played) continue;
        godot::UtilityFunctions::push_warning("LIBERA FX ", shownName(), ": ", String::utf8(gameCallProblem(ports,
            gameCall(GameCallKind::SetProperty, item.name, item.name.text.utf8(), &item.value, item.kind), result).c_str()),
            " The value waits for a package that takes it.");
    }
}

} // namespace liberafx::godot_adapter
