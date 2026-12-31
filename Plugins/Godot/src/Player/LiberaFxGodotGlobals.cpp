#include "../Host/LiberaFxGodotEditor.h"
#include "LiberaFxGodotGlobals.h"
#include "LiberaFxGodotGameIoEvent.h"
#include "LiberaFxGodotGameValue.h"
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotProjectFile.h"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>

namespace liberafx::godot_adapter {

namespace {
int number(Result result) { return static_cast<int>(result); }

bool parse(const godot::String& text, GlobalId& id) { return LiberaFxEffect::parse_node_id(text, id); }

// The declared kind of a global: a World Position, a Matrix, or numbers without coordinates.
std::optional<SpatialValueKind> spatialKind(const GlobalEntry& entry)
{
    if (entry.type == kLbGlobalTypeWorldPosition) return SpatialValueKind::Position;
    if (entry.type != kLbGlobalNoType && globalTypeWidth(entry.type) == 16) return SpatialValueKind::Transform;
    return std::nullopt;
}
constexpr auto kLbColor = std::uint8_t{4};

bool convert(const godot::String& json, godot::PackedByteArray& out, std::string& error)
{
    const auto text = json.utf8();
    auto bytes = std::vector<std::uint8_t>{};
    if (!convertGlobalList({text.get_data(), static_cast<std::size_t>(text.length())}, bytes, error)) return false;
    out = packed(bytes);
    return true;
}
} // namespace

void LiberaFxGlobals::initialize()
{
    godot::ClassDB::register_class<LiberaFxGlobals>();
    singleton_ = memnew(LiberaFxGlobals);
    godot::Engine::get_singleton()->register_singleton("LiberaFxGlobals", singleton_);
    if (auto* settings = godot::ProjectSettings::get_singleton()) {
        if (!settings->has_setting(kLbProjectSettingsFileSetting)) settings->set_setting(kLbProjectSettingsFileSetting, "");
        settings->set_initial_value(kLbProjectSettingsFileSetting, "");
        auto info = godot::Dictionary{};
        info["name"] = kLbProjectSettingsFileSetting;
        info["type"] = godot::Variant::STRING;
        info["hint"] = godot::PROPERTY_HINT_FILE;
        info["hint_string"] = "*.lfxsettings";
        settings->add_property_info(info);
    }
}

void LiberaFxGlobals::uninitialize()
{
    if (!singleton_) return;
    godot::Engine::get_singleton()->unregister_singleton("LiberaFxGlobals");
    memdelete(singleton_);
    singleton_ = nullptr;
}

std::shared_ptr<GlobalGameIo> LiberaFxGlobals::store()
{
    const auto lock = std::lock_guard(mutex_);
    if (store_ || inEditor()) return store_; // no game runs in the editor
    auto made = std::shared_ptr<GlobalGameIo>{};
    if (GlobalGameIo::create(made) != Result::Ok || made->setCoordinateBasis(CoordinateBasis::godot()) != Result::Ok) return nullptr;
    if (const auto path = projectFile(); !path.is_empty()) {
        auto block = godot::PackedByteArray{};
        auto error = std::string{};
        hasList_ = readProjectBlock(path, kLbGlobalBlockExtension, convert, block, error) &&
            made->loadList(block.ptr(), static_cast<std::size_t>(block.size()), &error) == Result::Ok;
        if (!hasList_)
            godot::UtilityFunctions::push_error("LIBERA FX: the globals of ", path, " (", kLbProjectSettingsFileSetting,
                ") cannot be used, so each effect brings its own with it: ", godot::String::utf8(error.c_str()));
    }
    return store_ = std::move(made);
}

bool LiberaFxGlobals::has_store()
{
    const auto lock = std::lock_guard(mutex_);
    return store_ != nullptr;
}

godot::PackedByteArray LiberaFxGlobals::convert_list(const godot::String& json)
{
    auto block = godot::PackedByteArray{};
    auto error = std::string{};
    if (convert(json, block, error)) return block;
    godot::UtilityFunctions::push_error("LIBERA FX: this list of globals cannot be used. ", godot::String::utf8(error.c_str()));
    return {};
}

int LiberaFxGlobals::set_list(const godot::PackedByteArray& block)
{
    const auto globals = store();
    if (!globals) return number(Result::NotReady);
    auto error = std::string{};
    const auto result = globals->loadList(block.is_empty() ? nullptr : block.ptr(), static_cast<std::size_t>(block.size()), &error);
    if (result != Result::Ok) godot::UtilityFunctions::push_error("LIBERA FX: this list of globals cannot be used. ", godot::String::utf8(error.c_str()));
    const auto lock = std::lock_guard(mutex_);
    hasList_ = hasList_ || result == Result::Ok;
    return number(result);
}

// Once for each id, as a game may do it every frame.
int LiberaFxGlobals::say(const godot::String& id, Result result, const char* what)
{
    if (result != Result::NodeNotFound && result != Result::InvalidValueType) return number(result);
    auto bytes = GlobalId{};
    static_cast<void>(parse(id, bytes));
    {
        const auto lock = std::lock_guard(mutex_);
        if (!told_.insert(bytes).second) return number(result);
    }
    if (result == Result::NodeNotFound)
        godot::UtilityFunctions::push_warning("LIBERA FX: the project has no global ", what, " with the id ", id, ". Generate the files of the globals again.");
    else
        godot::UtilityFunctions::push_warning("LIBERA FX: the global ", what, " ", id, " has another type. Generate the files of the globals again.");
    return number(result);
}

// ---- The game's calls: any thread ----

int LiberaFxGlobals::give(const godot::String& id, const godot::Variant& value, bool isSignal)
{
    const auto* what = isSignal ? "Input Signal" : "Input Property";
    auto bytes = GlobalId{};
    if (!parse(id, bytes)) return number(Result::InvalidArgument);
    const auto globals = store();
    if (!globals) return number(Result::NotReady);
    if (isSignal && value.get_type() == godot::Variant::NIL) return say(id, globals->fireSignal(bytes, nullptr, 0), what);
    auto given = GameValue{};
    if (!readGameValue(value, given)) return number(Result::InvalidValueType);
    auto entry = GlobalEntry{};
    if (const auto known = globals->describe(bytes, entry); known != Result::Ok) return say(id, known, what);
    const auto kind = given.spatial ? spatialKind(entry) : std::nullopt;
    const auto* lanes = given.lanes.data();
    const auto result = isSignal
        ? kind ? globals->fireSpatialSignal(bytes, *kind, lanes, given.width) : globals->fireSignal(bytes, lanes, given.width)
        : kind ? globals->setSpatialProperty(bytes, *kind, lanes, given.width) : globals->setProperty(bytes, lanes, given.width);
    return say(id, result, what);
}

int LiberaFxGlobals::giveSpatial(const godot::String& id, int kind, const godot::PackedFloat64Array& values, bool isSignal)
{
    auto bytes = GlobalId{};
    auto given = GameValue{};
    if (!parse(id, bytes) || kind < 0 || !hostSpatialKind(static_cast<SpatialValueKind>(kind))) return number(Result::InvalidArgument);
    if (!readGameValue(values, given)) return number(Result::InvalidValueType);
    const auto globals = store();
    if (!globals) return number(Result::NotReady);
    const auto spatial = static_cast<SpatialValueKind>(kind);
    return isSignal ? say(id, globals->fireSpatialSignal(bytes, spatial, given.lanes.data(), given.width), "Input Signal")
                    : say(id, globals->setSpatialProperty(bytes, spatial, given.lanes.data(), given.width), "Input Property");
}

int LiberaFxGlobals::set_property(const godot::String& id, const godot::Variant& value) { return give(id, value, false); }
int LiberaFxGlobals::send_signal(const godot::String& id, const godot::Variant& value) { return give(id, value, true); }
int LiberaFxGlobals::set_property_spatial(const godot::String& id, int kind, const godot::PackedFloat64Array& values)
{
    return giveSpatial(id, kind, values, false);
}
int LiberaFxGlobals::send_signal_spatial(const godot::String& id, int kind, const godot::PackedFloat64Array& values)
{
    return giveSpatial(id, kind, values, true);
}

godot::Variant LiberaFxGlobals::get_property(const godot::String& id)
{
    auto bytes = GlobalId{};
    const auto globals = store();
    if (!globals || !parse(id, bytes)) return {};
    auto entry = GlobalEntry{};
    auto values = std::array<double, 16>{};
    auto width = std::uint8_t{};
    auto result = globals->describe(bytes, entry);
    const auto kind = spatialKind(entry);
    if (result == Result::Ok)
        result = kind ? globals->spatialProperty(bytes, *kind, values.data(), width) : globals->property(bytes, values.data(), width);
    if (say(id, result, "Input Property") != number(Result::Ok)) return {};
    if (entry.type == kLbGlobalTypeBool) return values[0] != 0;
    // The store has converted it already.
    return LiberaFxEffect::propertyVariant(values, width, entry.type == kLbColor, false, CoordinateBasis{});
}

int LiberaFxGlobals::clear_property(const godot::String& id)
{
    auto bytes = GlobalId{};
    if (!parse(id, bytes)) return number(Result::InvalidArgument);
    const auto globals = store();
    return globals ? say(id, globals->clearProperty(bytes), "Input Property") : number(Result::NotReady);
}

// ---- Signals from the effects: main thread ----

int LiberaFxGlobals::bind_signal(const godot::String& id, const godot::Callable& handler)
{
    if (LiberaFxEffect::offMainThread("LiberaFxGlobals.bind_signal", toldCalls_)) return number(Result::Busy);
    auto bytes = GlobalId{};
    if (!parse(id, bytes) || !handler.is_valid()) return number(Result::InvalidArgument);
    const auto globals = store();
    if (!globals) return number(Result::NotReady);
    auto entry = GlobalEntry{};
    const auto known = globals->describe(bytes, entry) == Result::Ok;
    // Without the project's list an effect that starts later may bring it.
    if (known ? entry.kind != GlobalKind::OutputSignal : hasList_) return say(id, Result::NodeNotFound, "Output Signal");
    const auto gone = [](const auto& item) { return !item.handler.is_valid(); };
    bindings_.erase(std::remove_if(bindings_.begin(), bindings_.end(), gone), bindings_.end());
    if (std::none_of(bindings_.begin(), bindings_.end(), [&](const auto& item) { return item.id == bytes && item.handler == handler; }))
        bindings_.push_back({bytes, handler});
    // The handlers go before the script languages do.
    auto* tree = godot::Object::cast_to<godot::SceneTree>(godot::Engine::get_singleton()->get_main_loop());
    const auto forget = callable_mp(this, &LiberaFxGlobals::forgetHandlers);
    if (tree && tree->get_root() && !tree->get_root()->is_connected("tree_exiting", forget)) tree->get_root()->connect("tree_exiting", forget);
    return number(Result::Ok);
}

int LiberaFxGlobals::unbind_signal(const godot::String& id, const godot::Callable& handler)
{
    if (LiberaFxEffect::offMainThread("LiberaFxGlobals.unbind_signal", toldCalls_)) return number(Result::Busy);
    auto bytes = GlobalId{};
    if (!parse(id, bytes)) return number(Result::InvalidArgument);
    const auto found = std::find_if(bindings_.begin(), bindings_.end(), [&](const auto& item) { return item.id == bytes && item.handler == handler; });
    if (found == bindings_.end()) return number(Result::NodeNotFound);
    bindings_.erase(found);
    return number(Result::Ok);
}

void LiberaFxGlobals::join(LiberaFxEffect& effect, SpawnableHost& host, LiberaSharedEffectWorld* world)
{
    if (!host.usesGlobalGameIo()) return;
    const auto globals = store();
    if (!globals) return;
    const auto basis = host.coordinateBasis();
    if (!basis_) {
        basis_ = basis;
        static_cast<void>(globals->setCoordinateBasis(basis));
    } else if (!mixedBasisWarned_ && !sameCoordinateBasis(*basis_, basis)) {
        mixedBasisWarned_ = true;
        godot::UtilityFunctions::push_warning("LIBERA FX: effects with different coordinate bases share the game's globals; places and "
            "transforms are converted with the first effect's. Give them the same basis.");
    }
    host.setGlobalSender(static_cast<std::uint64_t>(effect.get_instance_id()));
    if (stage()->setGlobals(globals) != Result::Ok || (world && !world->use_globals(globals)))
        godot::UtilityFunctions::push_error("LIBERA FX ", effect.get_name(), " cannot use the game's globals.");
}

void LiberaFxGlobals::reportMismatches(const LiberaFxEffect& effect, const SpawnableHost& host)
{
    if (const auto mismatches = host.globalTypeMismatches(); mismatches != 0)
        godot::UtilityFunctions::push_warning("LIBERA FX ", effect.get_name(), " was exported when ", static_cast<std::int64_t>(mismatches),
            " of its globals had another type. They keep their initial values and hear nothing. Export the effect again.");
}

void LiberaFxGlobals::tellGlobal(const StageEvent& event)
{
    const auto& signal = *event.global;
    const auto basis = basis_.value_or(CoordinateBasis::godot());
    setEventBasis(basis);
    auto entry = GlobalEntry{};
    static_cast<void>(store()->describe(signal.id, entry));
    auto values = godot::PackedFloat64Array{};
    for (auto index = 0u; index < signal.width; ++index) values.push_back(signal.values[index]);
    double place[3]{};
    static_cast<void>(convertCoordinates(basis, SpatialValueKind::Position, true, signal.position, 3, place));
    auto item = Ref<LiberaFxGameIoEvent>(memnew(LiberaFxGameIoEvent));
    constexpr std::uint8_t none[16]{};
    item->assign({LiberaFxEffect::nameText(entry.name.c_str()), "output_signal", LiberaFxEffect::uuidString(none), "0",
        static_cast<std::int64_t>(NamedIoKind::OutputSignal), values, signal.type == kLbColor,
        godot::Vector3(static_cast<godot::real_t>(place[0]), static_cast<godot::real_t>(place[1]), static_cast<godot::real_t>(place[2])),
        static_cast<std::int64_t>(NameId(entry.name.c_str()).value)});
    item->setPlay(signal.effect, signal.instance);
    item->setSource(signal.sender, currentDelivery_);
    item->setGlobal(LiberaFxEffect::uuidString(signal.id.data()));
    auto handlers = std::vector<godot::Callable>{}; // what a handler binds or unbinds counts from the next event
    for (const auto& binding : bindings_)
        if (binding.id == signal.id) handlers.push_back(binding.handler);
    for (const auto& handler : handlers)
        if (handler.is_valid()) handler.call(item);
    emit_signal("signal_received", item);
}

godot::Variant LiberaFxGlobals::eventProperty(std::uint64_t delivery, const godot::String& name) const
{
    if (LiberaFxEffect::offMainThread("LiberaFxGameIoEvent.get_property", toldCalls_) || !delivery || delivery != currentDelivery_) return {};
    auto values = std::array<double, 16>{};
    auto width = std::uint8_t{};
    auto port = EventPropertyPort{};
    if (stage_->eventProperty(name.utf8().get_data(), values.data(), width, &port) != Result::Ok) return {};
    return LiberaFxEffect::propertyVariant(values, width, port.isColor, port.isWorld, eventBasis_);
}

void LiberaFxGlobals::_bind_methods()
{
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("set_property", "id", "value"), &LiberaFxGlobals::set_property);
    ClassDB::bind_method(D_METHOD("set_property_spatial", "id", "kind", "values"), &LiberaFxGlobals::set_property_spatial);
    ClassDB::bind_method(D_METHOD("get_property", "id"), &LiberaFxGlobals::get_property);
    ClassDB::bind_method(D_METHOD("clear_property", "id"), &LiberaFxGlobals::clear_property);
    ClassDB::bind_method(D_METHOD("send_signal", "id", "value"), &LiberaFxGlobals::send_signal, DEFVAL(godot::Variant()));
    ClassDB::bind_method(D_METHOD("send_signal_spatial", "id", "kind", "values"), &LiberaFxGlobals::send_signal_spatial);
    ClassDB::bind_method(D_METHOD("bind_signal", "id", "handler"), &LiberaFxGlobals::bind_signal);
    ClassDB::bind_method(D_METHOD("unbind_signal", "id", "handler"), &LiberaFxGlobals::unbind_signal);
    ClassDB::bind_method(D_METHOD("set_list", "block"), &LiberaFxGlobals::set_list);
    ClassDB::bind_static_method(get_class_static(), D_METHOD("convert_list", "json"), &LiberaFxGlobals::convert_list);
    bindStateMethods();
    ClassDB::bind_method(D_METHOD("_has_store"), &LiberaFxGlobals::has_store); // tests
    ADD_SIGNAL(godot::MethodInfo("signal_received", godot::PropertyInfo(godot::Variant::OBJECT, "event", godot::PROPERTY_HINT_RESOURCE_TYPE,
        "LiberaFxGameIoEvent", godot::PROPERTY_USAGE_DEFAULT, "LiberaFxGameIoEvent")));
}

} // namespace liberafx::godot_adapter
