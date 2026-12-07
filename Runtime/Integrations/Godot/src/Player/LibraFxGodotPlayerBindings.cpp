// LibraEffectPlayer asset bindings and the Godot method bindings.
#include "LibraFxGodotPlayer.h"

namespace liberafx::godot_adapter {

int LibraEffectPlayer::set_mesh_binding(const String& identity, const Ref<Mesh>& mesh)
{
    if (!Thread::is_main_thread()) {
        return code(Result::InvalidArgument);
    }
    if (playback_) {
        return code(Result::Busy);
    }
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
    meshBindings_[key] = mesh;
    return code(Result::Ok);
}

int LibraEffectPlayer::clear_mesh_binding(const String& identity)
{
    if (!Thread::is_main_thread()) {
        return code(Result::InvalidArgument);
    }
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

int LibraEffectPlayer::set_texture_binding(const String& identity, const Ref<Texture2D>& texture)
{
    if (!Thread::is_main_thread()) {
        return code(Result::InvalidArgument);
    }
    if (playback_) {
        return code(Result::Busy);
    }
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
    textureBindings_[key] = texture;
    return code(Result::Ok);
}

int LibraEffectPlayer::clear_texture_binding(const String& identity)
{
    if (!Thread::is_main_thread()) {
        return code(Result::InvalidArgument);
    }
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

int LibraEffectPlayer::set_material_binding(const String& identity, const Ref<godot::Material>& material)
{
    if (!Thread::is_main_thread() || !material.is_valid()) {
        return code(Result::InvalidArgument);
    }
    if (playback_) {
        return code(Result::Busy);
    }
    auto utf8 = identity.utf8();
    if (utf8.length() == 0 || utf8.length() > 512) {
        return code(Result::InvalidArgument);
    }
    materialBindings_[std::string(utf8.get_data(), utf8.length())] = material;
    return code(Result::Ok);
}

int LibraEffectPlayer::clear_material_binding(const String& identity)
{
    if (!Thread::is_main_thread()) {
        return code(Result::InvalidArgument);
    }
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

void LibraEffectPlayer::_bind_methods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("play", "bytecode", "duration"), &LibraEffectPlayer::play, -1.0);
    godot::ClassDB::bind_method(godot::D_METHOD("play_package", "package_bytes", "duration"), &LibraEffectPlayer::play_package, -1.0);
    godot::ClassDB::bind_method(godot::D_METHOD("advance", "delta"), &LibraEffectPlayer::advance);
    godot::ClassDB::bind_method(godot::D_METHOD("prewarm_package", "package_bytes", "capacity", "workers"), &LibraEffectPlayer::prewarm_package, 256, 4);
    godot::ClassDB::bind_method(godot::D_METHOD("stop"), &LibraEffectPlayer::stop);
    godot::ClassDB::bind_method(godot::D_METHOD("pause"), &LibraEffectPlayer::pause);
    godot::ClassDB::bind_method(godot::D_METHOD("resume"), &LibraEffectPlayer::resume);
    godot::ClassDB::bind_method(godot::D_METHOD("is_paused"), &LibraEffectPlayer::is_paused);
    godot::ClassDB::bind_method(godot::D_METHOD("is_playing"), &LibraEffectPlayer::is_playing);
    godot::ClassDB::bind_method(godot::D_METHOD("pop_cpu_particle_event"), &LibraEffectPlayer::pop_cpu_particle_event);
    godot::ClassDB::bind_method(godot::D_METHOD("pop_scoped_cpu_particle_event", "container_id", "instance_id"),
        &LibraEffectPlayer::pop_scoped_cpu_particle_event);
    godot::ClassDB::bind_method(godot::D_METHOD("read_value", "node_id"), &LibraEffectPlayer::read_value);
    godot::ClassDB::bind_method(godot::D_METHOD("get_game_io_ports"), &LibraEffectPlayer::get_game_io_ports);
    godot::ClassDB::bind_method(godot::D_METHOD("set_game_property", "name", "values"), &LibraEffectPlayer::set_game_property);
    godot::ClassDB::bind_method(godot::D_METHOD("set_game_bool_property", "name", "value"), &LibraEffectPlayer::set_game_bool_property);
    godot::ClassDB::bind_method(godot::D_METHOD("fire_game_signal", "name"), &LibraEffectPlayer::fire_game_signal);
    godot::ClassDB::bind_method(godot::D_METHOD("request_natural_end"), &LibraEffectPlayer::request_natural_end);
    godot::ClassDB::bind_method(godot::D_METHOD("force_terminate"), &LibraEffectPlayer::force_terminate);
    godot::ClassDB::bind_method(godot::D_METHOD("force_terminate_child", "container_id", "instance_id"), &LibraEffectPlayer::force_terminate_child);
    godot::ClassDB::bind_method(godot::D_METHOD("set_instance_property", "container_id", "instance_id", "name", "values"), &LibraEffectPlayer::set_instance_property);
    godot::ClassDB::bind_method(godot::D_METHOD("fire_instance_signal", "container_id", "instance_id", "name"), &LibraEffectPlayer::fire_instance_signal);
    godot::ClassDB::bind_method(godot::D_METHOD("bind_script_action", "signal_name", "handler", "result_property"),
        &LibraEffectPlayer::bind_script_action, String{});
    godot::ClassDB::bind_method(godot::D_METHOD("unbind_script_action", "signal_name"),
        &LibraEffectPlayer::unbind_script_action);
    godot::ClassDB::bind_method(godot::D_METHOD("dispatch_signal", "node_id"), &LibraEffectPlayer::dispatch_signal);
    godot::ClassDB::bind_method(godot::D_METHOD("set_node_parameter", "container_id", "node_id", "input_slot", "component", "is_int32", "int_value", "float_value"), &LibraEffectPlayer::set_node_parameter);
    godot::ClassDB::bind_method(godot::D_METHOD("apply_parameter_delta", "json_utf8"), &LibraEffectPlayer::apply_parameter_delta);
    godot::ClassDB::bind_method(godot::D_METHOD("set_owner_matrix", "values"), &LibraEffectPlayer::set_owner_matrix);
    godot::ClassDB::bind_method(godot::D_METHOD("set_preview_offset", "values"), &LibraEffectPlayer::set_preview_offset);
    godot::ClassDB::bind_method(godot::D_METHOD("set_time_scale", "ratio"), &LibraEffectPlayer::set_time_scale);
    godot::ClassDB::bind_method(godot::D_METHOD("get_time_scale"), &LibraEffectPlayer::get_time_scale);
    godot::ClassDB::bind_method(godot::D_METHOD("get_effect_time"), &LibraEffectPlayer::get_effect_time);
    godot::ClassDB::bind_method(godot::D_METHOD("set_coordinate_basis", "axis_x", "axis_y", "axis_z", "units_per_metre"), &LibraEffectPlayer::set_coordinate_basis);
    godot::ClassDB::bind_method(godot::D_METHOD("convert_coordinates", "values", "kind", "to_host"), &LibraEffectPlayer::convert_coordinates);
    godot::ClassDB::bind_method(godot::D_METHOD("set_game_spatial_property", "name", "kind", "values"), &LibraEffectPlayer::set_game_spatial_property);
    godot::ClassDB::bind_method(godot::D_METHOD("set_mesh_binding", "asset_identity", "mesh"), &LibraEffectPlayer::set_mesh_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_mesh_binding", "asset_identity"), &LibraEffectPlayer::clear_mesh_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("set_texture_binding", "asset_identity", "texture"), &LibraEffectPlayer::set_texture_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("set_material_binding", "asset_identity", "material"), &LibraEffectPlayer::set_material_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_material_binding", "asset_identity"), &LibraEffectPlayer::clear_material_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("get_gpu_error"), &LibraEffectPlayer::get_gpu_error);
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    godot::ClassDB::bind_method(godot::D_METHOD("_test_selected_gpu_spatial", "operation"),
        &LibraEffectPlayer::_test_selected_gpu_spatial);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_particles", "emitter"),
        &LibraEffectPlayer::_test_read_gpu_particles);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_topology", "emitter", "topology"),
        &LibraEffectPlayer::_test_read_gpu_topology);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_cpu_particles", "system_id"),
        &LibraEffectPlayer::_test_read_cpu_particles);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_fluid_fields"),
        &LibraEffectPlayer::_test_read_fluid_fields);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_disable_fluid_source_and_zero_forces"),
        &LibraEffectPlayer::_test_disable_fluid_source_and_zero_forces);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_fluid_pressure_iterations", "iterations"),
        &LibraEffectPlayer::_test_set_fluid_pressure_iterations);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_fluid_draw_matrix", "values"),
        &LibraEffectPlayer::_test_set_fluid_draw_matrix);
