// LiberaFxEffect asset bindings and the Godot method bindings.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotGameIoEvent.h"

namespace liberafx::godot_adapter {

int LiberaFxEffect::set_mesh_binding(const String& identity, const Ref<Mesh>& mesh)
{
    if (wrongThread("set_mesh_binding")) return code(Result::Busy);
    if (!mesh.is_valid()) {
        return code(Result::InvalidArgument);
    }
    auto utf8Identity = identity.utf8();
    auto* identityData = utf8Identity.get_data();
    if (!identityData) {
        return code(Result::InvalidArgument);
    }
    auto key = std::string(identityData);
    if (key.empty() || key.size() > 512) {
        return code(Result::InvalidArgument);
    }
    if (playback_ && meshBindings_.count(key)) return code(Result::Busy); // what plays keeps what it has; a mesh that was missing may come (#581)
    packageBindings_.erase({host::EngineAssetKind::Model, key}); // the game's own from now on
    meshBindings_[key] = mesh;
    return code(Result::Ok);
}

int LiberaFxEffect::copy_bindings_from(godot::Node* source)
{
    auto* other = Object::cast_to<LiberaFxEffect>(source);
    if (wrongThread("copy_bindings_from")) return code(Result::Busy);
    if (!other || other == this) return code(Result::InvalidArgument);
    if (playback_) return code(Result::Busy);
    meshBindings_ = other->meshBindings_;
    textureBindings_ = other->textureBindings_;
    materialBindings_ = other->materialBindings_;
    packageBindings_ = other->packageBindings_;
    return code(Result::Ok);
}

bool LiberaFxEffect::hasResourceBinding(host::EngineAssetKind kind, const std::string& identity) const
{
    switch (kind) {
    case host::EngineAssetKind::Model: return meshBindings_.count(identity) != 0;
    case host::EngineAssetKind::Texture: return textureBindings_.count(identity) != 0;
    default: return materialBindings_.count(identity) != 0;
    }
}

void LiberaFxEffect::bindResource(host::EngineAssetKind kind, const std::string& identity, const Ref<godot::Resource>& resource)
{
    if (identity.empty() || identity.size() > 512) return;
    if (kind == host::EngineAssetKind::Model) { if (auto mesh = Ref<Mesh>(resource); mesh.is_valid()) meshBindings_[identity] = mesh; }
    else if (kind == host::EngineAssetKind::Texture) { if (auto texture = Ref<Texture2D>(resource); texture.is_valid()) textureBindings_[identity] = texture; }
    else if (auto material = Ref<godot::Material>(resource); material.is_valid()) materialBindings_[identity] = material;
}

int LiberaFxEffect::clear_mesh_binding(const String& identity)
{
    if (wrongThread("clear_mesh_binding")) return code(Result::Busy);
    if (playback_) {
        return code(Result::Busy);
    }
    auto utf8Identity = identity.utf8();
    auto* identityData = utf8Identity.get_data();
    if (!identityData) {
        return code(Result::InvalidArgument);
    }
    auto key = std::string(identityData);
    return meshBindings_.erase(key) ? code(Result::Ok) : code(Result::NodeNotFound);
}

int LiberaFxEffect::set_texture_binding(const String& identity, const Ref<Texture2D>& texture)
{
    if (wrongThread("set_texture_binding")) return code(Result::Busy);
    if (!texture.is_valid()) {
        return code(Result::InvalidArgument);
    }
    auto utf8Identity = identity.utf8();
    auto* identityData = utf8Identity.get_data();
    if (!identityData) {
        return code(Result::InvalidArgument);
    }
    auto key = std::string(identityData);
    if (key.empty() || key.size() > 512) {
        return code(Result::InvalidArgument);
    }
    if (playback_ && textureBindings_.count(key)) return code(Result::Busy);
    packageBindings_.erase({host::EngineAssetKind::Texture, key});
    textureBindings_[key] = texture;
    return code(Result::Ok);
}

int LiberaFxEffect::clear_texture_binding(const String& identity)
{
    if (wrongThread("clear_texture_binding")) return code(Result::Busy);
    if (playback_) {
        return code(Result::Busy);
    }
    auto utf8Identity = identity.utf8();
    auto* identityData = utf8Identity.get_data();
    if (!identityData) {
        return code(Result::InvalidArgument);
    }
    auto key = std::string(identityData);
    return textureBindings_.erase(key) ? code(Result::Ok) : code(Result::NodeNotFound);
}

int LiberaFxEffect::set_material_binding(const String& identity, const Ref<godot::Material>& material)
{
    if (wrongThread("set_material_binding")) return code(Result::Busy);
    if (!material.is_valid()) {
        return code(Result::InvalidArgument);
    }
    if (playback_) {
        return code(Result::Busy);
    }
    auto utf8 = identity.utf8();
    if (utf8.length() == 0 || utf8.length() > 512) {
        return code(Result::InvalidArgument);
    }
    const auto key = std::string(utf8.get_data(), utf8.length());
    packageBindings_.erase({host::EngineAssetKind::Material, key});
    materialBindings_[key] = material;
    return code(Result::Ok);
}

int LiberaFxEffect::clear_material_binding(const String& identity)
{
    if (wrongThread("clear_material_binding")) return code(Result::Busy);
    if (playback_) {
        return code(Result::Busy);
    }
    auto utf8 = identity.utf8();
    if (utf8.length() == 0 || utf8.length() > 512) {
        return code(Result::InvalidArgument);
    }
    return materialBindings_.erase(std::string(utf8.get_data(), utf8.length()))
        ? code(Result::Ok) : code(Result::NodeNotFound);
}

void LiberaFxGameIoEvent::_bind_methods()
{
    using godot::ClassDB;
    using godot::PropertyInfo;
    using godot::Variant;
    ClassDB::bind_method(godot::D_METHOD("get_property", "name"), &LiberaFxGameIoEvent::get_property);
    ClassDB::bind_method(godot::D_METHOD("get_name"), &LiberaFxGameIoEvent::get_name);
    ClassDB::bind_method(godot::D_METHOD("get_name_id"), &LiberaFxGameIoEvent::get_name_id);
    ClassDB::bind_method(godot::D_METHOD("get_effect"), &LiberaFxGameIoEvent::get_effect);
    ClassDB::bind_method(godot::D_METHOD("get_global_id"), &LiberaFxGameIoEvent::get_global_id);
    ClassDB::bind_method(godot::D_METHOD("get_effect_id"), &LiberaFxGameIoEvent::get_effect_id);
    ClassDB::bind_method(godot::D_METHOD("get_instance_number"), &LiberaFxGameIoEvent::get_instance_number);
    ClassDB::bind_method(godot::D_METHOD("get_kind"), &LiberaFxGameIoEvent::get_kind);
    ClassDB::bind_method(godot::D_METHOD("get_kind_name"), &LiberaFxGameIoEvent::get_kind_name);
    ClassDB::bind_method(godot::D_METHOD("get_values"), &LiberaFxGameIoEvent::get_values);
    ClassDB::bind_method(godot::D_METHOD("get_is_color"), &LiberaFxGameIoEvent::get_is_color);
    ClassDB::bind_method(godot::D_METHOD("get_position"), &LiberaFxGameIoEvent::get_position);
    ClassDB::bind_method(godot::D_METHOD("get_container_id"), &LiberaFxGameIoEvent::get_container_id);
    // Object has a get_instance_id of its own: the getter has another name, the property the one of the event.
    ClassDB::bind_method(godot::D_METHOD("get_instance_id_text"), &LiberaFxGameIoEvent::get_instance_id_text);
    ADD_PROPERTY(PropertyInfo(Variant::STRING, "name"), "", "get_name");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "name_id"), "", "get_name_id");
    ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "effect", godot::PROPERTY_HINT_NODE_TYPE, "LiberaFxEffect",
        godot::PROPERTY_USAGE_NONE, "LiberaFxEffect"), "", "get_effect");
    ADD_PROPERTY(PropertyInfo(Variant::STRING, "global_id"), "", "get_global_id");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "effect_id"), "", "get_effect_id");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "instance_number"), "", "get_instance_number");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "kind"), "", "get_kind");
    ADD_PROPERTY(PropertyInfo(Variant::STRING, "kind_name"), "", "get_kind_name");
    ADD_PROPERTY(PropertyInfo(Variant::PACKED_FLOAT64_ARRAY, "values"), "", "get_values");
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "is_color"), "", "get_is_color");
    ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "position"), "", "get_position");
    ADD_PROPERTY(PropertyInfo(Variant::STRING, "container_id"), "", "get_container_id");
    ADD_PROPERTY(PropertyInfo(Variant::STRING, "instance_id"), "", "get_instance_id_text");
}

