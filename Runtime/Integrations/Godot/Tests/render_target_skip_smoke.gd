extends SceneTree

# Render targets (docs/design/post-process.md §2.1) until Godot implements them (§5 R3): a renderer under a
# Render Texture target is skipped, not drawn into the scene; Framebuffer renderers draw as before.
# Fixtures: CommentImageSmokeTests --render-target-fixtures <dir> (framebuffer-default, cpu-, gpu- and
# direct-distortion.lfxp, whose sprites sit under the Distortion target). Needs a real window (GPU sprites);
# set LIBERAFX_PIXEL_ARTIFACTS to keep the captures.
const SIZE := Vector2i(256, 256)
var artifact_dir := ""


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	artifact_dir = OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	if not check(DisplayServer.get_name() != "headless", "A real display backend is required"):
		return
	if not await exercise("framebuffer-default", true):
		return
	for name in ["cpu-distortion", "gpu-distortion", "direct-distortion"]:
		if not await exercise(name, false):
			return
	print("PASS: Godot draws Framebuffer renderers and skips renderers under a Render Texture target")
	quit(0)


func exercise(name: String, drawn: bool) -> bool:
	var package := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
	if not check(not package.is_empty(), name + ": compiler fixture exists"):
		return false
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	viewport.world_3d.environment = environment
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 16.0
	camera.position = Vector3(0, 0, 20)
	camera.far = 100.0
	viewport.add_child(camera)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	if not check(player != null, name + ": extension class loaded"):
		return false
	viewport.add_child(player)
	if not check(player.play_package(package) == 0 and player.is_playing(), name + ": package loads and plays"):
		return false
	player.set_process(false)
	# GPU particles emit one per second: advance past the first births.
	var steps := 120
	for i in range(steps):
		if not check(player.advance(2.0 / steps) == 0, name + ": package advances"):
			return false
		await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	var stats: Dictionary = player.get_render_stats()
	var image := viewport.get_texture().get_image()
	var count := 0
	for y in range(image.get_height()):
		for x in range(image.get_width()):
			var color := image.get_pixel(x, y)
			if maxf(color.r, maxf(color.g, color.b)) > 0.02:
				count += 1
	if not artifact_dir.is_empty():
		image.save_png(artifact_dir.path_join(name + ".png"))
	print("OBS ", name, ": pixels ", count, " stats ", stats)
	player.stop()
	player.queue_free()
	viewport.queue_free()
	if drawn:
		return check(count > 20 and stats.get("cpu_multimesh_batches", 0) >= 1,
				name + ": the Framebuffer sprite draws (pixels %d, %s)" % [count, stats])
	return check(count == 0 and stats.get("cpu_multimesh_batches", 0) == 0,
			name + ": a renderer under a Render Texture target draws nothing (pixels %d, %s)" % [count, stats])


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
