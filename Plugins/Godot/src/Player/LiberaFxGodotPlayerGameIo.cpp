// LiberaFxEffect game IO: properties, signals, script actions, events and termination.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotGameIoEvent.h"
#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <vector>

namespace liberafx::godot_adapter {

int LiberaFxEffect::set_property_spatial(const String& name, int kind, const PackedFloat64Array& values)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (values.size() != 3 && values.size() != 16) return code(Result::InvalidArgument);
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
    if (!Thread::is_main_thread()) {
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
    const auto* host = Thread::is_main_thread() ? valueHost() : nullptr;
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

// What a value of the game is: its numbers, and whether Godot gives it as a place or a transform in the world.
struct GameValue final {
    std::array<double, 16> lanes{};
    std::size_t width = 0;
    bool spatial = false;
};

static auto readGameValue(const godot::Variant& value, GameValue& out) -> bool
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
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
    auto given = GameValue{};
    if (!readGameValue(value, given)) return code(Result::InvalidValueType);
    auto& host = *playback_->packageHost;
    const auto utf8Name = name.utf8();
    const auto kind = spatialKindOf(host.gameValuePort(utf8Name.get_data()));
    return code(given.spatial && kind
        ? host.setGameSpatialProperty(utf8Name.get_data(), *kind, given.lanes.data(), given.width)
        : host.setGameProperty(utf8Name.get_data(), given.lanes.data(), given.width));
}

godot::Variant LiberaFxEffect::get_property(const String& name) const
{
    const auto* host = Thread::is_main_thread() ? valueHost() : nullptr;
    if (!host) return {};
    const auto utf8Name = name.utf8();
    auto values = std::array<double, 16>{};
    auto width = std::uint8_t{};
    if (host->gameProperty(utf8Name.get_data(), values.data(), width) != Result::Ok) return {};
    const auto* port = host->gameValuePort(utf8Name.get_data());
    if (const auto kind = spatialKindOf(port);
        kind && convertCoordinates(coordinateBasis_, *kind, true, values.data(), width, values.data()) != Result::Ok) return {};
    switch (width) {
    case 1: return values[0];
    case 2: return godot::Vector2(values[0], values[1]);
    case 3: return godot::Vector3(values[0], values[1], values[2]);
    case 4:
        if (port && port->isColor) return godot::Color(values[0], values[1], values[2], values[3]);
        return godot::Vector4(values[0], values[1], values[2], values[3]);
    case 16:
        return godot::Transform3D(godot::Basis(values[0], values[1], values[2], values[4], values[5], values[6], values[8],
            values[9], values[10]), godot::Vector3(values[3], values[7], values[11]));
    default: return {};
    }
}

int LiberaFxEffect::clear_property(const String& name)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
    return code(playback_->packageHost->clearGameProperty(name.utf8().get_data()));
}

int LiberaFxEffect::send_signal(const String& name, const godot::Variant& value)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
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
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (dispatchingScriptAction_) return code(Result::Busy);
    if (kind < 0 || kind > static_cast<int>(SpatialValueKind::Transform)) return code(Result::InvalidArgument);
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
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return code(Result::InvalidArgument);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    const auto result = playback_->packageHost->forceTerminate(scope);
    if (result == Result::Ok && eventDrainDepth_ > 0 && playback_->renderer) {
        // This one always: Core has no event for an instance that has ended already.
        auto& named = forcedInBatch_.emplace_back();
        std::memcpy(named.containerId, id.data(), id.size());
        named.instanceId = static_cast<std::uint64_t>(instanceId);
        // Core says which instances went with it; the renderer reads the same events and lets go of their nodes.
        const auto read = playback_->renderer->drainEvents(*playback_->packageHost, playback_->gpu.get(), gpuError_, &forcedInBatch_);
        if (read != Result::Ok) {
            release(STATE_FAILED);
            godot::UtilityFunctions::push_error("LIBERA FX ", get_name(), " stops: ", gpuError_);
            return code(read);
        }
    }
    return code(result);
}