void LiberaFxEffect::_bind_methods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("set_package", "package"), &LiberaFxEffect::set_package);
    godot::ClassDB::bind_method(godot::D_METHOD("get_package"), &LiberaFxEffect::get_package);
    godot::ClassDB::bind_static_method("LiberaFxEffect", godot::D_METHOD("_package_resources", "package_bytes"), &LiberaFxEffect::_package_resources);
    godot::ClassDB::bind_static_method("LiberaFxEffect", godot::D_METHOD("_read_at_load", "package_bytes"), &LiberaFxEffect::_read_at_load);
    godot::ClassDB::bind_static_method("LiberaFxEffect", godot::D_METHOD("_package_problem", "package_bytes"), &LiberaFxEffect::_package_problem);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::OBJECT, "package", godot::PROPERTY_HINT_RESOURCE_TYPE, "LiberaFxPackage"),
        "set_package", "get_package");
    godot::ClassDB::bind_method(godot::D_METHOD("set_autoplay", "enabled"), &LiberaFxEffect::set_autoplay);
    godot::ClassDB::bind_method(godot::D_METHOD("get_autoplay"), &LiberaFxEffect::get_autoplay);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "autoplay"), "set_autoplay", "get_autoplay");
    godot::ClassDB::bind_method(godot::D_METHOD("set_scene_light", "path"), &LiberaFxEffect::set_scene_light);
    godot::ClassDB::bind_method(godot::D_METHOD("get_scene_light"), &LiberaFxEffect::get_scene_light);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::NODE_PATH, "scene_light", godot::PROPERTY_HINT_NODE_PATH_VALID_TYPES, "DirectionalLight3D"),
        "set_scene_light", "get_scene_light");
    godot::ClassDB::bind_method(godot::D_METHOD("set_mesh_bindings", "bindings"), &LiberaFxEffect::set_mesh_bindings);
    godot::ClassDB::bind_method(godot::D_METHOD("get_mesh_bindings"), &LiberaFxEffect::get_mesh_bindings);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::DICTIONARY, "mesh_bindings"), "set_mesh_bindings", "get_mesh_bindings");
    godot::ClassDB::bind_method(godot::D_METHOD("set_texture_bindings", "bindings"), &LiberaFxEffect::set_texture_bindings);
    godot::ClassDB::bind_method(godot::D_METHOD("get_texture_bindings"), &LiberaFxEffect::get_texture_bindings);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::DICTIONARY, "texture_bindings"), "set_texture_bindings", "get_texture_bindings");
    godot::ClassDB::bind_method(godot::D_METHOD("set_material_bindings", "bindings"), &LiberaFxEffect::set_material_bindings);
    godot::ClassDB::bind_method(godot::D_METHOD("get_material_bindings"), &LiberaFxEffect::get_material_bindings);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::DICTIONARY, "material_bindings"), "set_material_bindings", "get_material_bindings");
    godot::ClassDB::bind_method(godot::D_METHOD("play"), &LiberaFxEffect::play);
    godot::ClassDB::bind_method(godot::D_METHOD("restart"), &LiberaFxEffect::restart);
    godot::ClassDB::bind_method(godot::D_METHOD("set_paused", "paused"), &LiberaFxEffect::set_paused);
    godot::ClassDB::bind_method(godot::D_METHOD("get_paused"), &LiberaFxEffect::get_paused);
    // Of this play, not a setting: neither saved nor in the Inspector.
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "paused", godot::PROPERTY_HINT_NONE, "", godot::PROPERTY_USAGE_NONE),
        "set_paused", "get_paused");
    godot::ClassDB::bind_method(godot::D_METHOD("get_state"), &LiberaFxEffect::get_state);
    BIND_ENUM_CONSTANT(STATE_IDLE);
    BIND_ENUM_CONSTANT(STATE_LOADING);
    BIND_ENUM_CONSTANT(STATE_PLAYING);
    BIND_ENUM_CONSTANT(STATE_ENDING);
    BIND_ENUM_CONSTANT(STATE_FINISHED);
    BIND_ENUM_CONSTANT(STATE_FAILED);
    bindFinishedMethods();
    // A leading underscore: for the previews, the editor's live connection and the tests; not in the documentation.
    godot::ClassDB::bind_method(godot::D_METHOD("_play_package", "package_bytes"), &LiberaFxEffect::play_package);
    godot::ClassDB::bind_method(godot::D_METHOD("_advance", "delta"), &LiberaFxEffect::advance);
    godot::ClassDB::bind_method(godot::D_METHOD("_advance_for_picture", "delta"), &LiberaFxEffect::advance_for_picture);
    godot::ClassDB::bind_method(godot::D_METHOD("_advance_together", "others", "delta"), &LiberaFxEffect::advance_together);
    godot::ClassDB::bind_method(godot::D_METHOD("_clear_lingering_wind"), &LiberaFxEffect::clear_lingering_wind);
    godot::ClassDB::bind_method(godot::D_METHOD("prewarm", "capacity", "workers"), &LiberaFxEffect::prewarm, DEFVAL(16), DEFVAL(4));
    godot::ClassDB::bind_method(godot::D_METHOD("stop", "signal"), &LiberaFxEffect::stop, DEFVAL(String()));
    godot::ClassDB::bind_method(godot::D_METHOD("stop_id", "signal_id"), &LiberaFxEffect::stop_id);
    godot::ClassDB::bind_method(godot::D_METHOD("is_playing"), &LiberaFxEffect::is_playing);
    godot::ClassDB::bind_method(godot::D_METHOD("is_playing_asset_override"), &LiberaFxEffect::is_playing_asset_override);
    godot::ClassDB::bind_method(godot::D_METHOD("_read_value", "node_id"), &LiberaFxEffect::read_value);
    godot::ClassDB::bind_method(godot::D_METHOD("get_game_io_ports"), &LiberaFxEffect::get_game_io_ports);
    godot::ClassDB::bind_method(godot::D_METHOD("set_property", "name", "value"), &LiberaFxEffect::set_property);
    godot::ClassDB::bind_method(godot::D_METHOD("set_property_id", "id", "value"), &LiberaFxEffect::set_property_id);
    godot::ClassDB::bind_method(godot::D_METHOD("get_property", "name"), &LiberaFxEffect::get_property);
    godot::ClassDB::bind_method(godot::D_METHOD("get_property_id", "id"), &LiberaFxEffect::get_property_id);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_property", "name"), &LiberaFxEffect::clear_property);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_property_id", "id"), &LiberaFxEffect::clear_property_id);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_properties"), &LiberaFxEffect::clear_properties);
    godot::ClassDB::bind_method(godot::D_METHOD("set_initial_property", "name", "value"), &LiberaFxEffect::set_initial_property);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_initial_property", "name"), &LiberaFxEffect::clear_initial_property);
    godot::ClassDB::bind_method(godot::D_METHOD("send_signal", "name", "value"), &LiberaFxEffect::send_signal, DEFVAL(godot::Variant()));
    godot::ClassDB::bind_method(godot::D_METHOD("send_signal_id", "id", "value"), &LiberaFxEffect::send_signal_id, DEFVAL(godot::Variant()));
    godot::ClassDB::bind_method(godot::D_METHOD("send_signal_spatial", "name", "kind", "values"), &LiberaFxEffect::send_signal_spatial);
    godot::ClassDB::bind_method(godot::D_METHOD("send_signal_spatial_id", "id", "kind", "values"), &LiberaFxEffect::send_signal_spatial_id);
    godot::ClassDB::bind_method(godot::D_METHOD("finish", "seconds"), &LiberaFxEffect::finish, DEFVAL(-1.0));
    godot::ClassDB::bind_method(godot::D_METHOD("force_terminate_child", "container_id", "instance_id"), &LiberaFxEffect::force_terminate_child);
    godot::ClassDB::bind_method(godot::D_METHOD("get_instance_target", "container_id", "instance_id"), &LiberaFxEffect::get_instance_target);
    godot::ClassDB::bind_method(godot::D_METHOD("set_instance_property", "container_id", "instance_id", "name", "values"), &LiberaFxEffect::set_instance_property);
    godot::ClassDB::bind_method(godot::D_METHOD("set_instance_property_id", "container_id", "instance_id", "id", "values"), &LiberaFxEffect::set_instance_property_id);
    godot::ClassDB::bind_method(godot::D_METHOD("get_instance_property", "container_id", "instance_id", "name"), &LiberaFxEffect::get_instance_property);
    godot::ClassDB::bind_method(godot::D_METHOD("get_instance_property_id", "container_id", "instance_id", "id"), &LiberaFxEffect::get_instance_property_id);
    godot::ClassDB::bind_method(godot::D_METHOD("fire_instance_signal", "container_id", "instance_id", "name"), &LiberaFxEffect::fire_instance_signal);
    godot::ClassDB::bind_method(godot::D_METHOD("fire_instance_signal_id", "container_id", "instance_id", "id"), &LiberaFxEffect::fire_instance_signal_id);
    godot::ClassDB::bind_method(godot::D_METHOD("fire_instance_signal_value", "container_id", "instance_id", "name", "values", "kind"), &LiberaFxEffect::fire_instance_signal_value, DEFVAL(-1));
    godot::ClassDB::bind_method(godot::D_METHOD("fire_instance_signal_value_id", "container_id", "instance_id", "id", "values", "kind"), &LiberaFxEffect::fire_instance_signal_value_id, DEFVAL(-1));
    godot::ClassDB::bind_method(godot::D_METHOD("bind_script_action", "signal_name", "handler", "result_property"),
        &LiberaFxEffect::bind_script_action, String{});
    godot::ClassDB::bind_method(godot::D_METHOD("unbind_script_action", "signal_name"),
        &LiberaFxEffect::unbind_script_action);
    godot::ClassDB::bind_method(godot::D_METHOD("bind_signal", "name", "handler"), &LiberaFxEffect::bind_signal);
    godot::ClassDB::bind_method(godot::D_METHOD("unbind_signal", "name", "handler"), &LiberaFxEffect::unbind_signal);
    godot::ClassDB::bind_method(godot::D_METHOD("_dispatch_signal", "node_id"), &LiberaFxEffect::dispatch_signal);
    godot::ClassDB::bind_method(godot::D_METHOD("_set_node_parameter", "container_id", "node_id", "input_slot", "component", "is_int32", "int_value", "float_value"), &LiberaFxEffect::set_node_parameter);
    godot::ClassDB::bind_method(godot::D_METHOD("_apply_parameter_delta", "json_utf8"), &LiberaFxEffect::apply_parameter_delta);
    godot::ClassDB::bind_method(godot::D_METHOD("set_owner_matrix", "values"), &LiberaFxEffect::set_owner_matrix);
    godot::ClassDB::bind_method(godot::D_METHOD("get_effect_origin"), &LiberaFxEffect::get_effect_origin);
    godot::ClassDB::bind_method(godot::D_METHOD("set_effect_origin", "world_position"), &LiberaFxEffect::set_effect_origin);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_effect_origin"), &LiberaFxEffect::clear_effect_origin);
    godot::ClassDB::bind_static_method("LiberaFxEffect", godot::D_METHOD("name_id", "name"), &LiberaFxEffect::name_id);
    godot::ClassDB::bind_static_method("LiberaFxEffect", godot::D_METHOD("math_determinism_check"),
        &LiberaFxEffect::math_determinism_check);
    godot::ClassDB::bind_static_method("LiberaFxEffect", godot::D_METHOD("check_package_dependencies", "package_bytes"),
        &LiberaFxEffect::check_package_dependencies);
    godot::ClassDB::bind_static_method("LiberaFxEffect", godot::D_METHOD("_renderer_id"), &LiberaFxEffect::renderer_id);
    godot::ClassDB::bind_static_method("LiberaFxEffect", godot::D_METHOD("_parts_for_rendering_device", "package_bytes", "textures"),
        &LiberaFxEffect::parts_for_rendering_device);
    godot::ClassDB::bind_method(godot::D_METHOD("set_preview_transform", "values"), &LiberaFxEffect::set_preview_transform);
    godot::ClassDB::bind_method(godot::D_METHOD("get_preview_transform"), &LiberaFxEffect::get_preview_transform);
    godot::ClassDB::bind_method(godot::D_METHOD("copy_bindings_from", "source"), &LiberaFxEffect::copy_bindings_from);
    godot::ClassDB::bind_method(godot::D_METHOD("set_time_scale", "ratio"), &LiberaFxEffect::set_time_scale);
    godot::ClassDB::bind_method(godot::D_METHOD("get_time_scale"), &LiberaFxEffect::get_time_scale);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::FLOAT, "time_scale", godot::PROPERTY_HINT_RANGE, "0,4,0.01,or_greater"),
        "set_time_scale", "get_time_scale");
    godot::ClassDB::bind_method(godot::D_METHOD("set_render_interpolation", "on"), &LiberaFxEffect::set_render_interpolation);
    godot::ClassDB::bind_method(godot::D_METHOD("get_render_interpolation"), &LiberaFxEffect::get_render_interpolation);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "render_interpolation"), "set_render_interpolation", "get_render_interpolation");
    godot::ClassDB::bind_method(godot::D_METHOD("get_render_blend"), &LiberaFxEffect::get_render_blend);
    godot::ClassDB::bind_method(godot::D_METHOD("set_seed", "seed"), &LiberaFxEffect::set_seed);
    godot::ClassDB::bind_method(godot::D_METHOD("get_seed"), &LiberaFxEffect::get_seed);
    godot::ClassDB::bind_method(godot::D_METHOD("get_instance_seed"), &LiberaFxEffect::get_instance_seed);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_seed"), &LiberaFxEffect::clear_seed);
    godot::ClassDB::bind_method(godot::D_METHOD("set_override_seed", "on"), &LiberaFxEffect::set_override_seed);
    godot::ClassDB::bind_method(godot::D_METHOD("get_override_seed"), &LiberaFxEffect::get_override_seed);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "override_seed"), "set_override_seed", "get_override_seed");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "seed", godot::PROPERTY_HINT_RANGE, "0,4294967295,1"),
        "set_seed", "get_seed");
    // #289: game tags (the team's rules) and the time source.
    godot::ClassDB::bind_method(godot::D_METHOD("set_game_tags", "tags"), &LiberaFxEffect::set_game_tags);
    godot::ClassDB::bind_method(godot::D_METHOD("get_game_tags"), &LiberaFxEffect::get_game_tags);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::PACKED_STRING_ARRAY, "game_tags"), "set_game_tags", "get_game_tags");
    godot::ClassDB::bind_method(godot::D_METHOD("set_ignore_time_scale", "on"), &LiberaFxEffect::set_ignore_time_scale);
    godot::ClassDB::bind_method(godot::D_METHOD("get_ignore_time_scale"), &LiberaFxEffect::get_ignore_time_scale);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "ignore_time_scale"), "set_ignore_time_scale", "get_ignore_time_scale");
    godot::ClassDB::bind_method(godot::D_METHOD("get_effect_time"), &LiberaFxEffect::get_effect_time);
    godot::ClassDB::bind_method(godot::D_METHOD("get_effect_id"), &LiberaFxEffect::get_effect_id);
    godot::ClassDB::bind_method(godot::D_METHOD("set_coordinate_basis", "axis_x", "axis_y", "axis_z", "units_per_metre"), &LiberaFxEffect::set_coordinate_basis);
    godot::ClassDB::bind_method(godot::D_METHOD("convert_coordinates", "values", "kind", "to_host"), &LiberaFxEffect::convert_coordinates);
    godot::ClassDB::bind_method(godot::D_METHOD("set_property_spatial", "name", "kind", "values"), &LiberaFxEffect::set_property_spatial);
    godot::ClassDB::bind_method(godot::D_METHOD("set_property_spatial_id", "id", "kind", "values"), &LiberaFxEffect::set_property_spatial_id);
    godot::ClassDB::bind_method(godot::D_METHOD("set_mesh_binding", "asset_identity", "mesh"), &LiberaFxEffect::set_mesh_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("set_point_set_splines", "slot", "paths"), &LiberaFxEffect::set_point_set_splines);
    godot::ClassDB::bind_method(godot::D_METHOD("set_point_set_points", "slot", "positions", "colors"), &LiberaFxEffect::set_point_set_points,
        DEFVAL(godot::PackedColorArray()));
    godot::ClassDB::bind_method(godot::D_METHOD("set_bone_slots", "slots"), &LiberaFxEffect::set_bone_slots);
    godot::ClassDB::bind_method(godot::D_METHOD("get_bone_slots"), &LiberaFxEffect::get_bone_slots);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::DICTIONARY, "bone_slots"), "set_bone_slots", "get_bone_slots");
    godot::ClassDB::bind_method(godot::D_METHOD("set_bone_slot", "slot", "bones", "skeleton"), &LiberaFxEffect::set_bone_slot,
        DEFVAL(godot::NodePath()));
    godot::ClassDB::bind_method(godot::D_METHOD("clear_mesh_binding", "asset_identity"), &LiberaFxEffect::clear_mesh_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("set_texture_binding", "asset_identity", "texture"), &LiberaFxEffect::set_texture_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("set_material_binding", "asset_identity", "material"), &LiberaFxEffect::set_material_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_material_binding", "asset_identity"), &LiberaFxEffect::clear_material_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("get_gpu_error"), &LiberaFxEffect::get_gpu_error);
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_particles", "emitter"),
        &LiberaFxEffect::_test_read_gpu_particles);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_topology", "emitter", "topology"),
        &LiberaFxEffect::_test_read_gpu_topology);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_metaball", "emitter"),
        &LiberaFxEffect::_test_read_gpu_metaball);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_point_sets", "emitter"),
        &LiberaFxEffect::_test_read_gpu_point_sets);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_decals", "emitter"),
        &LiberaFxEffect::_test_read_gpu_decals);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_gpu_particle_sort", "particles", "outputs", "camera", "info"),
        &LiberaFxEffect::_test_gpu_particle_sort);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_cpu_scene_depth", "depth", "width", "height", "camera", "p00", "p11"),
        &LiberaFxEffect::_test_set_cpu_scene_depth);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_cpu_particles", "system_id"),
        &LiberaFxEffect::_test_read_cpu_particles);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_span_times"), &LiberaFxEffect::_test_span_times);
    godot::ClassDB::bind_static_method("LiberaFxEffect", godot::D_METHOD("_test_package_readings"), &LiberaFxEffect::_test_package_readings);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_clear_prepared_pools"), &LiberaFxEffect::_test_clear_prepared_pools);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_configuration_warnings"), &LiberaFxEffect::_test_configuration_warnings);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_model_vertices"), &LiberaFxEffect::_test_read_model_vertices);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_graphics_memory"), &LiberaFxEffect::_test_graphics_memory);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_break_clock"), &LiberaFxEffect::_test_break_clock);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_preview_clip"), &LiberaFxEffect::_test_preview_clip);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_shader_cache"), &LiberaFxEffect::_test_shader_cache);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_prepared_draws"), &LiberaFxEffect::_test_prepared_draws);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_gpu_dispatch_counts"), &LiberaFxEffect::_test_gpu_dispatch_counts);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_gpu_batching", "enabled"), &LiberaFxEffect::_test_set_gpu_batching);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_gpu_live_only", "enabled"), &LiberaFxEffect::_test_set_gpu_live_only);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_gpu_live_draw", "enabled"), &LiberaFxEffect::_test_set_gpu_live_draw);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_begin_gpu_world_batch"), &LiberaFxEffect::_test_begin_gpu_world_batch);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_trim_gpu_pools"), &LiberaFxEffect::_test_trim_gpu_pools);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_end_gpu_world_batch"), &LiberaFxEffect::_test_end_gpu_world_batch);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_release_gpu_world_batch"), &LiberaFxEffect::_test_release_gpu_world_batch);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_gpu_batch_memory"), &LiberaFxEffect::_test_gpu_batch_memory);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_cpu_sprite_parity"), &LiberaFxEffect::_test_cpu_sprite_parity);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_draw_batching", "enabled"), &LiberaFxEffect::_test_set_draw_batching);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_time_per_particle", "enabled"), &LiberaFxEffect::_test_set_time_per_particle);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_cpu_sprites_on_gpu", "enabled"), &LiberaFxEffect::_test_set_cpu_sprites_on_gpu);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_draw_batching"), &LiberaFxEffect::_test_draw_batching);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_cpu_model_parity"), &LiberaFxEffect::_test_cpu_model_parity);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_scene_depth", "depth", "width", "height", "rows", "p00", "p11"),
        &LiberaFxEffect::_test_set_scene_depth);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_scene_depth_info"), &LiberaFxEffect::_test_scene_depth_info);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_fluid_fields"),
        &LiberaFxEffect::_test_read_fluid_fields);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_fluid_3d"), &LiberaFxEffect::_test_read_fluid_3d);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_fluid_fields"), &LiberaFxEffect::_test_fluid_fields);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_fluid_times"), &LiberaFxEffect::_test_fluid_times);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_particle_fields"), &LiberaFxEffect::_test_particle_fields);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_lose_fluid_readbacks", "count"), &LiberaFxEffect::_test_lose_fluid_readbacks);
