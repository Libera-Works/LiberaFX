// LiberaEffectPlayer asset bindings and the Godot method bindings.
#include "LiberaFxGodotPlayer.h"

namespace liberafx::godot_adapter {

int LiberaEffectPlayer::set_mesh_binding(const String& identity, const Ref<Mesh>& mesh)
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

int LiberaEffectPlayer::copy_bindings_from(godot::Node* source)
{
    auto* other = Object::cast_to<LiberaEffectPlayer>(source);
    if (!Thread::is_main_thread() || !other || other == this) return code(Result::InvalidArgument);
    if (playback_) return code(Result::Busy);
    meshBindings_ = other->meshBindings_;
    textureBindings_ = other->textureBindings_;
    materialBindings_ = other->materialBindings_;
    return code(Result::Ok);
}

bool LiberaEffectPlayer::hasResourceBinding(host::EngineAssetKind kind, const std::string& identity) const
{
    switch (kind) {
    case host::EngineAssetKind::Model: return meshBindings_.count(identity) != 0;
    case host::EngineAssetKind::Texture: return textureBindings_.count(identity) != 0;
    default: return materialBindings_.count(identity) != 0;
    }
}

void LiberaEffectPlayer::bindResource(host::EngineAssetKind kind, const std::string& identity, const Ref<godot::Resource>& resource)
{
    if (identity.empty() || identity.size() > 512) return;
    if (kind == host::EngineAssetKind::Model) { if (auto mesh = Ref<Mesh>(resource); mesh.is_valid()) meshBindings_[identity] = mesh; }
    else if (kind == host::EngineAssetKind::Texture) { if (auto texture = Ref<Texture2D>(resource); texture.is_valid()) textureBindings_[identity] = texture; }
    else if (auto material = Ref<godot::Material>(resource); material.is_valid()) materialBindings_[identity] = material;
}

int LiberaEffectPlayer::clear_mesh_binding(const String& identity)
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

int LiberaEffectPlayer::set_texture_binding(const String& identity, const Ref<Texture2D>& texture)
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

int LiberaEffectPlayer::clear_texture_binding(const String& identity)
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

int LiberaEffectPlayer::set_material_binding(const String& identity, const Ref<godot::Material>& material)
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

int LiberaEffectPlayer::clear_material_binding(const String& identity)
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

void LiberaEffectPlayer::_bind_methods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("play", "bytecode", "duration"), &LiberaEffectPlayer::play, -1.0);
    godot::ClassDB::bind_method(godot::D_METHOD("play_package", "package_bytes", "duration"), &LiberaEffectPlayer::play_package, -1.0);
    godot::ClassDB::bind_method(godot::D_METHOD("advance", "delta"), &LiberaEffectPlayer::advance);
    godot::ClassDB::bind_method(godot::D_METHOD("advance_together", "others", "delta"), &LiberaEffectPlayer::advance_together);
    godot::ClassDB::bind_method(godot::D_METHOD("prewarm_package", "package_bytes", "capacity", "workers"), &LiberaEffectPlayer::prewarm_package, 16, 4);
    godot::ClassDB::bind_method(godot::D_METHOD("stop"), &LiberaEffectPlayer::stop);
    godot::ClassDB::bind_method(godot::D_METHOD("pause"), &LiberaEffectPlayer::pause);
    godot::ClassDB::bind_method(godot::D_METHOD("resume"), &LiberaEffectPlayer::resume);
    godot::ClassDB::bind_method(godot::D_METHOD("is_paused"), &LiberaEffectPlayer::is_paused);
    godot::ClassDB::bind_method(godot::D_METHOD("is_playing"), &LiberaEffectPlayer::is_playing);
    godot::ClassDB::bind_method(godot::D_METHOD("is_playing_asset_override"), &LiberaEffectPlayer::is_playing_asset_override);
    godot::ClassDB::bind_method(godot::D_METHOD("pop_cpu_particle_event"), &LiberaEffectPlayer::pop_cpu_particle_event);
    godot::ClassDB::bind_method(godot::D_METHOD("pop_scoped_cpu_particle_event", "container_id", "instance_id"),
        &LiberaEffectPlayer::pop_scoped_cpu_particle_event);
    godot::ClassDB::bind_method(godot::D_METHOD("read_value", "node_id"), &LiberaEffectPlayer::read_value);
    godot::ClassDB::bind_method(godot::D_METHOD("get_game_io_ports"), &LiberaEffectPlayer::get_game_io_ports);
    godot::ClassDB::bind_method(godot::D_METHOD("set_game_property", "name", "values"), &LiberaEffectPlayer::set_game_property);
    godot::ClassDB::bind_method(godot::D_METHOD("set_game_bool_property", "name", "value"), &LiberaEffectPlayer::set_game_bool_property);
    godot::ClassDB::bind_method(godot::D_METHOD("fire_game_signal", "name"), &LiberaEffectPlayer::fire_game_signal);
    godot::ClassDB::bind_method(godot::D_METHOD("fire_game_signal_value", "name", "values"), &LiberaEffectPlayer::fire_game_signal_value);
    godot::ClassDB::bind_method(godot::D_METHOD("fire_game_signal_at", "name", "position"), &LiberaEffectPlayer::fire_game_signal_at);
    godot::ClassDB::bind_method(godot::D_METHOD("fire_game_spatial_signal", "name", "kind", "values"), &LiberaEffectPlayer::fire_game_spatial_signal);
    godot::ClassDB::bind_method(godot::D_METHOD("finish", "seconds"), &LiberaEffectPlayer::finish, DEFVAL(-1.0));
    godot::ClassDB::bind_method(godot::D_METHOD("force_terminate"), &LiberaEffectPlayer::force_terminate);
    godot::ClassDB::bind_method(godot::D_METHOD("force_terminate_child", "container_id", "instance_id"), &LiberaEffectPlayer::force_terminate_child);
    godot::ClassDB::bind_method(godot::D_METHOD("set_instance_property", "container_id", "instance_id", "name", "values"), &LiberaEffectPlayer::set_instance_property);
    godot::ClassDB::bind_method(godot::D_METHOD("fire_instance_signal", "container_id", "instance_id", "name"), &LiberaEffectPlayer::fire_instance_signal);
    godot::ClassDB::bind_method(godot::D_METHOD("fire_instance_signal_value", "container_id", "instance_id", "name", "values", "kind"), &LiberaEffectPlayer::fire_instance_signal_value, DEFVAL(-1));
    godot::ClassDB::bind_method(godot::D_METHOD("bind_script_action", "signal_name", "handler", "result_property"),
        &LiberaEffectPlayer::bind_script_action, String{});
    godot::ClassDB::bind_method(godot::D_METHOD("unbind_script_action", "signal_name"),
        &LiberaEffectPlayer::unbind_script_action);
    godot::ClassDB::bind_method(godot::D_METHOD("dispatch_signal", "node_id"), &LiberaEffectPlayer::dispatch_signal);
    godot::ClassDB::bind_method(godot::D_METHOD("set_node_parameter", "container_id", "node_id", "input_slot", "component", "is_int32", "int_value", "float_value"), &LiberaEffectPlayer::set_node_parameter);
    godot::ClassDB::bind_method(godot::D_METHOD("apply_parameter_delta", "json_utf8"), &LiberaEffectPlayer::apply_parameter_delta);
    godot::ClassDB::bind_method(godot::D_METHOD("set_owner_matrix", "values"), &LiberaEffectPlayer::set_owner_matrix);
    godot::ClassDB::bind_method(godot::D_METHOD("get_effect_origin"), &LiberaEffectPlayer::get_effect_origin);
    godot::ClassDB::bind_method(godot::D_METHOD("set_effect_origin", "world_position"), &LiberaEffectPlayer::set_effect_origin);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_effect_origin"), &LiberaEffectPlayer::clear_effect_origin);
    godot::ClassDB::bind_static_method("LiberaEffectPlayer", godot::D_METHOD("math_determinism_check"),
        &LiberaEffectPlayer::math_determinism_check);
    godot::ClassDB::bind_static_method("LiberaEffectPlayer", godot::D_METHOD("check_package_dependencies", "package_bytes"),
        &LiberaEffectPlayer::check_package_dependencies);
    godot::ClassDB::bind_method(godot::D_METHOD("set_preview_transform", "values"), &LiberaEffectPlayer::set_preview_transform);
    godot::ClassDB::bind_method(godot::D_METHOD("get_preview_transform"), &LiberaEffectPlayer::get_preview_transform);
    godot::ClassDB::bind_method(godot::D_METHOD("copy_bindings_from", "source"), &LiberaEffectPlayer::copy_bindings_from);
    godot::ClassDB::bind_method(godot::D_METHOD("set_time_scale", "ratio"), &LiberaEffectPlayer::set_time_scale);
    godot::ClassDB::bind_method(godot::D_METHOD("get_time_scale"), &LiberaEffectPlayer::get_time_scale);
    godot::ClassDB::bind_method(godot::D_METHOD("set_render_interpolation", "on"), &LiberaEffectPlayer::set_render_interpolation);
    godot::ClassDB::bind_method(godot::D_METHOD("get_render_interpolation"), &LiberaEffectPlayer::get_render_interpolation);
    godot::ClassDB::bind_method(godot::D_METHOD("get_render_blend"), &LiberaEffectPlayer::get_render_blend);
    godot::ClassDB::bind_method(godot::D_METHOD("set_seed", "seed"), &LiberaEffectPlayer::set_seed);
    godot::ClassDB::bind_method(godot::D_METHOD("get_seed"), &LiberaEffectPlayer::get_seed);
    godot::ClassDB::bind_method(godot::D_METHOD("get_instance_seed"), &LiberaEffectPlayer::get_instance_seed);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "seed", godot::PROPERTY_HINT_RANGE, "0,4294967295,1"),
        "set_seed", "get_seed");
    // #289: game tags (the team's rules) and the time source.
    godot::ClassDB::bind_method(godot::D_METHOD("set_game_tags", "tags"), &LiberaEffectPlayer::set_game_tags);
    godot::ClassDB::bind_method(godot::D_METHOD("get_game_tags"), &LiberaEffectPlayer::get_game_tags);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::PACKED_STRING_ARRAY, "game_tags"), "set_game_tags", "get_game_tags");
    godot::ClassDB::bind_method(godot::D_METHOD("set_ignore_time_scale", "on"), &LiberaEffectPlayer::set_ignore_time_scale);
    godot::ClassDB::bind_method(godot::D_METHOD("get_ignore_time_scale"), &LiberaEffectPlayer::get_ignore_time_scale);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "ignore_time_scale"), "set_ignore_time_scale", "get_ignore_time_scale");
    godot::ClassDB::bind_method(godot::D_METHOD("get_effect_time"), &LiberaEffectPlayer::get_effect_time);
    godot::ClassDB::bind_method(godot::D_METHOD("set_coordinate_basis", "axis_x", "axis_y", "axis_z", "units_per_metre"), &LiberaEffectPlayer::set_coordinate_basis);
    godot::ClassDB::bind_method(godot::D_METHOD("convert_coordinates", "values", "kind", "to_host"), &LiberaEffectPlayer::convert_coordinates);
    godot::ClassDB::bind_method(godot::D_METHOD("set_game_spatial_property", "name", "kind", "values"), &LiberaEffectPlayer::set_game_spatial_property);
    godot::ClassDB::bind_method(godot::D_METHOD("set_mesh_binding", "asset_identity", "mesh"), &LiberaEffectPlayer::set_mesh_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("set_point_set_splines", "slot", "paths"), &LiberaEffectPlayer::set_point_set_splines);
    godot::ClassDB::bind_method(godot::D_METHOD("set_point_set_points", "slot", "positions", "colors"), &LiberaEffectPlayer::set_point_set_points,
        DEFVAL(godot::PackedColorArray()));
    godot::ClassDB::bind_method(godot::D_METHOD("clear_mesh_binding", "asset_identity"), &LiberaEffectPlayer::clear_mesh_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("set_texture_binding", "asset_identity", "texture"), &LiberaEffectPlayer::set_texture_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("set_material_binding", "asset_identity", "material"), &LiberaEffectPlayer::set_material_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("clear_material_binding", "asset_identity"), &LiberaEffectPlayer::clear_material_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("get_gpu_error"), &LiberaEffectPlayer::get_gpu_error);
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    godot::ClassDB::bind_method(godot::D_METHOD("_test_selected_gpu_spatial", "operation"),
        &LiberaEffectPlayer::_test_selected_gpu_spatial);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_particles", "emitter"),
        &LiberaEffectPlayer::_test_read_gpu_particles);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_topology", "emitter", "topology"),
        &LiberaEffectPlayer::_test_read_gpu_topology);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_metaball", "emitter"),
        &LiberaEffectPlayer::_test_read_gpu_metaball);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_point_sets", "emitter"),
        &LiberaEffectPlayer::_test_read_gpu_point_sets);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_gpu_decals", "emitter"),
        &LiberaEffectPlayer::_test_read_gpu_decals);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_gpu_particle_sort", "particles", "outputs", "camera", "info"),
        &LiberaEffectPlayer::_test_gpu_particle_sort);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_cpu_scene_depth", "depth", "width", "height", "camera", "p00", "p11"),
        &LiberaEffectPlayer::_test_set_cpu_scene_depth);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_cpu_particles", "system_id"),
        &LiberaEffectPlayer::_test_read_cpu_particles);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_span_times"), &LiberaEffectPlayer::_test_span_times);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_model_vertices"), &LiberaEffectPlayer::_test_read_model_vertices);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_break_clock"), &LiberaEffectPlayer::_test_break_clock);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_shader_cache"), &LiberaEffectPlayer::_test_shader_cache);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_gpu_dispatch_counts"), &LiberaEffectPlayer::_test_gpu_dispatch_counts);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_gpu_batching", "enabled"), &LiberaEffectPlayer::_test_set_gpu_batching);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_gpu_live_only", "enabled"), &LiberaEffectPlayer::_test_set_gpu_live_only);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_gpu_live_draw", "enabled"), &LiberaEffectPlayer::_test_set_gpu_live_draw);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_begin_gpu_world_batch"), &LiberaEffectPlayer::_test_begin_gpu_world_batch);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_trim_gpu_pools"), &LiberaEffectPlayer::_test_trim_gpu_pools);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_end_gpu_world_batch"), &LiberaEffectPlayer::_test_end_gpu_world_batch);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_release_gpu_world_batch"), &LiberaEffectPlayer::_test_release_gpu_world_batch);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_gpu_batch_memory"), &LiberaEffectPlayer::_test_gpu_batch_memory);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_cpu_sprite_parity"), &LiberaEffectPlayer::_test_cpu_sprite_parity);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_draw_batching", "enabled"), &LiberaEffectPlayer::_test_set_draw_batching);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_time_per_particle", "enabled"), &LiberaEffectPlayer::_test_set_time_per_particle);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_cpu_sprites_on_gpu", "enabled"), &LiberaEffectPlayer::_test_set_cpu_sprites_on_gpu);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_draw_batching"), &LiberaEffectPlayer::_test_draw_batching);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_cpu_model_parity"), &LiberaEffectPlayer::_test_cpu_model_parity);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_scene_depth", "depth", "width", "height", "rows", "p00", "p11"),
        &LiberaEffectPlayer::_test_set_scene_depth);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_scene_depth_info"), &LiberaEffectPlayer::_test_scene_depth_info);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_fluid_fields"),
        &LiberaEffectPlayer::_test_read_fluid_fields);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_read_fluid_3d"), &LiberaEffectPlayer::_test_read_fluid_3d);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_fluid_fields"), &LiberaEffectPlayer::_test_fluid_fields);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_disable_fluid_source_and_zero_forces"),
        &LiberaEffectPlayer::_test_disable_fluid_source_and_zero_forces);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_fluid_pressure_iterations", "iterations"),
        &LiberaEffectPlayer::_test_set_fluid_pressure_iterations);
    godot::ClassDB::bind_method(godot::D_METHOD("_test_set_fluid_draw_matrix", "values"),
        &LiberaEffectPlayer::_test_set_fluid_draw_matrix);
