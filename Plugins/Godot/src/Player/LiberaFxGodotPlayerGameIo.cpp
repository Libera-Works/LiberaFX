// LiberaFxEffect game IO: properties, signals, script actions, events and termination.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotGameIoEvent.h"
#include "LiberaFxGodotGameValue.h"
#include "LiberaFxGodotViewPlaceNames.h"
#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <vector>

namespace liberafx::godot_adapter {

int LiberaFxEffect::set_property_spatial(const String& name, int kind, const PackedFloat64Array& values)
{
    if (wrongThread("set_property_spatial")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (kind < 0 || !validSpatialWidth(static_cast<SpatialValueKind>(kind), static_cast<std::size_t>(values.size()))) return code(Result::InvalidArgument);
    auto source = std::array<double, 16>{};
    for (auto i = 0; i < values.size(); i++) source[i] = values[i];
    return code(playback_->packageHost->setGameSpatialProperty(name.utf8().get_data(),
        static_cast<SpatialValueKind>(kind), source.data(), static_cast<std::size_t>(values.size())));
}

Dictionary LiberaFxEffect::pop_scoped_cpu_particle_event(const String& containerId, std::int64_t instanceId)
{
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id))
    {
        return {};
    }
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    return popCpuParticleEvent(scope);
}

Dictionary LiberaFxEffect::popCpuParticleEvent(const SpawnableScope& scope)
{
    auto out = Dictionary{};
    if (wrongThread("pop_cpu_particle_event")) {
        return out;
    }
    auto* host = valueHost();
    if (!host) {
        return out;
    }
    auto event = CpuParticleEvent{};
    if (!host->popCpuParticleEvent(scope, event)) {
        return out;
    }
    auto values = PackedFloat64Array{};
    for (auto index = std::uint32_t{}; index < event.width; ++index) {
        values.append(event.values[index]);
    }
    out["system_id"] = uuidString(event.systemId);
    out["node_id"] = uuidString(event.nodeId);
    out["particle_id"] = String::num_uint64(event.particleId);
    out["time"] = event.time;
    out["values"] = values;
    out["kind"] = static_cast<std::int64_t>(event.kind);
    out["width"] = static_cast<std::int64_t>(event.width);
    return out;
}

Array LiberaFxEffect::get_game_io_ports() const
{
    auto ports = Array{};
    const auto* host = wrongThread("get_game_io_ports") ? nullptr : valueHost();
    if (!host) {
        return ports;
    }
    for (const auto& port : host->package().gameIoPorts) {
        auto item = Dictionary{};
        item["name"] = String::utf8(port.name.c_str());
        item["kind"] = static_cast<std::int64_t>(port.kind);
        item["kind_name"] = ioKindName(port.kind);
        item["width"] = static_cast<std::int64_t>(port.width);
        item["is_color"] = port.isColor;
        ports.push_back(item);
    }
    return ports;
}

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

// The declared kind of a port's value: a World Position, a Matrix, or numbers without coordinates.
static auto spatialKindOf(const NamedIoPort* port) -> std::optional<SpatialValueKind>
{
    if (port && port->width == 16) return SpatialValueKind::Transform;
    if (port && port->width == 3 && port->isWorld) return SpatialValueKind::Position;
    return std::nullopt;
}

int LiberaFxEffect::set_property(const String& name, const godot::Variant& value)
{
    if (wrongThread("set_property")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) return code(Result::NotReady);
    auto given = GameValue{};
    if (!readGameValue(value, given)) return code(Result::InvalidValueType);
    auto& host = *playback_->packageHost;
    const auto utf8Name = name.utf8();
    const auto kind = spatialKindOf(host.gameValuePort(utf8Name.get_data()));
    return code(given.spatial && kind
        ? host.setGameSpatialProperty(utf8Name.get_data(), *kind, given.lanes.data(), given.width)
        : host.setGameProperty(utf8Name.get_data(), given.lanes.data(), given.width));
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
    if (playback_ && playback_->packageHost) applyPlaceSize(*playback_->packageHost);
}

