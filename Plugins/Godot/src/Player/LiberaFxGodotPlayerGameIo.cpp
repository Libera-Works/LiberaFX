// LiberaFxEffect game IO: properties, signals, script actions, events and termination.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotGameIoEvent.h"
#include "LiberaFxGodotGlobals.h"
#include "LiberaFxGodotGameValue.h"
#include "LiberaFxGodotViewPlaceNames.h"
#include "liberafx/engine/Math/LbNameId.h"
#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace liberafx::godot_adapter {

bool readGameValue(const godot::Variant& value, GameValue& out)
{
    const auto put = [&out](std::initializer_list<double> lanes) {
        std::copy(lanes.begin(), lanes.end(), out.lanes.begin());
        out.width = lanes.size();
        return true;
    };
    switch (value.get_type()) {
    case godot::Variant::BOOL: return put({static_cast<bool>(value) ? 1.0 : 0.0});
    case godot::Variant::INT:
    case godot::Variant::FLOAT: return put({static_cast<double>(value)});
    case godot::Variant::VECTOR2: { const auto v = static_cast<godot::Vector2>(value); return put({v.x, v.y}); }
    case godot::Variant::VECTOR3: {
        const auto v = static_cast<godot::Vector3>(value);
        out.spatial = true;
        return put({v.x, v.y, v.z});
    }
    case godot::Variant::VECTOR4: { const auto v = static_cast<godot::Vector4>(value); return put({v.x, v.y, v.z, v.w}); }
    case godot::Variant::COLOR: { const auto v = static_cast<godot::Color>(value); return put({v.r, v.g, v.b, v.a}); }
    case godot::Variant::TRANSFORM3D: {
        const auto rows = hostTransform(static_cast<godot::Transform3D>(value));
        std::copy(rows.begin(), rows.end(), out.lanes.begin());
        out.width = rows.size();
        out.spatial = true;
        return true;
    }
    case godot::Variant::ARRAY:
    case godot::Variant::PACKED_FLOAT32_ARRAY:
    case godot::Variant::PACKED_FLOAT64_ARRAY: {
        const auto numbers = static_cast<PackedFloat64Array>(value);
        if (numbers.is_empty() || numbers.size() > 16) return false;
        for (auto index = 0; index < numbers.size(); ++index) out.lanes[index] = numbers[index];
        out.width = static_cast<std::size_t>(numbers.size());
        return true;
    }
    default: return false;
    }
}

// #125: only an effect that asks for it, with an Input Property of two numbers and this name.
void LiberaFxEffect::applyPlaceSize(SpawnableHost& host) const
{
    if (placeView_.is_empty()) return;
    const auto* port = host.gameValuePort(view_place_names::kLbPlaceSize);
    const double size[] = {placeSize_.x, placeSize_.y};
    if (port && port->kind == NamedIoKind::InputProperty && port->width == 2)
        static_cast<void>(host.setGameProperty(view_place_names::kLbPlaceSize, size, 2));
}

void LiberaFxEffect::set_place_size(const godot::Vector2& metres)
{
    placeSize_ = metres;
    if (playing()) applyPlaceSize(*playing());
}

godot::Variant LiberaFxEffect::getProperty(const GameName& name) const
{
    const auto* host = wrongThread("get_property") ? nullptr : valueHost();
    if (!host) return {};
    auto values = std::array<double, 16>{};
    auto width = std::uint8_t{};
    if (host->gameProperty(name.id, values.data(), width) != Result::Ok) return {};
    const auto* port = host->gameValuePort(name.id);
    return propertyVariant(values, width, port && port->isColor, port && port->isWorld, coordinateBasis_);
}

