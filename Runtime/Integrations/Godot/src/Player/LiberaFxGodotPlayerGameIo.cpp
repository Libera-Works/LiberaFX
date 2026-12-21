// LiberaEffectPlayer game IO: properties, signals, script actions, events and termination.
#include "LiberaFxGodotPlayer.h"

namespace liberafx::godot_adapter {

int LiberaEffectPlayer::set_game_spatial_property(const String& name, int kind, const PackedFloat64Array& values)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (values.size() != 3 && values.size() != 16) return code(Result::InvalidArgument);
    auto source = std::array<double, 16>{};
    for (auto i = 0; i < values.size(); i++) source[i] = values[i];
    return code(playback_->packageHost->setGameSpatialProperty(name.utf8().get_data(),
        static_cast<SpatialValueKind>(kind), source.data(), static_cast<std::size_t>(values.size())));
}

Dictionary LiberaEffectPlayer::pop_scoped_cpu_particle_event(const String& containerId, std::int64_t instanceId)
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

Dictionary LiberaEffectPlayer::popCpuParticleEvent(const SpawnableScope& scope)
{
    auto out = Dictionary{};
    if (!Thread::is_main_thread()) {
        return out;
    }
    auto* host = playback_ ? playback_->packageHost.get() : completedCpuEventHost_.get();
    if (!host) {
        return out;
    }
    auto event = CpuParticleEvent{};
    const auto available = host->popCpuParticleEvent(scope, event);
    if (!playback_ && !host->hasCpuParticleEvents())
    {
        completedCpuEventHost_.reset();
    }
    if (!available) {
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

Array LiberaEffectPlayer::get_game_io_ports() const
{
    auto ports = Array{};
    if (!is_playing() || !playback_->packageHost) {
        return ports;
    }
    for (const auto& port : playback_->packageHost->package().gameIoPorts) {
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

int LiberaEffectPlayer::set_game_property(const String& name, const PackedFloat64Array& values)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) {
        return code(Result::NotReady);
    }
    auto utf8Name = name.utf8();
    auto lanes = std::vector<double>{};
    lanes.reserve(static_cast<std::size_t>(values.size()));
    for (auto index = 0; index < values.size(); ++index) {
        lanes.push_back(values[index]);
    }
    return code(playback_->packageHost->setGameProperty(utf8Name.get_data(),
        lanes.data(), lanes.size()));
}

int LiberaEffectPlayer::fire_game_signal(const String& name)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) {
        return code(Result::NotReady);
    }
    if (dispatchingScriptAction_)
    {
        return code(Result::Busy);
    }
    auto utf8Name = name.utf8();
    return code(playback_->packageHost->fireGameSignal(utf8Name.get_data()));
}

int LiberaEffectPlayer::fire_game_signal_value(const String& name, const PackedFloat64Array& values)
{
    return fireGameSignalValue(name, values, -1);
}

int LiberaEffectPlayer::fire_game_signal_at(const String& name, const godot::Vector3& position)
{
    auto values = PackedFloat64Array{};
    values.push_back(position.x);
    values.push_back(position.y);
    values.push_back(position.z);
    return fireGameSignalValue(name, values, static_cast<int>(SpatialValueKind::Position));
}

int LiberaEffectPlayer::fire_game_spatial_signal(const String& name, int kind, const PackedFloat64Array& values)
{
    if (kind < 0 || kind > static_cast<int>(SpatialValueKind::Transform)) return code(Result::InvalidArgument);
    return fireGameSignalValue(name, values, kind);
}

int LiberaEffectPlayer::fireGameSignalValue(const String& name, const PackedFloat64Array& values, int kind)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (dispatchingScriptAction_) return code(Result::Busy);
    if (values.size() < 1 || values.size() > 16) return code(Result::InvalidValueType);
    auto lanes = std::array<double, 16>{};
    for (auto i = 0; i < values.size(); i++) lanes[i] = values[i];
    auto utf8Name = name.utf8();
    const auto width = static_cast<std::size_t>(values.size());
    return code(kind < 0
        ? playback_->packageHost->fireGameSignal(utf8Name.get_data(), lanes.data(), width)
        : playback_->packageHost->fireGameSpatialSignal(utf8Name.get_data(), static_cast<SpatialValueKind>(kind),
              lanes.data(), width));
}

int LiberaEffectPlayer::force_terminate_child(const String& containerId, std::int64_t instanceId)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return code(Result::InvalidArgument);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    return code(playback_->packageHost->forceTerminate(scope));
}

int LiberaEffectPlayer::fire_instance_signal(const String& containerId, std::int64_t instanceId, const String& name)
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

int LiberaEffectPlayer::fire_instance_signal_value(const String& containerId, std::int64_t instanceId,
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

bool LiberaEffectPlayer::bind_script_action(const String& signalName, const godot::Callable& handler, const String& resultProperty)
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

int LiberaEffectPlayer::dispatch_signal(const String& nodeId)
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

int LiberaEffectPlayer::apply_parameter_delta(const PackedByteArray& jsonUtf8)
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

String LiberaEffectPlayer::ioKindName(std::uint8_t kind)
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

bool LiberaEffectPlayer::isScriptPortName(const String& name)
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

void LiberaEffectPlayer::invokeScriptAction(const String& name, const Dictionary& item, std::uint64_t generation)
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
    const auto result = handler.call(item.duplicate(true));
    dispatchingScriptAction_ = false;
    if (generation != playbackGeneration_ || resultProperty.is_empty())
    {
        return;
    }
    if (result.get_type() != godot::Variant::PACKED_FLOAT64_ARRAY ||
        set_game_property(resultProperty, static_cast<PackedFloat64Array>(result)) != code(Result::Ok))
    {
        godot::UtilityFunctions::push_warning(String("Invalid LIBERA FX script action result: ") + name);
    }
}

void LiberaEffectPlayer::drainGameIoEvents()
{
    if (!playback_ || !playback_->packageHost) {
        return;
    }
    auto* activeHost = playback_->packageHost.get();
    auto generation = playbackGeneration_;
    auto event = NamedIoEvent{};
    const auto& ports = activeHost->package().gameIoPorts;
    while (activeHost->popGameIoEvent(event)) {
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
        auto item = Dictionary{};
        item["name"] = portName;
        item["kind"] = static_cast<std::int64_t>(event.kind);
        item["kind_name"] = ioKindName(static_cast<std::uint8_t>(event.kind));
        item["container_id"] = uuidString(event.identity.containerId);
        item["instance_id"] = String::num_uint64(event.identity.instanceId);
        item["is_color"] = event.isColor;
        auto values = PackedFloat64Array{};
        values.resize(event.width);
        for (auto index = 0u; index < event.width; ++index) {
            values.set(index, event.values[index]);
        }
        item["values"] = values;
        if (!scoped && event.kind == NamedIoKind::OutputSignal && isScriptAction(portName))
        {
            invokeScriptAction(portName, item, generation);
            if (generation != playbackGeneration_)
            {
                return;
            }
        }
        emit_signal("game_io_event", item);
        if (generation != playbackGeneration_ || !playback_ ||
            playback_->packageHost.get() != activeHost) {
            return;
        }
    }
}

} // namespace liberafx::godot_adapter
