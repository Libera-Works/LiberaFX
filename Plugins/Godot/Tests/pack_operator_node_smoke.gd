extends SceneTree

# #328 (docs/design/node-pack-contract.md, section 1.2): a node that is a pack's formula operator, drawn by Godot in the two places
# that compute it differently: a CPU particle's Update (built-in nodes that the converter made) and a GPU particle's Render Graph
# (the operator's own formula). Red is the pack's node over the particle's age, green the built-in Smoothstep, blue is 0:
# wherever something is lit, red equals green. Nothing of the pack is in the game.
# Fixtures: CommentImageSmokeTests --project-shader-fixtures <dir>, cpu/picture-cpu.lfxp and cpu/picture-gpu.lfxp.
# Needs a real window.
const SIZE := Vector2i(256, 256)


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		print("FAIL: ", message)
		push_error("FAIL: " + message)
		quit(1)
	return condition


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	if not check(DisplayServer.get_name() != "headless", "A real display backend is required"):
		return
	for name in ["pack-picture-cpu", "pack-picture-gpu"]:
		if not await picture(name):
			return
	print("PASS: a pack's formula node draws the built-in node's curve on a CPU graph and in a GPU Render Graph")
	quit(0)


func picture(name: String) -> bool:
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
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(player)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://" + name + ".lfxp")) == 0, "%s plays: %s" % [name, player.get_gpu_error()]):
		return false
	player.set_process_internal(false)
	var pixels: Variant = load("res://liberafx_test_pixels.gd")
	var lit := 0
	var between := 0
	for frame in range(1, 151):
		if not check(player._advance(1.0 / 60.0) == 0, "%s advances: %s" % [name, player.get_gpu_error()]):
			return false
		await process_frame
		if frame % 10 != 0:
			continue
		await RenderingServer.frame_post_draw
		var image := viewport.get_texture().get_image()
		var wrong: PackedInt32Array = pixels.where(image, func(color: Color) -> bool:
			return absf(color.r - color.g) > 0.012 or color.b > 0.012)
		if not check(wrong.is_empty(), "%s, frame %d: red is green and blue is 0 (%d pixels are not, the first %s)" % [name, frame, wrong.size(),
				image.get_pixel(wrong[0] % SIZE.x, wrong[0] / SIZE.x) if not wrong.is_empty() else ""]):
			return false
		lit += pixels.where(image, func(color: Color) -> bool: return color.g > 0.05).size()
		between += pixels.where(image, func(color: Color) -> bool: return color.g > 0.2 and color.g < 0.8).size()
	print("OBS %s: lit %d, between the curve's ends %d" % [name, lit, between])
	player.stop()
	player.queue_free()
	viewport.queue_free()
	return check(lit > 20 and between > 5, name + ": the curve is seen between its ends")
