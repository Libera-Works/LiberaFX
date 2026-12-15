#include "LiberaFxGodotQuality.h"

#include <cmath>

namespace liberafx::godot_adapter {

static int gQualityTier = -1;
static double gLodDistance = -1;

double lodDistanceOverride() noexcept
{
    return gLodDistance;
}

void LiberaFxQuality::set_lod_distance(double metres)
{
    gLodDistance = std::isfinite(metres) && metres >= 0 ? metres : -1;
}

double LiberaFxQuality::get_lod_distance()
{
    return gLodDistance;
}

int qualityTier() noexcept
{
    return gQualityTier;
}

void LiberaFxQuality::set_tier(int64_t tier)
{
    gQualityTier = tier >= 0 && tier <= 4 ? static_cast<int>(tier) : -1;
}

int64_t LiberaFxQuality::get_tier()
{
    return gQualityTier;
}

void LiberaFxQuality::_bind_methods()
{
    godot::ClassDB::bind_static_method("LiberaFxQuality", godot::D_METHOD("set_tier", "tier"), &LiberaFxQuality::set_tier);
    godot::ClassDB::bind_static_method("LiberaFxQuality", godot::D_METHOD("get_tier"), &LiberaFxQuality::get_tier);
    godot::ClassDB::bind_static_method("LiberaFxQuality", godot::D_METHOD("set_lod_distance", "metres"),
        &LiberaFxQuality::set_lod_distance);
    godot::ClassDB::bind_static_method("LiberaFxQuality", godot::D_METHOD("get_lod_distance"), &LiberaFxQuality::get_lod_distance);
}

void registerQualityClass()
{
    godot::ClassDB::register_class<LiberaFxQuality>();
}

} // namespace liberafx::godot_adapter
