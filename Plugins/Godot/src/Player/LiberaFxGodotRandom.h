// LiberaFxRandom: the shared source of random numbers of the running game (#416, docs/design/game-seed.md §4). An engine
// singleton, one for the process; the rule itself is Core's GameSeed. Main thread.
#pragma once
#include "liberafx/engine/Math/LbSeeds.h"
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <cstdint>
#include <optional>

namespace liberafx::godot_adapter {

class LiberaFxRandom final : public godot::Object {
    GDCLASS(LiberaFxRandom, godot::Object)

public:
    static LiberaFxRandom* get_singleton() { return singleton_; }
    static void initialize();
    static void uninitialize();

    int set_game_seed(std::int64_t seed);
    godot::PackedInt64Array get_state() const;
    int set_state(const godot::PackedInt64Array& state);
    void set_repeat_everything(bool on);
    bool get_repeat_everything() const { return repeatEverything_; }
    void set_source(const godot::Callable& source);
    void clear_source();

    // For the plugin: the seed of a play that starts now.
    std::uint32_t nextShared();
    std::uint32_t nextTrulyRandom();
    // Whether the game's generator is being asked now: an effect that it starts would ask it again.
    static bool asking() { return asking_; }

protected:
    static void _bind_methods();

private:
    static inline LiberaFxRandom* singleton_ = nullptr;
    math::GameSeed source_;
    bool repeatEverything_ = false;
    bool started_ = false; // the truly random source
    std::optional<godot::Callable> generator_; // of the game, in place of the shared source
    bool toldGenerator_ = false;
    static inline bool asking_ = false;
};

} // namespace liberafx::godot_adapter
