#include "LiberaFxGodotQuality.h"

namespace liberafx::godot_adapter {

static int gQualityTier = -1;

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
}

void registerQualityClass()
{
    godot::ClassDB::register_class<LiberaFxQuality>();
}

} // namespace liberafx::godot_adapter
