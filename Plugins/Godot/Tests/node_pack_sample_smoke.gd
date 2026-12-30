extends SceneTree

# #329: the sample project with nodes of its own (Samples/NodePack.Studio), converted and its shaders written by the converter as the
# page docs/site/node-packs.md says (regen-fixtures.py), plays in Godot.
# - Pulse: the row of GPU particles and the row of CPU particles, both sized by the pack's formula, are the same picture.
# - Wobble: each particle's height is the shader function of nodes/fx/shaders/wobble.lsl, computed here once more.
# Needs a real window.
const SIZE := Vector2i(256, 256)
const PIXELS := 32.0 # per metre
const STEP := 1.0 / 60.0
const COUNT := 16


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
	ProjectSettings.set_setting("libera_fx/shaders/project_interpreter", "res://node-pack-sample.lfxshaders")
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
	camera.size = SIZE.y / PIXELS
	camera.position = Vector3(0, 0, 20)
	camera.far = 100.0
	viewport.add_child(camera)
	camera.make_current()
	if not await pulse(viewport) or not await wobble(viewport):
		return
	print("PASS: the sample node pack plays: one formula on GPU and CPU particles, and a shader function")
	quit(0)


func start(viewport: SubViewport, name: String) -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(player)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://" + name + ".lfxp")) == 0, "%s plays: %s" % [name, player.get_gpu_error()]):
		return null
	player.set_process_internal(false)
	return player


func picture(viewport: SubViewport, player: Variant) -> Image:
	if not check(player._advance(STEP) == 0, "advances: %s" % player.get_gpu_error()):
		return null
	await process_frame
	await RenderingServer.frame_post_draw
	return viewport.get_texture().get_image()


# The rows are 2 m apart: 64 pixels.
func pulse(viewport: SubViewport) -> bool:
	var player: Variant = start(viewport, "node-pack-pulse")
	if player == null:
		return false
	var lit := {}
	for frame in range(1, 121):
		var image: Image = await picture(viewport, player)
		if image == null:
			return false
		if frame % 10 != 0:
			continue
		var count := 0
		for y in range(76, 117):
			for x in SIZE.x:
				var gpu := image.get_pixel(x, y)
				var cpu := image.get_pixel(x, y + 64)
				if not check(absf(gpu.r - cpu.r) + absf(gpu.g - cpu.g) + absf(gpu.b - cpu.b) < 0.04, "Pulse, frame %d, pixel (%d, %d): GPU %s, CPU %s" % [frame, x, y, gpu, cpu]):
					return false
				count += int(gpu.g > 0.1)
		lit[count] = true
		if not check(count > 100, "Pulse, frame %d: the particles are seen (%d pixels)" % [frame, count]):
			return false
	print("OBS pulse: lit pixels ", lit.keys())
	player.queue_free()
	await process_frame
	return check(lit.size() > 3, "Pulse: the sizes change")


func height(time: float) -> float:
	var t := time * 2.0
	return (2.0 * sin(t) + sin(t * 2.3)) / 3.0 * 1.5


func wobble(viewport: SubViewport) -> bool:
	var player: Variant = start(viewport, "node-pack-wobble")
	if player == null:
		return false
	var errors := [0.0, 0.0] # when a particle's first picture has the age of one step, and of none
	for frame in range(1, 121):
		var image: Image = await picture(viewport, player)
		if image == null:
			return false
		if frame % 10 != 0:
			continue
		for index in COUNT:
			var x := index * 0.5 - 3.75
			var middle := SIZE.x / 2.0 + x * PIXELS
			var sum := 0.0
			var weight := 0.0
			for column in range(int(middle) - 6, int(middle) + 6):
				for row in SIZE.y:
					var light := image.get_pixel(column, row).g
					sum += light * (row + 0.5)
					weight += light
			if not check(weight > 1.0, "Wobble, frame %d: particle %d is seen" % [frame, index]):
				return false
			var seen := (SIZE.y / 2.0 - sum / weight) / PIXELS
			for late in 2:
				errors[late] = maxf(errors[late], absf(seen - height((frame - late) * STEP + x * 0.2)))
	print("OBS wobble: largest distance from the function in metres ", errors)
	player.queue_free()
	return check(minf(errors[0], errors[1]) < 0.03, "Wobble: each particle is where the function says: %s" % [errors])
