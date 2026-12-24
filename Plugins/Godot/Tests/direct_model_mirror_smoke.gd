extends SceneTree

# Direct Draw models with mirrored placements draw outside-in, never inside-out.
#
# Godot reverses culling per RenderingServer instance (from its transform's determinant), not per
# MultiMesh member. The CPU model renderer therefore draws members whose placement has a negative
# determinant from a second, mirrored MultiMesh (CpuParticleRenderInstance::mirrorMultiMesh).
#
# Fixtures (dotnet run --project Tests -- --spawnable-package-binary <dir>/spawnable.lfxp):
#   adapter.lfxp + adapter.ids.json      spawnable.adapter.*: a root Cube Direct Draw
#   opaque-mirrored-local.lfxp           spawnable.opaque-mirrored-local.lfxp: Draw Matrix scale (-1, 1, 1)
#   model-mirrored-render.lfxp           spawnable.model-mirrored-render.lfxp: Render Graph scale (-1, 1, 1)
# The Cube is a closed box drawn with back-face culling and coloured by its view-space normal:
# red where the visible surface faces the camera, green where it faces away (an inside-out box).
# Needs real graphics and LIBERAFX_PIXEL_ARTIFACTS.

const SIZE := Vector2i(160, 160)
var artifact_dir := ""


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	artifact_dir = OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
	if not check(not artifact_dir.is_empty() and DisplayServer.get_name() != "headless",
			"Real graphics and an isolated artifact directory are required"):
		return
	var extension := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(extension):
		if not check(GDExtensionManager.load_extension(extension) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension loaded"):
			return
	print("OBS graphics: ", RenderingServer.get_video_adapter_name())
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	viewport.world_3d.environment = environment
	root.add_child(viewport)
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 3.0
	viewport.add_child(camera)
	camera.make_current()

	var shader := Shader.new()
	shader.code = """shader_type spatial;
render_mode unshaded, cull_back;
void fragment() {
	ALBEDO = NORMAL.z > 0.0 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
}"""
	var material := ShaderMaterial.new()
	material.shader = shader
	var cube := BoxMesh.new()
	cube.material = material
	var far_away := BoxMesh.new()
	far_away.size = Vector3(0.001, 0.001, 0.001)

	var local_stats := {}
	for fixture in ["adapter", "opaque-mirrored-local", "model-mirrored-render"]:
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		viewport.add_child(player)
		if not check(player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", cube) == 0 and
				player.set_mesh_binding("/Game/Tests/Transparent", far_away) == 0 and
				player._play_package(FileAccess.get_file_as_bytes("res://%s.lfxp" % fixture)) == 0,
				"%s loads with a bound one-sided-culled cube" % fixture):
			return
		player.set_process_internal(false)
		if not check(player._advance(0.01) == 0, "%s advances" % fixture):
			return
		var stats: Dictionary = player.get_render_stats()
		print("OBS ", fixture, " stats: cpu batches ", stats.get("cpu_multimesh_batches"), ", mirrored batches ",
			stats.get("cpu_mirrored_model_batches"), ", mirrored members ", stats.get("cpu_mirrored_model_members"),
			", GPU-built models ", stats.get("cpu_model_gpu_draws", 0))
		# #285 stage 2: with a RenderingDevice the models take the GPU route, whose mirror pass splits the members on
		# the GPU (the member count is not known on the CPU; the pictures below check both sides).
		var gpu_route: bool = int(stats.get("cpu_model_gpu_draws", 0)) > 0
		if not check(gpu_route == (RenderingServer.get_rendering_device() != null),
				"%s: CPU models take the GPU route exactly when there is a RenderingDevice" % fixture):
			return
		# Every Direct Draw is one MultiMesh (its mirrored members a second one).
		if not check(stats.get("cpu_multimesh_batches", 0) >= 1, "%s draws its Direct Draws as MultiMeshes" % fixture):
			return
		for side in [1.0, -1.0]:
			camera.position = Vector3(0, 0, 5 * side)
			camera.rotation = Vector3(0, 0 if side > 0 else PI, 0)
			var image := await capture(viewport, "%s-%s" % [fixture, "front" if side > 0 else "back"])
			var counts := count_colors(image)
			print("OBS ", fixture, " from ", "+z" if side > 0 else "-z", ": ", counts)
			if not check(counts.red > 200 and counts.green * 50 <= counts.red,
					"%s faces the camera from %s (red %d, green %d)" % [fixture, "+z" if side > 0 else "-z", counts.red, counts.green]):
				return
		if fixture == "opaque-mirrored-local":
			local_stats = stats
		elif fixture == "model-mirrored-render" and not gpu_route:
			# The same two models; mirroring the Cube's Render Graph scale moves it to the other MultiMesh.
			if not check(stats.get("cpu_multimesh_batches") == local_stats.get("cpu_multimesh_batches") and
					absi(stats.get("cpu_mirrored_model_members") - local_stats.get("cpu_mirrored_model_members")) == 1,
					"A mirrored Render Graph scale changes which MultiMesh draws the Cube"):
				return
		player.stop()
		player.queue_free()
		await process_frame
	viewport.queue_free()
	await process_frame
	print("PASS: Godot draws Direct Draw models with mirrored placements outside-in")
	quit(0)


func capture(viewport: SubViewport, label: String) -> Image:
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(image, "image")
	image.save_png(artifact_dir.path_join(label + ".png"))
	return image


func count_colors(image: Image) -> Dictionary:
	var counts := {"red": 0, "green": 0}
	for y in range(image.get_height()):
		for x in range(image.get_width()):
			var color := image.get_pixel(x, y)
			if color.r > 0.5 and color.g < 0.2:
				counts.red += 1
			elif color.g > 0.5 and color.r < 0.2:
				counts.green += 1
	return counts


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