#endif
    godot::ClassDB::bind_method(godot::D_METHOD("get_render_stats"),
        &LiberaEffectPlayer::get_render_stats);
    godot::ClassDB::bind_method(godot::D_METHOD("get_effect_statistics"),
        &LiberaEffectPlayer::get_effect_statistics);
    godot::ClassDB::bind_method(godot::D_METHOD("get_prepared_pool_statistics"),
        &LiberaEffectPlayer::get_prepared_pool_statistics);
    godot::ClassDB::bind_method(godot::D_METHOD("trim_prepared_pools", "keep"),
        &LiberaEffectPlayer::trim_prepared_pools, DEFVAL(0));
    godot::ClassDB::bind_method(godot::D_METHOD("get_playback_generation"),
        &LiberaEffectPlayer::get_playback_generation);
    godot::ClassDB::bind_method(godot::D_METHOD("set_gpu_spawn_per_second", "value"),
        &LiberaEffectPlayer::set_gpu_spawn_per_second);
    godot::ClassDB::bind_method(godot::D_METHOD("get_gpu_spawn_per_second"),
        &LiberaEffectPlayer::get_gpu_spawn_per_second);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::FLOAT, "gpu_spawn_per_second"),
        "set_gpu_spawn_per_second", "get_gpu_spawn_per_second");
    godot::ClassDB::bind_method(godot::D_METHOD("clear_texture_binding", "asset_identity"), &LiberaEffectPlayer::clear_texture_binding);
    godot::ClassDB::bind_method(godot::D_METHOD("set_camera_path", "path"), &LiberaEffectPlayer::set_camera_path);
    godot::ClassDB::bind_method(godot::D_METHOD("get_camera_path"), &LiberaEffectPlayer::get_camera_path);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::NODE_PATH, "camera_path"),
        "set_camera_path", "get_camera_path");
    godot::ClassDB::bind_method(godot::D_METHOD("set_quality_tier", "tier"), &LiberaEffectPlayer::set_quality_tier);
    godot::ClassDB::bind_method(godot::D_METHOD("get_quality_tier"), &LiberaEffectPlayer::get_quality_tier);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "quality_tier", godot::PROPERTY_HINT_RANGE, "-1,4,1"),
        "set_quality_tier", "get_quality_tier");
    godot::ClassDB::bind_method(godot::D_METHOD("set_topology_backend", "backend"), &LiberaEffectPlayer::set_topology_backend);
    godot::ClassDB::bind_method(godot::D_METHOD("get_topology_backend"), &LiberaEffectPlayer::get_topology_backend);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "topology_backend", godot::PROPERTY_HINT_ENUM,
        "Project Default:-1,Parent:0,ComputeOnly:1"), "set_topology_backend", "get_topology_backend");
    godot::ClassDB::bind_method(godot::D_METHOD("get_topology_ribbons"), &LiberaEffectPlayer::get_topology_ribbons);
    godot::ClassDB::bind_method(godot::D_METHOD("set_skip_unseen_draws", "skip"), &LiberaEffectPlayer::set_skip_unseen_draws);
    godot::ClassDB::bind_method(godot::D_METHOD("get_skip_unseen_draws"), &LiberaEffectPlayer::get_skip_unseen_draws);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "skip_unseen_draws"), "set_skip_unseen_draws", "get_skip_unseen_draws");
    godot::ClassDB::bind_method(godot::D_METHOD("get_draw_visibility"), &LiberaEffectPlayer::get_draw_visibility);
    godot::ClassDB::bind_method(godot::D_METHOD("set_runtime_profile", "path"), &LiberaEffectPlayer::set_runtime_profile);
    godot::ClassDB::bind_method(godot::D_METHOD("get_runtime_profile"), &LiberaEffectPlayer::get_runtime_profile);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::STRING, "runtime_profile", godot::PROPERTY_HINT_FILE, "*.lfxprofile"),
        "set_runtime_profile", "get_runtime_profile");
    // #376: the limits of one Spawnable Group.
    godot::ClassDB::bind_method(godot::D_METHOD("set_max_active_per_template", "count"), &LiberaEffectPlayer::set_max_active_per_template);
    godot::ClassDB::bind_method(godot::D_METHOD("get_max_active_per_template"), &LiberaEffectPlayer::get_max_active_per_template);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "max_active_per_template", godot::PROPERTY_HINT_RANGE, "0,4096,1"),
        "set_max_active_per_template", "get_max_active_per_template");
    godot::ClassDB::bind_method(godot::D_METHOD("set_memory_budget_bytes_per_template", "bytes"),
        &LiberaEffectPlayer::set_memory_budget_bytes_per_template);
    godot::ClassDB::bind_method(godot::D_METHOD("get_memory_budget_bytes_per_template"),
        &LiberaEffectPlayer::get_memory_budget_bytes_per_template);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "memory_budget_bytes_per_template", godot::PROPERTY_HINT_RANGE,
        "0,268435456,1024,or_greater,suffix:B"), "set_memory_budget_bytes_per_template", "get_memory_budget_bytes_per_template");
    godot::ClassDB::bind_method(godot::D_METHOD("set_menu_camera_path", "path"), &LiberaEffectPlayer::set_menu_camera_path);
    godot::ClassDB::bind_method(godot::D_METHOD("get_menu_camera_path"), &LiberaEffectPlayer::get_menu_camera_path);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::NODE_PATH, "menu_camera_path"), "set_menu_camera_path", "get_menu_camera_path");
    godot::ClassDB::bind_method(godot::D_METHOD("set_camera_cut_distance", "metres"), &LiberaEffectPlayer::set_camera_cut_distance);
    godot::ClassDB::bind_method(godot::D_METHOD("get_camera_cut_distance"), &LiberaEffectPlayer::get_camera_cut_distance);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::FLOAT, "camera_cut_distance"), "set_camera_cut_distance", "get_camera_cut_distance");
    godot::ClassDB::bind_method(godot::D_METHOD("set_camera_view", "view", "camera"), &LiberaEffectPlayer::set_camera_view);
    // #128 Owner Discontinuity (kept last: the group holds every property added after it).
    godot::ClassDB::bind_method(godot::D_METHOD("report_owner_discontinuity", "previous", "next", "kind"),
        &LiberaEffectPlayer::report_owner_discontinuity);
    godot::ClassDB::bind_method(godot::D_METHOD("report_owner_jump", "kind"), &LiberaEffectPlayer::report_owner_jump,
        DEFVAL(0));
    godot::ClassDB::bind_method(godot::D_METHOD("set_detect_reattach", "enabled"), &LiberaEffectPlayer::set_detect_reattach);
    godot::ClassDB::bind_method(godot::D_METHOD("get_detect_reattach"), &LiberaEffectPlayer::get_detect_reattach);
    godot::ClassDB::bind_method(godot::D_METHOD("set_teleport_distance", "metres"), &LiberaEffectPlayer::set_teleport_distance);
    godot::ClassDB::bind_method(godot::D_METHOD("get_teleport_distance"), &LiberaEffectPlayer::get_teleport_distance);
    godot::ClassDB::bind_method(godot::D_METHOD("set_detect_camera_cut", "enabled"), &LiberaEffectPlayer::set_detect_camera_cut);
    godot::ClassDB::bind_method(godot::D_METHOD("get_detect_camera_cut"), &LiberaEffectPlayer::get_detect_camera_cut);
    ADD_GROUP("Owner Discontinuity", "");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "detect_reattach"), "set_detect_reattach", "get_detect_reattach");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::FLOAT, "teleport_distance", godot::PROPERTY_HINT_RANGE,
        "0,10000,0.01,or_greater,suffix:m"), "set_teleport_distance", "get_teleport_distance");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "detect_camera_cut"), "set_detect_camera_cut", "get_detect_camera_cut");
    ADD_SIGNAL(godot::MethodInfo("game_io_event",
        godot::PropertyInfo(godot::Variant::DICTIONARY, "event")));
    ADD_SIGNAL(godot::MethodInfo("cpu_particle_events_ready"));
}

} // namespace liberafx::godot_adapter