int LiberaFxEffect::fire_instance_signal(const String& containerId, std::int64_t instanceId, const String& name)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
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
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (dispatchingScriptAction_) return code(Result::Busy);
    if (kind < -1 || kind > static_cast<int>(SpatialValueKind::Transform)) return code(Result::InvalidArgument);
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
    if (!Thread::is_main_thread() || !isScriptAction(signalName) ||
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
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) {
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
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) {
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

void LiberaFxEffect::invokeScriptAction(const String& name, const Ref<LiberaFxGameIoEvent>& event, std::uint64_t generation)
{
    if (!scriptActions_.has(name))
    {
        godot::UtilityFunctions::push_warning(String("No LIBERA FX script action is bound to ") + name);
        return;
    }
    const auto action = static_cast<Array>(scriptActions_[name]);
    const auto handler = static_cast<godot::Callable>(action[0]);
    const auto resultProperty = static_cast<String>(action[1]);
    if (!handler.is_valid())
    {
        godot::UtilityFunctions::push_warning(String("Invalid LIBERA FX script action: ") + name);
        return;
    }
    dispatchingScriptAction_ = true;
    const auto result = handler.call(event);
    dispatchingScriptAction_ = false;
    if (generation != playbackGeneration_ || resultProperty.is_empty())
    {
        return;
    }
    if (result.get_type() != godot::Variant::PACKED_FLOAT64_ARRAY ||
        set_property(resultProperty, result) != code(Result::Ok))
    {
        godot::UtilityFunctions::push_warning(String("Invalid LIBERA FX script action result: ") + name);
    }
}

void LiberaFxEffect::drainGameIoEvents()
{
    if (!playback_ || !playback_->packageHost) {
        return;
    }
    auto* activeHost = playback_->packageHost.get();
    auto generation = playbackGeneration_;
    // All of them first: what a handler causes comes with the next advance, never in this loop.
    auto events = std::vector<NamedIoEvent>{};
    for (auto event = NamedIoEvent{}; activeHost->popGameIoEvent(event);) events.push_back(event);
    if (events.empty()) return;
    struct Depth final {
        LiberaFxEffect& owner;
        explicit Depth(LiberaFxEffect& effect) : owner(effect) { ++owner.eventDrainDepth_; }
        ~Depth() { if (--owner.eventDrainDepth_ == 0) owner.forcedInBatch_.clear(); }
    } depth{*this};
    const auto forced = [this](const NamedIoIdentity& sender) {
        return std::any_of(forcedInBatch_.begin(), forcedInBatch_.end(), [&sender](const NamedIoIdentity& item) {
            return item.instanceId == sender.instanceId &&
                std::memcmp(item.containerId, sender.containerId, sizeof(item.containerId)) == 0;
        });
    };
    const auto& ports = activeHost->package().gameIoPorts;
    for (const auto& event : events) {
        // A handler forced this instance: that takes back what it has sent, as in Core's own queue.
        if (forced(event.identity)) continue;
        auto portName = String{};
        auto scoped = event.identity.instanceId != 0;
        for (auto index = 0u; index < 16; ++index) {
            scoped = scoped || event.identity.containerId[index] != 0;
        }
        if (scoped) {
            auto* scopedName = static_cast<const char*>(nullptr);
            // Never reinterpret a child scope's port index as a root index.
            if (activeHost->instancePortName(event.identity.containerId,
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
        auto item = Ref<LiberaFxGameIoEvent>(memnew(LiberaFxGameIoEvent));
        item->assign({portName, ioKindName(static_cast<std::uint8_t>(event.kind)), uuidString(event.identity.containerId),
            String::num_uint64(event.identity.instanceId), static_cast<std::int64_t>(event.kind), values, event.isColor});
        if (!scoped && event.kind == NamedIoKind::OutputSignal && isScriptAction(portName))
        {
            invokeScriptAction(portName, item, generation);
            if (generation != playbackGeneration_)
            {
                return;
            }
        }
        emit_signal(event.kind == NamedIoKind::OutputSignal ? "signal_received" : "property_changed", item);
        if (generation != playbackGeneration_ || !playback_ ||
            playback_->packageHost.get() != activeHost) {
            return;
        }
    }
}

} // namespace liberafx::godot_adapter
