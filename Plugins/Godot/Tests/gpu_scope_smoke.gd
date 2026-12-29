extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")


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
	var child_state: PackedByteArray = (child_fields.state as PackedFloat32Array).to_byte_array()
	# Sprites are quad instances (sprite-materials.md): the kernel writes the Draw Matrix placed transform.
	var center := live_instance_origin(draw)
	if not check(GpuParticles.alive(child_state, 0) and absf(center.x - 250.0) < 10.0 and gpu_root.visible, "Draw Matrix placed the child particles"):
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
	print("PASS: Godot child ownership, replay, dispatch, draw Matrix and retirement")
	quit(0)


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