godot::Variant LiberaFxEffect::get_property(const String& name) const
{
    const auto* host = wrongThread("get_property") ? nullptr : valueHost();
    if (!host) return {};
    const auto utf8Name = name.utf8();
    auto values = std::array<double, 16>{};
    auto width = std::uint8_t{};
    if (host->gameProperty(utf8Name.get_data(), values.data(), width) != Result::Ok) return {};
    const auto* port = host->gameValuePort(utf8Name.get_data());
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

int LiberaFxEffect::clear_property(const String& name)
{
    if (wrongThread("clear_property")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) return code(Result::NotReady);
    return code(playback_->packageHost->clearGameProperty(name.utf8().get_data()));
}

int LiberaFxEffect::send_signal(const String& name, const godot::Variant& value)
{
    if (wrongThread("send_signal")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (dispatchingScriptAction_) return code(Result::Busy);
    auto& host = *playback_->packageHost;
    const auto utf8Name = name.utf8();
    if (value.get_type() == godot::Variant::NIL) return code(host.fireGameSignal(utf8Name.get_data()));
    auto given = GameValue{};
    if (!readGameValue(value, given)) return code(Result::InvalidValueType);
    const auto kind = spatialKindOf(host.gameValuePort(utf8Name.get_data()));
    return code(given.spatial && kind
        ? host.fireGameSpatialSignal(utf8Name.get_data(), *kind, given.lanes.data(), given.width)
        : host.fireGameSignal(utf8Name.get_data(), given.lanes.data(), given.width));
}

int LiberaFxEffect::send_signal_spatial(const String& name, int kind, const PackedFloat64Array& values)
{
    if (wrongThread("send_signal_spatial")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (dispatchingScriptAction_) return code(Result::Busy);
    if (kind < 0 || !hostSpatialKind(static_cast<SpatialValueKind>(kind))) return code(Result::InvalidArgument);
    auto given = GameValue{};
    if (!readGameValue(values, given)) return code(Result::InvalidValueType);
    return code(playback_->packageHost->fireGameSpatialSignal(name.utf8().get_data(), static_cast<SpatialValueKind>(kind),
        given.lanes.data(), given.width));
}

std::int64_t LiberaFxEffect::get_instance_target(const String& containerId, std::int64_t instanceId) const
{
    auto target = SpawnableDebugTarget{};
    return instanceTarget(containerId, instanceId, target) ? static_cast<std::int64_t>(target.hostGeneration) : 0;
}

PackedFloat64Array LiberaFxEffect::get_instance_property(const String& containerId, std::int64_t instanceId,
    const String& name) const
{
    auto out = PackedFloat64Array{};
    auto target = SpawnableDebugTarget{};
    auto values = std::array<double, 16>{};
    auto width = std::uint8_t{};
    if (!instanceTarget(containerId, instanceId, target) ||
        playback_->packageHost->instanceProperty(target, name.utf8().get_data(), values.data(), width) != Result::Ok) return out;
    out.resize(width);
    for (auto lane = 0u; lane < width; ++lane) out.set(lane, values[lane]);
    return out;
}

bool LiberaFxEffect::instanceTarget(const String& containerId, std::int64_t instanceId, SpawnableDebugTarget& out) const
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return false;
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return false;
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    return playback_->packageHost->debugTarget(scope, out) == Result::Ok;
}

int LiberaFxEffect::force_terminate_child(const String& containerId, std::int64_t instanceId)
{
    if (wrongThread("force_terminate_child")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) return code(Result::NotReady);
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return code(Result::InvalidArgument);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    const auto result = playback_->packageHost->forceTerminate(scope);
    if (result == Result::Ok && !pendingEvents_.empty() && playback_->renderer) {
        // Inside a delivery: forcing takes back what the instances have sent, here as in Core's own queue.
        // This one always: Core has no event for an instance that has ended already.
        auto forced = std::vector<NamedIoIdentity>{};
        auto& named = forced.emplace_back();
        std::memcpy(named.containerId, id.data(), id.size());
        named.instanceId = static_cast<std::uint64_t>(instanceId);
        // Core says which instances went with it; the renderer reads the same events and lets go of their nodes.
        const auto read = playback_->renderer->drainEvents(*playback_->packageHost, playback_->gpu.get(), gpuError_, &forced);
        if (read != Result::Ok) {
            release(STATE_FAILED);
            godot::UtilityFunctions::push_error("LIBERA FX ", get_name(), " stops: ", gpuError_);
            return code(read);
        }
        const auto takenBack = [&forced](const NamedIoEvent& event) {
            return std::any_of(forced.begin(), forced.end(), [&event](const NamedIoIdentity& item) {
                return item.instanceId == event.identity.instanceId &&
                    std::memcmp(item.containerId, event.identity.containerId, sizeof(item.containerId)) == 0;
            });
        };
        pendingEvents_.erase(std::remove_if(pendingEvents_.begin(), pendingEvents_.end(), takenBack), pendingEvents_.end());
    }
    return code(result);
}

int LiberaFxEffect::fire_instance_signal(const String& containerId, std::int64_t instanceId, const String& name)
{
    if (wrongThread("fire_instance_signal")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (dispatchingScriptAction_) return code(Result::Busy);
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return code(Result::InvalidArgument);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    auto target = SpawnableDebugTarget{};
    const auto found = playback_->packageHost->debugTarget(scope, target);
    if (found != Result::Ok) return code(found);
    auto utf8Name = name.utf8();
    return code(playback_->packageHost->fireInstanceSignal(target, utf8Name.get_data()));
}

int LiberaFxEffect::fire_instance_signal_value(const String& containerId, std::int64_t instanceId,
    const String& name, const PackedFloat64Array& values, int kind)
{
    if (wrongThread("fire_instance_signal_value")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (dispatchingScriptAction_) return code(Result::Busy);
    if (kind < -1 || (kind >= 0 && !hostSpatialKind(static_cast<SpatialValueKind>(kind)))) return code(Result::InvalidArgument);
    if (values.size() < 1 || values.size() > 16) return code(Result::InvalidValueType);
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return code(Result::InvalidArgument);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    auto target = SpawnableDebugTarget{};
    const auto found = playback_->packageHost->debugTarget(scope, target);
    if (found != Result::Ok) return code(found);
    auto lanes = std::array<double, 16>{};
    for (auto i = 0; i < values.size(); i++) lanes[i] = values[i];
    auto utf8Name = name.utf8();
    return code(playback_->packageHost->fireInstanceSignal(target, utf8Name.get_data(), lanes.data(),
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
    if (!playback_ || !playback_->packageHost) {
        return code(Result::NotReady);
    }
    auto id = std::array<std::uint8_t, 16>{};
    if (!parse_node_id(nodeId, id)) {
        return code(Result::InvalidArgument);
    }
    return code(playback_->packageHost->dispatchSignal(id.data()));
}

int LiberaFxEffect::apply_parameter_delta(const PackedByteArray& jsonUtf8)
{
    if (wrongThread("apply_parameter_delta")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) {
        return code(Result::NotReady);
    }
    if (jsonUtf8.is_empty()) {
        return code(Result::InvalidArgument);
    }
    return code(liberafx::host::applyParameterDeltaJson(
        *playback_->packageHost, reinterpret_cast<const char*>(jsonUtf8.ptr()),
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
    case NamedIoKind::PostProcess: return "post_process";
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

bool LiberaFxEffect::invokeScriptAction(const String& name, const Ref<LiberaFxGameIoEvent>& event, std::uint64_t generation)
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
    dispatchingScriptAction_ = true;
    const auto result = handler.call(event);
    if (!alive(self)) return false;
    dispatchingScriptAction_ = false;
    if (generation != playbackGeneration_) return false;
    if (resultProperty.is_empty()) return true;
    if (result.get_type() != godot::Variant::PACKED_FLOAT64_ARRAY ||
        set_property(resultProperty, result) != code(Result::Ok))
    {
        godot::UtilityFunctions::push_warning(String("Invalid LIBERA FX script action result: ") + name);
    }
    return true;
}

bool LiberaFxEffect::deliverGameIoEvents()
{
    const auto self = static_cast<std::uint64_t>(get_instance_id());
    const auto generation = playbackGeneration_;
    // All of them first: what a handler causes comes with the next advance, never in this loop.
    for (auto event = NamedIoEvent{}; playback_->packageHost->popGameIoEvent(event);) pendingEvents_.push_back(event);
    while (!pendingEvents_.empty()) {
        const auto event = pendingEvents_.front();
        pendingEvents_.pop_front();
        const auto& host = *playback_->packageHost;
        const auto& ports = host.package().gameIoPorts;
        auto portName = String{};
        auto scoped = event.identity.instanceId != 0;
        for (auto index = 0u; index < 16; ++index) {
            scoped = scoped || event.identity.containerId[index] != 0;
        }
        if (scoped) {
            auto* scopedName = static_cast<const char*>(nullptr);
            // Never reinterpret a child scope's port index as a root index.
            if (host.instancePortName(event.identity.containerId,
                event.portIndex, scopedName) != Result::Ok || !scopedName) {
                continue;
            }
            portName = String::utf8(scopedName);
        } else {
            if (event.portIndex >= ports.size()) {
                continue;
            }
            portName = String::utf8(ports[event.portIndex].name.c_str());
        }
        auto values = PackedFloat64Array{};
        values.resize(event.width);
        for (auto index = 0u; index < event.width; ++index) {
            values.set(index, event.values[index]);
        }
        // #290: where an Output Signal was sent, in world coordinates.
        double place[3]{};
        auto position = godot::Vector3{};
        if (convertCoordinates(host.coordinateBasis(), SpatialValueKind::Position, true, event.position, 3, place) == Result::Ok) {
            position = godot::Vector3(static_cast<godot::real_t>(place[0]), static_cast<godot::real_t>(place[1]),
                static_cast<godot::real_t>(place[2]));
        }
        auto item = Ref<LiberaFxGameIoEvent>(memnew(LiberaFxGameIoEvent));
        item->assign({portName, ioKindName(static_cast<std::uint8_t>(event.kind)), uuidString(event.identity.containerId),
            String::num_uint64(event.identity.instanceId), static_cast<std::int64_t>(event.kind), values, event.isColor, position});
        const auto isSignal = event.kind == NamedIoKind::OutputSignal;
        beginEvent(host, **item, event);
        const auto delivery = currentDelivery_;
        if (!scoped && isSignal && isScriptAction(portName) && !invokeScriptAction(portName, item, generation)) {
            if (alive(self)) endEvent(delivery);
            return false;
        }
        if (isSignal && !signalBindings_.empty() && !callSignalBindings(portName, item)) return false;
        emit_signal(isSignal ? "signal_received" : "property_changed", item);
        if (!alive(self)) return false;
        endEvent(delivery);
        if (generation != playbackGeneration_) return false;
    }
    return true;
}

} // namespace liberafx::godot_adapter