// A value of the effect as the type a script expects: a place or a Matrix in Godot's coordinates, the rest as it is.
godot::Variant LiberaFxEffect::propertyVariant(std::array<double, 16> values, std::uint8_t width, bool isColor, bool isWorld,
    const CoordinateBasis& basis)
{
    const auto spatial = width == 16 || (width == 3 && isWorld);
    if (spatial && convertCoordinates(basis, width == 16 ? SpatialValueKind::Transform : SpatialValueKind::Position, true,
        values.data(), width, values.data()) != Result::Ok) return {};
    switch (width) {
    case 1: return values[0];
    case 2: return godot::Vector2(values[0], values[1]);
    case 3: return godot::Vector3(values[0], values[1], values[2]);
    case 4:
        if (isColor) return godot::Color(values[0], values[1], values[2], values[3]);
        return godot::Vector4(values[0], values[1], values[2], values[3]);
    case 16:
        return godot::Transform3D(godot::Basis(values[0], values[1], values[2], values[4], values[5], values[6], values[8],
            values[9], values[10]), godot::Vector3(values[3], values[7], values[11]));
    default: return {};
    }
}

int LiberaFxEffect::sendSignal(const GameName& name, const godot::Variant& value)
{
    if (wrongThread("send_signal")) return code(Result::Busy);
    if (!playing()) return code(Result::NotReady);
    auto& host = *playing();
    const auto brings = value.get_type() != godot::Variant::NIL;
    auto given = GameValue{};
    if (brings && !readGameValue(value, given)) return refused(GameCallKind::SendSignal, name, nullptr, -1, Result::InvalidValueType);
    const auto kind = given.spatial ? spatialKindOf(host.gameValuePort(name.id)) : std::nullopt;
    const auto result = !brings ? host.fireGameSignal(name.id)
        : kind ? host.fireGameSpatialSignal(name.id, *kind, given.lanes.data(), given.width)
        : host.fireGameSignal(name.id, given.lanes.data(), given.width);
    return result == Result::Ok ? tickToItsEnd(result) : refused(GameCallKind::SendSignal, name, brings ? &given : nullptr, kind ? static_cast<int>(*kind) : -1, result);
}

int LiberaFxEffect::sendSignalSpatial(const GameName& name, int kind, const PackedFloat64Array& values)
{
    if (wrongThread("send_signal_spatial")) return code(Result::Busy);
    if (!playing()) return code(Result::NotReady);
    if (kind < 0 || !hostSpatialKind(static_cast<SpatialValueKind>(kind))) return code(Result::InvalidArgument);
    auto given = GameValue{};
    if (!readGameValue(values, given)) return code(Result::InvalidValueType);
    const auto result = playing()->fireGameSpatialSignal(name.id, static_cast<SpatialValueKind>(kind), given.lanes.data(), given.width);
    return result == Result::Ok ? tickToItsEnd(result) : refused(GameCallKind::SendSignal, name, &given, kind, result);
}

std::int64_t LiberaFxEffect::get_instance_target(const String& containerId, std::int64_t instanceId) const
{
    auto target = SpawnableDebugTarget{};
    return instanceTarget(containerId, instanceId, target) ? static_cast<std::int64_t>(target.hostGeneration) : 0;
}

PackedFloat64Array LiberaFxEffect::getInstanceProperty(const String& containerId, std::int64_t instanceId,
    const GameName& name) const
{
    auto out = PackedFloat64Array{};
    auto target = SpawnableDebugTarget{};
    auto values = std::array<double, 16>{};
    auto width = std::uint8_t{};
    if (!instanceTarget(containerId, instanceId, target) ||
        playing()->instanceProperty(target, name.id, values.data(), width) != Result::Ok) return out;
    out.resize(width);
    for (auto lane = 0u; lane < width; ++lane) out.set(lane, values[lane]);
    return out;
}

bool LiberaFxEffect::instanceTarget(const String& containerId, std::int64_t instanceId, SpawnableDebugTarget& out) const
{
    if (!Thread::is_main_thread() || !playing()) return false;
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return false;
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    return playing()->debugTarget(scope, out) == Result::Ok;
}

int LiberaFxEffect::force_terminate_child(const String& containerId, std::int64_t instanceId)
{
    if (wrongThread("force_terminate_child")) return code(Result::Busy);
    if (!playing()) return code(Result::NotReady);
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return code(Result::InvalidArgument);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    const auto result = playing()->forceTerminate(scope);
    if (result == Result::Ok) LiberaFxGlobals::get_singleton()->applyScopes(player_.get()); // the instances that went with it
    return code(result);
}

