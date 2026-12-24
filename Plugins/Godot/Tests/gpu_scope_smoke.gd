extends SceneTree


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	if not check(player != null, "Extension class loaded"):
		return
	root.add_child(player)
	var package := FileAccess.get_file_as_bytes("res://spawnable.godot-gpu-matrix.lfxp")
	if not check(player._play_package(package) == 0, "GPU package admitted: " + player.get_gpu_error()):
		return
	player.set_process_internal(false)
	if not check(player._advance(0.0) == 0 and player._advance(0.1) == 0,
			"Child GPU advance: " + player.get_gpu_error()):
		return
	var gpu_root := player.get_node_or_null("LiberaFxGpuRoot") as Node3D
	if not check(gpu_root != null and gpu_root.get_child_count() == 1, "One child emitter attached"):
		return
	var draw := gpu_root.get_child(0) as MultiMeshInstance3D
	if not check(draw != null and draw.multimesh.visible_instance_count > 0, "Child dispatch produced particles"):
		return
	var retired_output := sprite_material(draw).get_shader_parameter("particle_state") as Texture2DRD
	if not check(retired_output != null, "Child owns a presentation texture wrapper"):
		return
	await RenderingServer.frame_post_draw
	var child_fields: Dictionary = player._test_read_gpu_particles(0)
	if not check(child_fields.get("result", -1) == 0, "Test-only child state readback"):
		return
	if not check(child_fields.get("ownership_contract", false),
			"Config copy, owner move/assignment, relocation and partial-scope cleanup contract"):
		return
	if not check(child_fields.get("inactive_recording_contract", false) and
			child_fields.get("inactive_execution_observed", false) and
			child_fields.get("inactive_failure_observed", false) and
			child_fields.get("inactive_lease_contract", false) and
			child_fields.get("inactive_identity_receipt_contract", false) and
			child_fields.get("inactive_scope_lifetime_contract", false) and
			child_fields.get("selected_frame_commit_contract", false) and
			child_fields.get("selected_host_vm_clock_contract", false) and
			child_fields.get("selected_output_selection_contract", false) and
			child_fields.get("selected_image_header_contract", false) and
			child_fields.get("selected_frozen_flow_contract", false) and
			child_fields.get("selected_failed_image_empty_contract", false) and
			child_fields.get("inactive_update_observed", false) and
			(not child_fields.get("inactive_birth_requested", false) or
				child_fields.get("inactive_birth_observed", false)),
			"Inactive real simulation preserves active buffers/clocks and remains unattached: " +
			str(child_fields.get("inactive_recording_error", "")) + " / " +
			str(child_fields.get("selected_frame_commit_error", ""))):
		return
	var child_state: PackedFloat32Array = child_fields.state
	# Sprites are quad instances (sprite-materials.md): the kernel writes the Draw Matrix placed transform.
	var center := live_instance_origin(draw)
	if not check(child_state[17] != 0.0 and absf(center.x - 250.0) < 10.0 and gpu_root.visible, "Draw Matrix placed the child particles"):
		return
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	# Default sprites are 0.2 m across: frame the particle so it covers the middle pixel.
	camera.size = 3.0
	camera.position = Vector3(center.x, center.y, 100)
	camera.environment = Environment.new()
	camera.environment.background_mode = Environment.BG_COLOR
	camera.environment.background_color = Color.BLACK
	root.add_child(camera)
	camera.make_current()
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	var pixels := root.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(pixels, "pixels")
	var middle := pixels.get_pixel(pixels.get_width() / 2, pixels.get_height() / 2)
	if not check(middle.r > 0.1, "GPU billboard rendered at the Matrix-transformed camera center: %s" % middle):
		return
	# Real selected draws in an EXCLUSIVELY native-owned offscreen 3D scene.
	# CPU pixels only: no exported RID/material/texture alias. frame_post_draw
	# paces rendering; it is NOT the post-detach GPU completion witness.
	var spatial: Dictionary = player._test_selected_gpu_spatial(0) # begin
	if not check(spatial.get("result", -1) == 0 and
			spatial.get("spatial_exclusive_offscreen_only", false) and
			not spatial.get("spatial_scene_node_attachment_supported", true),
			"Exclusive selected scene prepared: " + str(spatial.get("error", ""))):
		return
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	spatial = player._test_selected_gpu_spatial(2) # read actual spatial pixels
	if not check(spatial.get("result", -1) == 0 and
			spatial.get("spatial_selector", 0) == 5 and spatial.get("spatial_elapsed", 0) == 1.0 and
			spatial.get("spatial_draw_calls", 0) > 0 and has_white_spatial_pixels(spatial),
			"Matching simulation/Host generation renders: " + str(spatial.get("error", ""))):
		return
	var first_pixels: PackedByteArray = spatial.spatial_rgba
	var first_host_generation: int = spatial.get("spatial_host_generation", 0)
	if not check(first_host_generation > 0 and spatial.get("spatial_host_revision", 0) == 2 and
			spatial.get("spatial_host_pending_events", -1) == 0,
			"Actual private Host generation/revision and empty selected batch"):
		return
	spatial = player._test_selected_gpu_spatial(13)
	if not check(spatial.get("result", -1) == 0 and spatial.get("spatial_reentry_rejected", false),
			"Recursive private operation rejected before native work"):
		return
	spatial = player._test_selected_gpu_spatial(12)
	if not check(spatial.get("result", -1) == 0 and spatial.get("spatial_untracked_alias_rejected", false),
			"Untracked Scene/resource escape and forged registry provenance rejected"):
		return
	if not check(player._test_selected_gpu_spatial(9).get("result", -1) == 0,
			"Register another real native scene sharing the same particle material/image"):
		return
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	spatial = player._test_selected_gpu_spatial(10)
	if not check(spatial.get("result", -1) == 0 and spatial.spatial_rgba == first_pixels and
			spatial.get("spatial_host_generation", 0) == first_host_generation and
			spatial.get("spatial_host_revision", 0) == 2 and
			spatial.get("spatial_selector", 0) == 5 and spatial.get("spatial_alias_current", false),
			"Registered alias draws identical actual pixels from the same generation"):
		return
	spatial = player._test_selected_gpu_spatial(8) # abort AFTER native preparation
	if not check(spatial.get("result", -1) == 0 and
			spatial.get("spatial_prepared_abort_observed", false) and
			spatial.get("spatial_consumers_pending", -1) == 2,
			"Prepared native candidate abort drains only the unselected cohort"):
		return
	var completed_before: int = spatial.spatial_consumers_completed
	spatial = player._test_selected_gpu_spatial(2)
	if not check(spatial.get("result", -1) == 0 and spatial.spatial_rgba == first_pixels and
			spatial.get("spatial_elapsed", 0) == 1.0 and spatial.get("spatial_selector", 0) == 5,
			"Native preparation abort preserves previous pixels and Host/selector"):
		return
	if not check(player._test_selected_gpu_spatial(3).get("result", -1) == 0, "Retain first spatial generation"):
		return
	spatial = player._test_selected_gpu_spatial(1) # simulation + VM + scene commit
	if not check(spatial.get("result", -1) == 0 and
			spatial.get("spatial_consumers_completed", -1) == completed_before and
			not spatial.get("spatial_held_current", true) and not spatial.get("spatial_alias_current", true) and
			player._test_selected_gpu_spatial(10).get("result", 0) != 0,
			"Old spatial lease revoked but scene/mesh/particle owner still pinned"):
		return
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	spatial = player._test_selected_gpu_spatial(2)
	if not check(spatial.get("result", -1) == 0 and spatial.get("spatial_selector", 0) == 6 and
			spatial.get("spatial_elapsed", 0) == 1.125 and has_white_spatial_pixels(spatial),
			"Second selected real spatial generation"):
		return
	var prior_pixels: PackedByteArray = spatial.spatial_rgba
	spatial = player._test_selected_gpu_spatial(5) # REAL GPU seal fails
	if not check(spatial.get("result", -1) == 0 and spatial.get("spatial_gpu_reject_observed", false),
			"GPU rejection did not publish a candidate scene: " + str(spatial.get("error", ""))):
		return
	spatial = player._test_selected_gpu_spatial(2)
	if not check(spatial.get("result", -1) == 0 and spatial.spatial_rgba == prior_pixels and
			spatial.get("spatial_elapsed", 0) == 1.125 and spatial.get("spatial_selector", 0) == 6,
			"GPU failure preserves old scene pixels, selector and Host clock"):
		return
	spatial = player._test_selected_gpu_spatial(6) # stop; extra old lease remains
	if not check(spatial.get("result", -1) == 0 and spatial.get("spatial_consumers_pending", -1) == 2 and
			spatial.get("spatial_consumers_completed", -1) == completed_before + 1 and
			player._test_selected_gpu_spatial(2).get("result", 0) != 0,
			"Stop detaches scenes, denies reads and keeps the final leased cohort"):
		return
	spatial = player._test_selected_gpu_spatial(4) # alias still pins the common image/Host
	if not check(spatial.get("result", -1) == 0 and spatial.get("spatial_consumers_pending", -1) == 1 and
			spatial.get("spatial_consumers_completed", -1) == completed_before + 2,
			"Releasing the primary lease does not release its remaining image alias"):
		return
	spatial = player._test_selected_gpu_spatial(11) # final alias -> real GPU wait
	if not check(spatial.get("result", -1) == 0 and spatial.get("spatial_consumers_pending", -1) == 0 and
			spatial.get("spatial_consumers_completed", -1) == completed_before + 3 and
			spatial.get("spatial_retirements_unproved", -1) == 0,
			"Final consumer release completes native detach and actual GPU wait"):
		return
	if not check(player._test_selected_gpu_spatial(7).get("result", -1) == 0, "Reset private spatial session"):
		return
	if not check(player._test_selected_gpu_spatial(0).get("result", -1) == 0, "Fresh alias registry"):
		return
	for alias_cycle in 3: # Four monotonic slots including the primary consumer.
		if not check(player._test_selected_gpu_spatial(9).get("result", -1) == 0 and
				player._test_selected_gpu_spatial(11).get("result", -1) == 0,
				"Registered native alias lifecycle %d" % alias_cycle):
			return
	if not check(player._test_selected_gpu_spatial(9).get("result", 0) != 0,
			"Expired weak alias slots are not reused as a false GPU-completion proof"):
		return
	spatial = player._test_selected_gpu_spatial(7)
	if not check(spatial.get("result", -1) == 0 and spatial.get("spatial_consumers_pending", -1) == 0,
			"All bounded registry consumers complete before resource release"):
		return
	for reset_cycle in 2:
		if not check(player._test_selected_gpu_spatial(0).get("result", -1) == 0,
				"Fresh native scene after reset %d" % reset_cycle):
			return
		spatial = player._test_selected_gpu_spatial(7)
		if not check(spatial.get("result", -1) == 0 and
				spatial.get("spatial_consumers_pending", -1) == 0 and
				spatial.get("spatial_retirements_unproved", -1) == 0,
				"Reset releases active native scene through GPU completion"):
			return
	# Real root Host force events, not synthetic batch DATA. GPU receipt/fence
	# completes before publication; event ACK still is NOT final-consumer proof.
	for force_cycle in 2:
		if not check(player._test_selected_gpu_spatial(0).get("result", -1) == 0 and
				player._test_selected_gpu_spatial(3).get("result", -1) == 0 and
				player._test_selected_gpu_spatial(9).get("result", -1) == 0 and
				player._test_selected_gpu_spatial(1).get("result", -1) == 0,
				"Prepare real force scenario with older held native aliases"):
			return
		spatial = player._test_selected_gpu_spatial(18)
		if not check(spatial.get("result", -1) == 0 and
				spatial.get("host_force_abort_preserved_source", false) and
				not spatial.get("host_terminal", true) and spatial.get("host_pending_events_live", -1) == 0,
				"Failed actual GPU force seal publishes neither Host event nor terminal presentation"):
			return
		# The freshly prepared scene draws on the next frames; the failed seal must leave it presentable.
		await RenderingServer.frame_post_draw
		await RenderingServer.frame_post_draw
		if not check(player._test_selected_gpu_spatial(2).get("result", -1) == 0,
				"Failed actual GPU force seal keeps the selected scene presentable"):
			return
		spatial = player._test_selected_gpu_spatial(14)
		if not check(spatial.get("result", -1) == 0 and spatial.get("host_terminal", false) and
				spatial.get("host_pending_events_live", -1) == 1 and
				not spatial.get("host_event_ack_is_gpu_completion", true) and
				player._test_selected_gpu_spatial(2).get("result", 0) != 0 and
				player._test_selected_gpu_spatial(10).get("result", 0) != 0,
				"Real terminal cohort has an owned event and no particle/native presentation admission"):
			return
		spatial = player._test_selected_gpu_spatial(15)
		if not check(spatial.get("result", -1) == 0 and spatial.get("host_event_kind", 0) == 5 and
				spatial.get("host_event_sequence", 0) == 1 and spatial.get("host_event_instance", -1) == 0 and
				spatial.get("host_event_time", 0) == 1.125 and
				player._test_selected_gpu_spatial(15).get("result", 0) != 0 and
				player._test_selected_gpu_spatial(17).get("result", 0) != 0,
				"Actual Host ForceTerminated copy has exact time/order and rejects duplicate claim/future ACK"):
			return
		if force_cycle == 0:
			spatial = player._test_selected_gpu_spatial(16)
			if not check(spatial.get("result", -1) == 0 and spatial.get("host_pending_events_live", -1) == 0 and
					player._test_selected_gpu_spatial(16).get("result", -1) == 0 and
					player._test_selected_gpu_spatial(15).get("result", 0) != 0 and
					player._test_selected_gpu_spatial(1).get("result", 0) != 0,
					"Live ACK and idempotent duplicate do not resume a terminal Host or fabricate another event"):
				return
		if not check(player._test_selected_gpu_spatial(6).get("result", -1) == 0 and
				player._test_selected_gpu_spatial(16).get("result", 0) != 0 and
				player._test_selected_gpu_spatial(4).get("result", -1) == 0 and
				player._test_selected_gpu_spatial(11).get("result", -1) == 0,
				"Stop invalidates ACKed/in-flight events; old GPU leases are released separately"):
			return
		spatial = player._test_selected_gpu_spatial(7)
		if not check(spatial.get("result", -1) == 0 and
				spatial.get("spatial_consumers_pending", -1) == 0 and
				spatial.get("spatial_retirements_unproved", -1) == 0,
				"Terminal reset completes independently tracked native consumer retirement"):
			return
	# Nonterminal real Host events, actual GPU IDs/plan and the owned topology
	# publish together. This exact private VM-pool fixture is not general child support.
	if not check(player._test_selected_gpu_spatial(20).get("result", -1) == 0,
			"Begin bounded normal-event fixture"):
		return
	spatial = player._test_selected_gpu_spatial(19)
	if not check(spatial.get("result", -1) == 0 and spatial.get("gpu_topology_nodes", 0) == 1 and
			spatial.get("gpu_topology_edges", -1) == 0 and spatial.gpu_ribbon_vertices.size() == 0 and
			spatial.gpu_ribbon_indices.size() == 0 and not spatial.get("gpu_ribbon_copy_is_gpu_completion", true),
			"Actual GPU lifecycle ID reaches single-node topology and the real Ribbon CPU consumer"):
		return
	if not check(player._test_selected_gpu_spatial(21).get("result", -1) == 0,
			"Progressing VM signal generates actual Spawn in the candidate"):
		return
	spatial = player._test_selected_gpu_spatial(15)
	if not check(spatial.get("result", -1) == 0 and spatial.get("host_event_kind", 0) == 1 and
			not spatial.get("host_terminal", true) and spatial.get("host_event_time", 0) == 1.125 and
			player._test_selected_gpu_spatial(22).get("result", 0) != 0 and
			player._test_selected_gpu_spatial(16).get("result", -1) == 0,
			"Actual unACKed nonterminal Spawn blocks prepare until exact ACK"):
		return
	if not check(player._test_selected_gpu_spatial(22).get("result", -1) == 0,
			"Normal GPU/VM progress reaches the child lifetime deadline"):
		return
	spatial = player._test_selected_gpu_spatial(15)
	if not check(spatial.get("result", -1) == 0 and spatial.get("host_event_kind", 0) == 3 and
			spatial.get("host_event_time", 0) == 1.375 and
			player._test_selected_gpu_spatial(16).get("result", -1) == 0,
			"Actual Destroy precedes cleanup Stop"):
		return
	spatial = player._test_selected_gpu_spatial(15)
	if not check(spatial.get("result", -1) == 0 and spatial.get("host_event_kind", 0) == 2 and
			spatial.get("host_event_sequence", 0) == 2 and
			player._test_selected_gpu_spatial(7).get("result", -1) == 0 and
			player._test_selected_gpu_spatial(16).get("result", 0) != 0,
			"Reset invalidates an actual normal batch in flight"):
		return
	if not check(player._test_selected_gpu_spatial(20).get("result", -1) == 0 and
			player._test_selected_gpu_spatial(21).get("result", -1) == 0 and
			player._test_selected_gpu_spatial(15).get("result", -1) == 0 and
			player._test_selected_gpu_spatial(6).get("result", -1) == 0 and
			player._test_selected_gpu_spatial(16).get("result", 0) != 0 and
			player._test_selected_gpu_spatial(7).get("result", -1) == 0,
			"Stop invalidates an actual progressing Spawn cursor independently of reset"):
		return
	if not check(player._advance(2.0) == 0 and not draw.visible, "Child retirement hides its GPU draw immediately"):
		return
	# Godot 4.7.2's Texture2DRD keeps a cleared RID value, so check the device texture itself.
	await process_frame
	await process_frame
	if not check(not RenderingServer.get_rendering_device().texture_is_valid(retired_output.get_texture_rd_rid()),
			"Retirement frees the old presentation texture"):
		return
	if not check(not is_instance_valid(draw), "Retirement frees the draw node"):
		return
	if not check(player._test_selected_gpu_spatial(0).get("result", -1) == 0,
			"Active private scene for controller-destructor teardown"):
		return
	player.stop()
	await process_frame
	await process_frame
	# Reuse the same authored template after teardown; no live owner is copied.
	# Hold the old wrapper so pointer recycling cannot masquerade as isolation.
	for replay in 3:
		if not check(player._play_package(package) == 0, "Replay package admitted"):
			return
		player.set_process_internal(false)
		if not check(player._advance(0.0) == 0 and player._advance(0.1) == 0, "Replay child setup/dispatch"):
			return
		gpu_root = player.get_node_or_null("LiberaFxGpuRoot") as Node3D
		if not check(gpu_root != null and gpu_root.get_child_count() == 1, "Replay child attached"):
			return
		draw = gpu_root.get_child(0) as MultiMeshInstance3D
		var current_output := sprite_material(draw).get_shader_parameter("particle_state") as Texture2DRD
		if not check(current_output != null and current_output != retired_output and
				current_output.get_texture_rd_rid().is_valid(), "Replay owns fresh presentation resources"):
			return
		await RenderingServer.frame_post_draw
		var replay_fields: Dictionary = player._test_read_gpu_particles(0)
		if not check(replay_fields.get("result", -1) == 0 and replay_fields.get("ownership_contract", false),
				"Replay state and ownership readback"):
			return
		if not check(replay_fields.get("inactive_recording_contract", false) and
				replay_fields.get("inactive_lease_contract", false) and
				replay_fields.get("inactive_identity_receipt_contract", false) and
				replay_fields.get("inactive_scope_lifetime_contract", false) and
				replay_fields.get("selected_frame_commit_contract", false) and
				replay_fields.get("selected_output_selection_contract", false),
				"Replay inactive/selected snapshots retain isolated state: " +
				str(replay_fields.get("selected_frame_commit_error", ""))):
			return
		player.stop()
		if not check(not draw.visible, "Stop hides draw"):
			return
		retired_output = current_output
		await process_frame
		await process_frame
		if not check(not RenderingServer.get_rendering_device().texture_is_valid(current_output.get_texture_rd_rid()),
				"Stop frees the presentation texture"):
			return
		if not check(not is_instance_valid(draw), "Replay teardown frees draw node"):
			return
	var flow_package := FileAccess.get_file_as_bytes("res://spawnable.godot-flow-map.lfxp")
	if not check(player._play_package(flow_package) != 0, "FlowMap requires an explicit Godot texture binding"):
		return
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBAF)
	image.set_pixel(0, 0, Color(0.25, 0.25, 0, 1))
	image.set_pixel(1, 0, Color(0.75, 0.25, 0, 1))
	image.set_pixel(0, 1, Color(0.25, 0.75, 0, 1))
	image.set_pixel(1, 1, Color(0.75, 0.75, 0, 1))
	player.set_texture_binding("/Game/FX/T_GodotFlow.T_GodotFlow", ImageTexture.create_from_image(image))
	await process_frame
	if not check(player._play_package(flow_package) == 0, "FlowMap package admitted: " + player.get_gpu_error()):
		return
	player.set_process_internal(false)
	if not check(player._advance(0.1) == 0, "FlowMap dispatch: " + player.get_gpu_error()):
		return
	gpu_root = player.get_node_or_null("LiberaFxGpuRoot") as Node3D
	if not check(gpu_root != null and gpu_root.get_child_count() == 1, "FlowMap root emitter attached"):
		return
	draw = gpu_root.get_child(0) as MultiMeshInstance3D
	if not check(draw != null and draw.multimesh.visible_instance_count > 0, "FlowMap produced particles"):
		return
	await RenderingServer.frame_post_draw
	var flow_fields: Dictionary = player._test_read_gpu_particles(0)
	if not check(flow_fields.get("result", -1) == 0, "Test-only FlowMap state readback"):
		return
	var flow_state: PackedFloat32Array = flow_fields.state
	var flow_center := Vector3(flow_state[0], flow_state[1], flow_state[2])
	# Clamped UV (2, -1) samples the corner texel (0.75, 0.25): signed normalized (0.5, -0.5).
	var flow_size := Color(flow_state[12], flow_state[13], 0, 0)
	if not check(is_zero_approx(flow_center.x) and is_equal_approx(flow_center.z, 0.5)
			and is_equal_approx(flow_size.r, 0.5) and is_equal_approx(flow_size.g, -0.5),
			"FlowMap world mapping and clamped UV sampling: center=%s size=%s" % [flow_center, flow_size]):
		return
	print("PASS: Godot child ownership, replay, dispatch, draw Matrix, retirement and FlowMap")
	quit(0)


func has_white_spatial_pixels(fields: Dictionary) -> bool:
	var rgba: PackedByteArray = fields.get("spatial_rgba", PackedByteArray())
	if rgba.size() != 64 * 64 * 4:
		return false
	for index in range(0, rgba.size(), 4):
		if rgba[index] > 64 and rgba[index + 1] > 64 and rgba[index + 2] > 64:
			return true
	return false


# The GPU sprite's material: the quad mesh's surface material (no material override).
func sprite_material(draw: MultiMeshInstance3D) -> ShaderMaterial:
	return draw.multimesh.mesh.surface_get_material(0) as ShaderMaterial


# The origin of the first live quad instance in the GPU-written MultiMesh buffer (dead slots are zero).
func live_instance_origin(draw: MultiMeshInstance3D) -> Vector3:
	var buffer := RenderingServer.multimesh_get_buffer(draw.multimesh.get_rid())
	for i in range(buffer.size() / 16):
		var row := buffer.slice(i * 16, i * 16 + 12)
		if row[0] != 0.0 or row[5] != 0.0 or row[10] != 0.0:
			return Vector3(row[3], row[7], row[11])
	return Vector3.INF


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
