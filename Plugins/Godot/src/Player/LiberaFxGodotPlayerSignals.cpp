// LiberaFxEffect: handlers bound to one Signal, and the Output Properties that come with it (#290, docs/design/game-api.md
// 9.1).
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotGameIoEvent.h"
#include "LiberaFxGodotGlobals.h"
#include <algorithm>

namespace liberafx::godot_adapter {

// Whether the effect or one of its Spawnable Groups sends this Signal; names: those there are, for a message.
static bool hasOutputSignal(const SpawnableHost& host, const String& name, String& names)
{
    const auto all = String::utf8(host.outputSignalNames().c_str()).split("\n", false);
    names = all.is_empty() ? String("none") : String(", ").join(all);
    return all.has(name);
}

int LiberaFxEffect::bind_signal(const String& name, const godot::Callable& handler)
{
    if (wrongThread("bind_signal")) return code(Result::Busy);
    if (name.is_empty() || !handler.is_valid()) return code(Result::InvalidArgument);
    auto names = String{};
    if (playback_ && playback_->packageHost && !hasOutputSignal(*playback_->packageHost, name, names)) {
        godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), " has no Output Signal \"", name, "\". It has: ", names);
        return code(Result::NodeNotFound);
    }
    const auto gone = [](const auto& item) { return !item.handler.is_valid(); };
    signalBindings_.erase(std::remove_if(signalBindings_.begin(), signalBindings_.end(), gone), signalBindings_.end());
    if (std::none_of(signalBindings_.begin(), signalBindings_.end(), [&](const auto& item) { return item.is(name, handler); }))
        signalBindings_.push_back({name, handler});
    return code(Result::Ok);
}

int LiberaFxEffect::unbind_signal(const String& name, const godot::Callable& handler)
{
    if (wrongThread("unbind_signal")) return code(Result::Busy);
    const auto found = std::find_if(signalBindings_.begin(), signalBindings_.end(),
        [&](const auto& item) { return item.is(name, handler); });
    if (found == signalBindings_.end()) return code(Result::NodeNotFound);
    signalBindings_.erase(found);
    return code(Result::Ok);
}

void LiberaFxEffect::checkSignalBindings() const
{
    auto names = String{};
    for (const auto& item : signalBindings_)
        if (!hasOutputSignal(*playback_->packageHost, item.name, names))
            godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), ": a handler is bound to the Signal \"", item.name,
                "\", which its package does not have. It has: ", names);
}

bool LiberaFxEffect::callSignalBindings(const String& name, const Ref<LiberaFxGameIoEvent>& event)
{
    const auto self = static_cast<std::uint64_t>(get_instance_id());
    auto handlers = std::vector<godot::Callable>{}; // what a handler binds or unbinds counts from the next event
    for (const auto& item : signalBindings_)
        if (item.name == name) handlers.push_back(item.handler);
    for (const auto& handler : handlers) {
        if (handler.is_valid()) handler.call(event);
        if (!alive(self)) return false;
    }
    return true;
}

void LiberaFxEffect::beginEvent(const SpawnableHost& host, LiberaFxGameIoEvent& event, const NamedIoEvent& source)
{
    event.setPlay(source.effect, source.instance);
    event.setSource(static_cast<std::uint64_t>(get_instance_id()), 0, 0);
    if (source.kind != NamedIoKind::OutputSignal) return;
    deliveringHost_ = &host;
    currentDelivery_ = ++lastDelivery_;
    event.setSource(static_cast<std::uint64_t>(get_instance_id()), currentDelivery_, source.properties);
}

void LiberaFxEffect::endEvent(std::uint64_t delivery)
{
    if (currentDelivery_ != delivery) return;
    currentDelivery_ = 0;
    deliveringHost_ = nullptr;
    heldHost_.reset();
}

godot::Variant LiberaFxEffect::eventProperty(std::uint64_t delivery, std::uint32_t properties, const String& name) const
{
    if (wrongThread("LiberaFxGameIoEvent.get_property") || !deliveringHost_ || delivery != currentDelivery_) return {};
    auto event = NamedIoEvent{};
    event.kind = NamedIoKind::OutputSignal;
    event.properties = properties;
    auto values = std::array<double, 16>{};
    auto width = std::uint8_t{};
    auto port = EventPropertyPort{};
    if (deliveringHost_->eventProperty(event, name.utf8().get_data(), values.data(), width, &port) != Result::Ok) return {};
    return propertyVariant(values, width, port.isColor, port.isWorld, coordinateBasis_);
}

godot::Variant LiberaFxGameIoEvent::get_property(const String& name) const
{
    if (!globalId_.is_empty())
    {
        const auto* globals = LiberaFxGlobals::get_singleton();
        return globals ? globals->eventProperty(delivery_, name) : godot::Variant{};
    }
    const auto* effect = godot::Object::cast_to<LiberaFxEffect>(delivery_ ? godot::ObjectDB::get_instance(effect_) : nullptr);
    return effect ? effect->eventProperty(delivery_, properties_, name) : godot::Variant{};
}

godot::Object* LiberaFxGameIoEvent::get_effect() const
{
    return effect_ ? godot::ObjectDB::get_instance(effect_) : nullptr;
}

} // namespace liberafx::godot_adapter