#endif
    godot::ClassDB::bind_method(godot::D_METHOD("get_render_stats"),
        &LiberaFxEffect::get_render_stats);
    godot::ClassDB::bind_method(godot::D_METHOD("get_statistics"),
        &LiberaFxEffect::get_statistics);
    godot::ClassDB::bind_method(godot::D_METHOD("get_prepared_pool_statistics"),
        &LiberaFxEffect::get_prepared_pool_statistics);
    godot::ClassDB::bind_method(godot::D_METHOD("trim_prepared_pools", "keep"),
        &LiberaFxEffect::trim_prepared_pools, DEFVAL(0));
    godot::ClassDB::bind_method(godot::D_METHOD("get_playback_generation"),
        &LiberaFxEffect::get_playback_generation);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_texture_binding", "asset_identity"), &LiberaFxEffect::clear_texture_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("set_camera_path", "path"), &LiberaFxEffect::set_camera_path);
    godot::ClassDB::bind_method(godot::D_METHOD("get_camera_path"), &LiberaFxEffect::get_camera_path);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::NODE_PATH, "camera_path"),
        "set_camera_path", "get_camera_path");
    godot::ClassDB::bind_method(godot::D_METHOD("set_quality_tier_override", "tier"), &LiberaFxEffect::set_quality_tier_override);
    godot::ClassDB::bind_method(godot::D_METHOD("get_quality_tier_override"), &LiberaFxEffect::get_quality_tier_override);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "quality_tier_override", godot::PROPERTY_HINT_RANGE, "-1,4,1"),
        "set_quality_tier_override", "get_quality_tier_override");
    godot::ClassDB::bind_method(godot::D_METHOD("set_topology_backend", "backend"), &LiberaFxEffect::set_topology_backend);
    godot::ClassDB::bind_method(godot::D_METHOD("get_topology_backend"), &LiberaFxEffect::get_topology_backend);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "topology_backend", godot::PROPERTY_HINT_ENUM,
        "Project Default:-1,Parent:0,ComputeOnly:1"), "set_topology_backend", "get_topology_backend");
    godot::ClassDB::bind_method(godot::D_METHOD("get_topology_ribbons"), &LiberaFxEffect::get_topology_ribbons);
    godot::ClassDB::bind_method(godot::D_METHOD("set_skip_unseen_draws", "skip"), &LiberaFxEffect::set_skip_unseen_draws);
    godot::ClassDB::bind_method(godot::D_METHOD("get_skip_unseen_draws"), &LiberaFxEffect::get_skip_unseen_draws);
    godot::ClassDB::bind_method(godot::D_METHOD("_set_measure_draw_boxes", "measure"), &LiberaFxEffect::set_measure_draw_boxes);
    godot::ClassDB::bind_method(godot::D_METHOD("_get_preview_report"), &LiberaFxEffect::get_preview_report);
    godot::ClassDB::bind_method(godot::D_METHOD("_get_draw_boxes"), &LiberaFxEffect::get_draw_boxes);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "skip_unseen_draws"), "set_skip_unseen_draws", "get_skip_unseen_draws");
    godot::ClassDB::bind_method(godot::D_METHOD("get_draw_visibility"), &LiberaFxEffect::get_draw_visibility);
    godot::ClassDB::bind_method(godot::D_METHOD("set_runtime_profile", "path"), &LiberaFxEffect::set_runtime_profile);
    godot::ClassDB::bind_method(godot::D_METHOD("get_runtime_profile"), &LiberaFxEffect::get_runtime_profile);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::STRING, "runtime_profile", godot::PROPERTY_HINT_FILE, "*.lfxprofile"),
        "set_runtime_profile", "get_runtime_profile");
    // #376: the limits of one Spawnable Group.
    godot::ClassDB::bind_method(godot::D_METHOD("set_max_active_per_template", "count"), &LiberaFxEffect::set_max_active_per_template);
    godot::ClassDB::bind_method(godot::D_METHOD("get_max_active_per_template"), &LiberaFxEffect::get_max_active_per_template);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "max_active_per_template", godot::PROPERTY_HINT_RANGE, "0,4096,1"),
        "set_max_active_per_template", "get_max_active_per_template");
    godot::ClassDB::bind_method(godot::D_METHOD("set_memory_budget_bytes_per_template", "bytes"),
        &LiberaFxEffect::set_memory_budget_bytes_per_template);
    godot::ClassDB::bind_method(godot::D_METHOD("get_memory_budget_bytes_per_template"),
        &LiberaFxEffect::get_memory_budget_bytes_per_template);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "memory_budget_bytes_per_template", godot::PROPERTY_HINT_RANGE,
        "0,268435456,1024,or_greater,suffix:B"), "set_memory_budget_bytes_per_template", "get_memory_budget_bytes_per_template");
    godot::ClassDB::bind_method(godot::D_METHOD("set_render_view", "view"), &LiberaFxEffect::set_render_view);
    godot::ClassDB::bind_method(godot::D_METHOD("get_render_view"), &LiberaFxEffect::get_render_view);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::STRING, "render_view"), "set_render_view", "get_render_view");
    godot::ClassDB::bind_method(godot::D_METHOD("set_camera_cut_distance", "metres"), &LiberaFxEffect::set_camera_cut_distance);
    godot::ClassDB::bind_method(godot::D_METHOD("get_camera_cut_distance"), &LiberaFxEffect::get_camera_cut_distance);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::FLOAT, "camera_cut_distance"), "set_camera_cut_distance", "get_camera_cut_distance");
    godot::ClassDB::bind_method(godot::D_METHOD("set_camera_view", "view", "camera"), &LiberaFxEffect::set_camera_view);
    // #128 Owner Discontinuity (kept last: the group holds every property added after it).
    godot::ClassDB::bind_method(godot::D_METHOD("report_owner_discontinuity", "previous", "next", "kind"),
        &LiberaFxEffect::report_owner_discontinuity);
    godot::ClassDB::bind_method(godot::D_METHOD("report_owner_jump", "kind"), &LiberaFxEffect::report_owner_jump,
        DEFVAL(0));
    godot::ClassDB::bind_method(godot::D_METHOD("set_detect_reattach", "enabled"), &LiberaFxEffect::set_detect_reattach);
    godot::ClassDB::bind_method(godot::D_METHOD("get_detect_reattach"), &LiberaFxEffect::get_detect_reattach);
    godot::ClassDB::bind_method(godot::D_METHOD("set_teleport_distance", "metres"), &LiberaFxEffect::set_teleport_distance);
    godot::ClassDB::bind_method(godot::D_METHOD("get_teleport_distance"), &LiberaFxEffect::get_teleport_distance);
    godot::ClassDB::bind_method(godot::D_METHOD("set_detect_camera_cut", "enabled"), &LiberaFxEffect::set_detect_camera_cut);
    godot::ClassDB::bind_method(godot::D_METHOD("get_detect_camera_cut"), &LiberaFxEffect::get_detect_camera_cut);
    ADD_GROUP("Owner Discontinuity", "");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "detect_reattach"), "set_detect_reattach", "get_detect_reattach");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::FLOAT, "teleport_distance", godot::PROPERTY_HINT_RANGE,
        "0,10000,0.01,or_greater,suffix:m"), "set_teleport_distance", "get_teleport_distance");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "detect_camera_cut"), "set_detect_camera_cut", "get_detect_camera_cut");
    const auto event = godot::PropertyInfo(godot::Variant::OBJECT, "event", godot::PROPERTY_HINT_RESOURCE_TYPE,
        "LiberaFxGameIoEvent", godot::PROPERTY_USAGE_DEFAULT, "LiberaFxGameIoEvent");
    ADD_SIGNAL(godot::MethodInfo("signal_received", event));
    ADD_SIGNAL(godot::MethodInfo("property_changed", event));
    bindClipMethods();
}

} // namespace liberafx::godot_adapter