#endif
    godot::ClassDB::bind_method(godot::D_METHOD("get_render_stats"),
        &LibraEffectPlayer::get_render_stats);
    godot::ClassDB::bind_method(godot::D_METHOD("get_playback_generation"),
        &LibraEffectPlayer::get_playback_generation);
    godot::ClassDB::bind_method(godot::D_METHOD("set_gpu_spawn_per_second", "value"),
        &LibraEffectPlayer::set_gpu_spawn_per_second);
    godot::ClassDB::bind_method(godot::D_METHOD("get_gpu_spawn_per_second"),
        &LibraEffectPlayer::get_gpu_spawn_per_second);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::FLOAT, "gpu_spawn_per_second"),
        "set_gpu_spawn_per_second", "get_gpu_spawn_per_second");
    godot::ClassDB::bind_method(godot::D_METHOD("clear_texture_binding", "asset_identity"), &LibraEffectPlayer::clear_texture_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("set_camera_path", "path"), &LibraEffectPlayer::set_camera_path);
    godot::ClassDB::bind_method(godot::D_METHOD("get_camera_path"), &LibraEffectPlayer::get_camera_path);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::NODE_PATH, "camera_path"),
        "set_camera_path", "get_camera_path");
    ADD_SIGNAL(godot::MethodInfo("game_io_event",
        godot::PropertyInfo(godot::Variant::DICTIONARY, "event")));
    ADD_SIGNAL(godot::MethodInfo("cpu_particle_events_ready"));
}

} // namespace liberafx::godot_adapter
