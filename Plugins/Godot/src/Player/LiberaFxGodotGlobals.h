// LiberaFxGlobals: the values and Signals that the running game shares with every effect in it (#290,
// docs/design/game-api.md §9.2). An engine singleton, one for the process; the store itself is Core's GlobalGameIo.
#pragma once
#include "liberafx/engine/Host/LbGlobalGameIo.h"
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

// Project Settings > Libera Fx > Runtime > Globals List: the editor's project.lfxsettings. The export plugin adds it to the game.
inline constexpr auto kLbGlobalsListSetting = "libera_fx/runtime/globals_list";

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

    // For the plugin. An effect joins before its first step; the shared world delivers at the end of its frame.
    bool has_store();
    void join(LiberaFxEffect& effect, SpawnableHost& host, LiberaSharedEffectWorld* world);
    void deliver();
    godot::Variant eventProperty(std::uint64_t delivery, const godot::String& name) const;

protected:
    static void _bind_methods();

private:
    std::shared_ptr<GlobalGameIo> store(); // the first use makes it; null in the editor
    int say(const godot::String& id, Result result, const char* what);
    int give(const godot::String& id, const godot::Variant& value, bool isSignal);
    int giveSpatial(const godot::String& id, int kind, const godot::PackedFloat64Array& values, bool isSignal);

    void forgetHandlers() { bindings_.clear(); }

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
};

} // namespace liberafx::godot_adapter
