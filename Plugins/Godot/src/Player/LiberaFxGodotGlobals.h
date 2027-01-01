// LiberaFxGlobals: the values and Signals that the running game shares with every effect in it (#290,
// docs/design/game-api.md §9.2). An engine singleton, one for the process; the store itself is Core's GlobalGameIo.
#pragma once
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "liberafx/engine/Host/LbStage.h"
#include "liberafx/engine/Host/LbStateSignals.h"
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace liberafx::godot_adapter {

class LiberaFxEffect;
class LiberaSharedEffectWorld;

// Project Settings > Libera Fx > Runtime > Project Settings File: the editor's project.lfxsettings. The export plugin adds what a game needs of it, as blocks (#589).
inline constexpr auto kLbProjectSettingsFileSetting = "libera_fx/runtime/project_settings_file";
// An exported game has the globals of its project.lfxsettings in a file of that name and this behind it. liberafx_export_plugin.gd has it too.
inline constexpr auto kLbGlobalBlockExtension = ".globals";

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
    // #589: what convert_list or "LiberaFxConverter globals-list" made, of the same version of LIBERA FX.
    int set_list(const godot::PackedByteArray& block);
    static godot::PackedByteArray convert_list(const godot::String& json); // a project.lfxsettings. Empty, with an error, when it is not valid.

    // Main thread.
    int bind_signal(const godot::String& id, const godot::Callable& handler);
    int unbind_signal(const godot::String& id, const godot::Callable& handler);

    // #352 (LiberaFxGodotStateSignals.cpp, docs/design/sound.md §2): what happens to the effects, by the signal state_signal.
    // There may be more of both later.
    enum StateType { STATE_GONE, STATE_HIDDEN, STATE_SHOWN, STATE_PAUSED, STATE_RESUMED };
    enum GoneReasons { GONE_NONE, GONE_ENDED, GONE_STOPPED, GONE_OWNER, GONE_FAILED, GONE_SWITCHED_OFF };
    LiberaFxEffect* find_effect(std::int64_t effectId) const; // null once that Play is over

    // For the plugin (#574). The playback of the whole game, in the editor of its previews: every effect has a player of it, and
    // every shared world makes its frames with it.
    const std::shared_ptr<Stage>& stage();
    liberafx::profile::GameProfile profile; // #647 the one platform profile, whichever effect brings it
    void listen(); // before an advance: does somebody hear of states now?
    void applyScopes(liberafx::Player* only = nullptr); // the instances that began or ended, to what draws them; only: Stage::scopes
    void tellEvents(); // after the drawing: calls the handlers
    // Before the first step of an effect; after it: were there globals of another type?
    bool has_store();
    void join(LiberaFxEffect& effect, SpawnableHost& host, LiberaSharedEffectWorld* world);
    static void reportMismatches(const LiberaFxEffect& effect, const SpawnableHost& host);
    godot::Variant eventProperty(std::uint64_t delivery, const godot::String& name) const;
    std::uint64_t delivery() const { return currentDelivery_; }
    void setEventBasis(const CoordinateBasis& basis) { eventBasis_ = basis; } // of the event that is told now

protected:
    static void _bind_methods();

private:
    std::shared_ptr<GlobalGameIo> store(); // the first use makes it; null in the editor
    int say(const godot::String& id, Result result, const char* what);
    int give(const godot::String& id, const godot::Variant& value, bool isSignal);
    int giveSpatial(const godot::String& id, int kind, const godot::PackedFloat64Array& values, bool isSignal);

    void forgetHandlers() { bindings_.clear(); }
    void tellGlobal(const StageEvent& event);
    bool statesHeard() const;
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
    std::uint64_t lastDelivery_ = 0, currentDelivery_ = 0; // counts the events; the one that is with its handlers
    CoordinateBasis eventBasis_ = CoordinateBasis::godot();
    mutable std::set<std::string> toldCalls_;
    std::shared_ptr<StateSignals> states_; // the stage's
    std::shared_ptr<Stage> stage_;
    std::vector<StageScopeChange> scopeChanges_; // the room of applyScopes
};

} // namespace liberafx::godot_adapter
VARIANT_ENUM_CAST(liberafx::godot_adapter::LiberaFxGlobals::StateType);
VARIANT_ENUM_CAST(liberafx::godot_adapter::LiberaFxGlobals::GoneReasons);
