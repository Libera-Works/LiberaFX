// #146 the LIBERA FX quality tier (docs/design/quality-lod.md §4.3). The game passes it: 0 Low, 1 Medium, 2 High,
// 3 Ultra, 4 Cinematic (the project may show other names for the five slots); -1 = not provided. A player's own
// quality_tier (0..4) overrides it for that player; without either, the player's platform profile defaultTier, else
// High. Script: LiberaFxQuality.set_tier(2), LiberaFxQuality.get_tier().
#pragma once
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <cstdint>

namespace liberafx::godot_adapter {

class LiberaFxQuality final : public godot::Object {
    GDCLASS(LiberaFxQuality, godot::Object)

public:
    static void set_tier(int64_t tier);
    static int64_t get_tier();

protected:
    static void _bind_methods();
};

// The game's tier (-1 = not provided). Main thread.
int qualityTier() noexcept;
void registerQualityClass();

} // namespace liberafx::godot_adapter