int LiberaFxEffect::fireInstanceSignal(const String& containerId, std::int64_t instanceId, const GameName& name)
{
    if (wrongThread("fire_instance_signal")) return code(Result::Busy);
    if (!playing()) return code(Result::NotReady);
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return code(Result::InvalidArgument);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    auto target = SpawnableDebugTarget{};
    const auto found = playing()->debugTarget(scope, target);
    if (found != Result::Ok) return code(found);
    return tickToItsEnd(playing()->fireInstanceSignal(target, name.id));
}

int LiberaFxEffect::fireInstanceSignalValue(const String& containerId, std::int64_t instanceId,
    const GameName& name, const PackedFloat64Array& values, int kind)
{
    if (wrongThread("fire_instance_signal_value")) return code(Result::Busy);
    if (!playing()) return code(Result::NotReady);
    if (kind < -1 || (kind >= 0 && !hostSpatialKind(static_cast<SpatialValueKind>(kind)))) return code(Result::InvalidArgument);
    if (values.size() < 1 || values.size() > 16) return code(Result::InvalidValueType);
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return code(Result::InvalidArgument);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    auto target = SpawnableDebugTarget{};
    const auto found = playing()->debugTarget(scope, target);
    if (found != Result::Ok) return code(found);
    auto lanes = std::array<double, 16>{};
    for (auto i = 0; i < values.size(); i++) lanes[i] = values[i];
    return tickToItsEnd(playing()->fireInstanceSignal(target, name.id, lanes.data(),
        static_cast<std::size_t>(values.size()), kind));
}

bool LiberaFxEffect::bind_script_action(const String& signalName, const godot::Callable& handler, const String& resultProperty)
{
    if (wrongThread("bind_script_action") || !isScriptAction(signalName) ||
        !isScriptPortName(signalName) || !handler.is_valid() || handler.get_argument_count() != 1 ||
        (!resultProperty.is_empty() && !isScriptPortName(resultProperty)) || scriptActions_.has(signalName))
    {
        return false;
    }
    auto action = Array{};
    action.push_back(handler);
    action.push_back(resultProperty);
    scriptActions_[signalName] = action;
    return true;
}

int LiberaFxEffect::dispatch_signal(const String& nodeId)
{
    if (wrongThread("dispatch_signal")) return code(Result::Busy);
    if (!playing()) {
        return code(Result::NotReady);
    }
    auto id = std::array<std::uint8_t, 16>{};
    if (!parse_node_id(nodeId, id)) {
        return code(Result::InvalidArgument);
    }
    return code(playing()->dispatchSignal(id.data()));
}

int LiberaFxEffect::apply_parameter_delta(const PackedByteArray& jsonUtf8)
{
    if (wrongThread("apply_parameter_delta")) return code(Result::Busy);
    if (!playing()) {
        return code(Result::NotReady);
    }
    if (jsonUtf8.is_empty()) {
        return code(Result::InvalidArgument);
    }
    return code(liberafx::host::applyParameterDeltaJson(
        *playing(), reinterpret_cast<const char*>(jsonUtf8.ptr()),
        static_cast<std::size_t>(jsonUtf8.size())));
}

String LiberaFxEffect::ioKindName(std::uint8_t kind)
{
    switch (static_cast<NamedIoKind>(kind)) {
    case NamedIoKind::InputProperty: return "input_property";
    case NamedIoKind::InputSignal: return "input_signal";
    case NamedIoKind::OutputProperty: return "output_property";
    case NamedIoKind::OutputSignal: return "output_signal";
    case NamedIoKind::OwnerMatrix: return "owner_matrix";
    }
    return "unknown";
}

bool LiberaFxEffect::isScriptPortName(const String& name)
{
    if (name.is_empty() || name[0] == U' ' || name[name.length() - 1] == U' ' ||
        name.utf8().length() > 128)
    {
        return false;
    }
    for (auto index = std::int64_t{}; index < name.length(); ++index)
    {
        const auto character = name[index];
        if (character < 0x20 || (character >= 0x7f && character <= 0x9f))
        {
            return false;
        }
    }
    return !name.strip_edges().is_empty();
}

