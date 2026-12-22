// #146 the LIBERA FX quality tier (docs/design/quality-lod.md §4.3). The game passes it: 0 Low, 1 Medium, 2 High,
// 3 Ultra, 4 Cinematic (the project may show other names for the five slots); -1 = not provided. A player's own
// quality_tier_override (0..4) overrides it for that player; without either, the player's platform profile defaultTier, else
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
    // #146/#185 editor LOD preview: a fixed camera distance in metres for every camera (-1 = Auto, each camera's own).
    static void set_lod_distance(double metres);
    static double get_lod_distance();

protected:
    static void _bind_methods();
};

// The game's tier (-1 = not provided). Main thread.
int qualityTier() noexcept;
// The LOD preview distance in metres, -1 = Auto. Main thread.
double lodDistanceOverride() noexcept;
void registerQualityClass();

} // namespace liberafx::godot_adapter
