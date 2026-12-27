// LiberaFxGlobals: the values and Signals that the running game shares with every effect in it (#290,
// docs/design/game-api.md §9.2). An engine singleton, one for the process; the store itself is Core's GlobalGameIo.
#pragma once
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Host/LbStateSignals.h"
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace liberafx::godot_adapter {

class LiberaFxEffect;
class LiberaSharedEffectWorld;

// Project Settings > Libera Fx > Runtime > Project Settings File: the editor's project.lfxsettings. The export plugin adds it to the game.
inline constexpr auto kLbProjectSettingsFileSetting = "libera_fx/runtime/project_settings_file";

class LiberaFxGlobals final : public godot::Object {
    GDCLASS(LiberaFxGlobals, godot::Object)

public:
    static LiberaFxGlobals* get_singleton() { return singleton_; }
    static void initialize();
    static void uninitialize();

    // Any thread. ids: the constants of the generated libera_globals.gd.
    int set_property(const godot::String& id, const godot::Variant& value);
    int set_property_spatial(const godot::String& id, int kind, const godot::PackedFloat64Array& values);
    godot::Variant get_property(const godot::String& id);
    int clear_property(const godot::String& id);
    int send_signal(const godot::String& id, const godot::Variant& value = {});
    int send_signal_spatial(const godot::String& id, int kind, const godot::PackedFloat64Array& values);
    int set_list(const godot::String& json);

    // Main thread.
    int bind_signal(const godot::String& id, const godot::Callable& handler);
    int unbind_signal(const godot::String& id, const godot::Callable& handler);

    // #352 (LiberaFxGodotStateSignals.cpp, docs/design/sound.md §2): what happens to the effects, by the signal state_signal.
    // There may be more of both later.
    enum StateType { STATE_GONE, STATE_HIDDEN, STATE_SHOWN, STATE_PAUSED, STATE_RESUMED };
    enum GoneReasons { GONE_NONE, GONE_ENDED, GONE_STOPPED, GONE_OWNER, GONE_FAILED, GONE_SWITCHED_OFF };
    LiberaFxEffect* find_effect(std::int64_t effectId) const; // null once that Play is over
    void joinStates(LiberaFxEffect& effect, SpawnableHost& host); // when its Play begins
    void leaveStates(std::uint64_t effect);
    void deliverStates(); // before the first Signal of a frame

    // For the plugin. An effect joins before its first step; the shared world delivers at the end of its frame.
    bool has_store();
    void join(LiberaFxEffect& effect, SpawnableHost& host, LiberaSharedEffectWorld* world);
    void deliver(); // the end of a frame: the global Signals, what is gone, and the ends of the plays
    void queueEnd(const LiberaFxEffect& effect, std::uint64_t play, int reason, Result result, const godot::String& message);
    godot::Variant eventProperty(std::uint64_t delivery, const godot::String& name) const;

protected:
    static void _bind_methods();

private:
    std::shared_ptr<GlobalGameIo> store(); // the first use makes it; null in the editor
    int say(const godot::String& id, Result result, const char* what);
    int give(const godot::String& id, const godot::Variant& value, bool isSignal);
    int giveSpatial(const godot::String& id, int kind, const godot::PackedFloat64Array& values, bool isSignal);

    void forgetHandlers() { bindings_.clear(); }
    void deliverGlobals();
    void deliverEnds();
    bool statesHeard() const;
    void tell(const StateSignal& signal);
    static void bindStateMethods();

    struct Binding final {
        GlobalId id{};
        godot::Callable handler;
    };
    static inline LiberaFxGlobals* singleton_ = nullptr;
    std::mutex mutex_; // of the next three
    std::shared_ptr<GlobalGameIo> store_;
    bool hasList_ = false;
    std::set<GlobalId> told_;

    std::vector<Binding> bindings_;
    std::optional<CoordinateBasis> basis_; // of the first effect with a global (#162)
    bool mixedBasisWarned_ = false;
    const GlobalSignalEvent* delivering_ = nullptr; // the Signal that is with its handlers
    std::uint64_t lastDelivery_ = 0;
    mutable std::set<std::string> toldCalls_;
    std::shared_ptr<StateSignals> states_; // the first effect makes it
    std::map<std::uint64_t, std::uint64_t> players_; // the node that plays, by effect ID
    bool statesTold_ = false; // in this frame
    bool telling_ = false;    // in a handler of state_signal
    struct End final { // LiberaFxGodotPlayerFinished.cpp
        std::uint64_t node = 0, play = 0;
        int reason = 0;
        Result result = Result::Ok;
        godot::String message;
    };
    std::vector<End> ends_;
    bool tellingEnds_ = false;
};

} // namespace liberafx::godot_adapter
VARIANT_ENUM_CAST(liberafx::godot_adapter::LiberaFxGlobals::StateType);
VARIANT_ENUM_CAST(liberafx::godot_adapter::LiberaFxGlobals::GoneReasons);