bool LiberaFxEffect::invokeScriptAction(const String& name, const Ref<LiberaFxGameIoEvent>& event, std::uint32_t play)
{
    if (!scriptActions_.has(name))
    {
        godot::UtilityFunctions::push_warning(String("No LIBERA FX script action is bound to ") + name);
        return true;
    }
    const auto action = static_cast<Array>(scriptActions_[name]);
    const auto handler = static_cast<godot::Callable>(action[0]);
    const auto resultProperty = static_cast<String>(action[1]);
    if (!handler.is_valid())
    {
        godot::UtilityFunctions::push_warning(String("Invalid LIBERA FX script action: ") + name);
        return true;
    }
    const auto self = static_cast<std::uint64_t>(get_instance_id());
    const auto result = handler.call(event);
    if (!alive(self)) return false;
    if (!playing() || play != player_->playNumber()) return true;
    if (resultProperty.is_empty()) return true;
    if (result.get_type() != godot::Variant::PACKED_FLOAT64_ARRAY ||
        !giveScriptResult(resultProperty, result))
    {
        godot::UtilityFunctions::push_warning(String("Invalid LIBERA FX script action result: ") + name);
    }
    return true;
}

// #593: the text of a name of an effect or of the project's globals, made once: a String is shared, so an event copies nothing.
// Main thread. Never destroyed: at the end of the process the engine is gone before it.
String LiberaFxEffect::nameText(const char* utf8)
{
    static auto& texts = *new std::unordered_map<NameId, std::pair<std::string, String>>();
    const auto name = std::string_view(utf8);
    auto& known = texts[NameId(name)];
    if (known.first == name && !name.empty()) return known.second;
    auto text = String::utf8(utf8);
    if (known.first.empty()) known = {std::string(name), text}; // another name with the same number keeps its place
    return text;
}

void LiberaFxEffect::tellGameIo(const StageEvent& told)
{
    const auto self = static_cast<std::uint64_t>(get_instance_id());
    const auto& event = *told.signal;
    const auto& host = *told.host;
    const auto& ports = host.package().gameIoPorts;
    auto scoped = event.identity.instanceId != 0;
    for (auto index = 0u; index < 16; ++index) scoped = scoped || event.identity.containerId[index] != 0;
    // Never reinterpret a child scope's port index as a root index.
    auto* portText = static_cast<const char*>(nullptr);
    if (scoped ? host.instancePortName(event.identity.containerId, event.portIndex, portText) != Result::Ok || !portText
               : event.portIndex >= ports.size()) return;
    if (!scoped) portText = ports[event.portIndex].name.c_str();
    const auto portName = nameText(portText);
    auto values = PackedFloat64Array{};
    values.resize(event.width);
    for (auto index = 0u; index < event.width; ++index) values.set(index, event.values[index]);
    // #290: where an Output Signal was sent, in world coordinates.
    double place[3]{};
    auto position = godot::Vector3{};
    if (convertCoordinates(host.coordinateBasis(), SpatialValueKind::Position, true, event.position, 3, place) == Result::Ok)
        position = godot::Vector3(static_cast<godot::real_t>(place[0]), static_cast<godot::real_t>(place[1]),
            static_cast<godot::real_t>(place[2]));
    auto item = Ref<LiberaFxGameIoEvent>(memnew(LiberaFxGameIoEvent));
    item->assign({portName, ioKindName(static_cast<std::uint8_t>(event.kind)), uuidString(event.identity.containerId),
        String::num_uint64(event.identity.instanceId), static_cast<std::int64_t>(event.kind), values, event.isColor, position,
        static_cast<std::int64_t>(NameId(portText).value)});
    item->setPlay(event.effect, event.instance);
    auto* globals = LiberaFxGlobals::get_singleton();
    globals->setEventBasis(host.coordinateBasis());
    const auto isSignal = told.kind == StageEventKind::Signal;
    item->setSource(self, isSignal ? globals->delivery() : 0);
    if (isSignal) {
        // Each one hears this event, also when one before it has stopped the effect; Core drops what waits behind it.
        if (!scoped && isScriptAction(portName) && !invokeScriptAction(portName, item, told.play)) return;
        if (!signalBindings_.empty() && !callSignalBindings(portName, item)) return;
    }
    emit_signal(isSignal ? "signal_received" : "property_changed", item);
}

} // namespace liberafx::godot_adapter
