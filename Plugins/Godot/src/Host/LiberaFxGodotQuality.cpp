#include "LiberaFxGodotQuality.h"
#include "LiberaFxGodotFakeLights.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/variant/dictionary.hpp>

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

void LiberaFxQuality::set_fake_light_resolution(double resolution)
{
    fake_lights::setResolution(resolution);
}

double LiberaFxQuality::get_fake_light_resolution()
{
    return fake_lights::resolution();
}

double LiberaFxQuality::get_used_fake_light_resolution(godot::Camera3D* camera)
{
    return camera ? fake_lights::usedResolution(static_cast<std::uint64_t>(camera->get_instance_id())) : 0;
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
    godot::ClassDB::bind_static_method("LiberaFxQuality", godot::D_METHOD("set_fake_light_resolution", "resolution"),
        &LiberaFxQuality::set_fake_light_resolution);
    godot::ClassDB::bind_static_method("LiberaFxQuality", godot::D_METHOD("get_fake_light_resolution"),
        &LiberaFxQuality::get_fake_light_resolution);
    godot::ClassDB::bind_static_method("LiberaFxQuality", godot::D_METHOD("get_used_fake_light_resolution", "camera"),
        &LiberaFxQuality::get_used_fake_light_resolution);
}

void registerQualityClass()
{
    godot::ClassDB::register_class<LiberaFxQuality>();
    if (auto* settings = godot::ProjectSettings::get_singleton()) // #150: read at the first fake light
    {
        if (!settings->has_setting(fake_lights::kLbResolutionSetting)) settings->set_setting(fake_lights::kLbResolutionSetting, 0.0);
        settings->set_initial_value(fake_lights::kLbResolutionSetting, 0.0);
        auto info = godot::Dictionary{};
        info["name"] = fake_lights::kLbResolutionSetting;
        info["type"] = godot::Variant::FLOAT;
        info["hint"] = godot::PROPERTY_HINT_RANGE;
        info["hint_string"] = "0,1,0.05";
        settings->add_property_info(info);
    }
}

} // namespace liberafx::godot_adapter
