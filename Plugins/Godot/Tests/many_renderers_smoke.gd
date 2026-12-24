extends SceneTree

# #420 many-renderers.lfxp (--effect-node-fixtures, Tests/ManyRenderersFixture.cs), as Unity's LiberaManyRenderersVerification
# and Unreal's Libera.Runtime.ManyRenderers: two renderers in one CPU Particle, seen straight from above. At z = 3 two
# sprites, red of 2 m at x = -1 and green of 1 m at x = 1.5; at z = -2 the same red sprite and a blue box of 1 m. Every shape is
# there in its own colour and size, and Stop leaves nothing. The sample CpuTrailLights (a sprite, a ribbon and a light in one
# system) plays and shows something, but not in Compatibility, which has no procedural textures.

const SIZE := 512
const METRES := 10.0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes(OS.get_environment("LIBERAFX_MANY_RENDERERS_FIXTURE"))
	if not check(not bytes.is_empty(), "many-renderers.lfxp exists"):
		return
	var viewport := SubViewport.new()
	viewport.size = Vector2i(SIZE, SIZE)
	viewport.own_world_3d = true
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var camera := scene(viewport)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(player)
	if not check(player._play_package(bytes) == 0, "many-renderers.lfxp plays: " + str(player.get_gpu_error())):
		return
	player.set_process_internal(false)
	for frame in range(10):
		if not check(player._advance(1.0 / 60.0) == 0, "Frame %d advances" % frame):
			return
		await process_frame
	var image := await picture(viewport, "many-renderers")
	for row in [[3.0, "green"], [-2.0, "blue"]]:
		if not shape(image, camera, -1.0, row[0], 2.0, "red") or not shape(image, camera, 1.5, row[0], 1.0, row[1]):
			return
	player.stop()
	image = await picture(viewport, "many-renderers-stopped")
	for at in [Vector2(-1, 3), Vector2(1.5, 3), Vector2(-1, -2), Vector2(1.5, -2)]:
		if not check(name_of(pixel(image, camera, at.x, at.y)) == "black", "Nothing is left at %s after Stop" % at):
			return
	if RenderingServer.get_rendering_device() == null:
		print("OBS: CpuTrailLights left out: Compatibility has no procedural textures")
	elif not await sample(viewport, player):
		return
	viewport.queue_free()
	await process_frame
	print("PASS: Godot draws every renderer of a system, each in its own colour and size")
	quit(0)


func sample(viewport: SubViewport, player: Variant) -> bool:
	var bytes := FileAccess.get_file_as_bytes(OS.get_environment("LIBERAFX_MANY_RENDERERS_SAMPLE"))
	if not check(player._play_package(bytes) == 0, "CpuTrailLights plays: " + str(player.get_gpu_error())):
		return false
	player.set_process_internal(false)
	for frame in range(60):
		if not check(player._advance(1.0 / 60.0) == 0, "CpuTrailLights: frame %d advances" % frame):
			return false
	var image: Image = await picture(viewport, "many-renderers-sample")
	var lit := 0
	for y in range(0, SIZE, 2):
		for x in range(0, SIZE, 2):
			lit += int(image.get_pixel(x, y).get_luminance() > 0.1)
	print("OBS: CpuTrailLights lights %d of %d pixels" % [lit, SIZE * SIZE / 4])
	if not check(lit > 50, "CpuTrailLights is drawn (%d pixels)" % lit):
		return false
	return true


# A square of `metres` at (x, z): its colour inside each edge, black outside.
func shape(image: Image, camera: Camera3D, x: float, z: float, metres: float, color: String) -> bool:
	for part in [[0.0, color], [0.4, color], [0.6, "black"]]:
		for side in [Vector2(1, 0), Vector2(-1, 0), Vector2(0, 1), Vector2(0, -1)]:
			var at: Vector2 = Vector2(x, z) + side * part[0] * metres
			var got := pixel(image, camera, at.x, at.y)
			if not check(name_of(got) == part[1], "The %s shape of %.0f m at (%.1f, %.1f): %s at %s, expected %s" % [
					color, metres, x, z, got, at, part[1]]):
				return false
	return true


func name_of(color: Color) -> String:
	var top := maxf(color.r, maxf(color.g, color.b))
	if top < 0.1:
		return "black"
	if color.r + color.g + color.b - top > 0.5 * top:
		return "mixed"
	return "red" if color.r == top else "green" if color.g == top else "blue"


# The effect's forward is Godot's -Z.
func pixel(image: Image, camera: Camera3D, x: float, z: float) -> Color:
	var at := camera.unproject_position(Vector3(x, 0, -z))
	return image.get_pixel(clampi(int(at.x), 0, SIZE - 1), clampi(int(at.y), 0, SIZE - 1))


func scene(viewport: SubViewport) -> Camera3D:
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-90, 0, 0)
	viewport.add_child(light)
	var plain := Environment.new()
	plain.background_mode = Environment.BG_COLOR
	plain.background_color = Color.BLACK
	plain.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	plain.ambient_light_color = Color.BLACK
	plain.ambient_light_energy = 0.0
	plain.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	plain.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var camera := Camera3D.new()
	camera.environment = plain
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = METRES
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(0, 10, 0), Vector3.ZERO, Vector3(0, 0, -1))
	camera.make_current()
	return camera


func picture(viewport: SubViewport, label: String) -> Image:
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	return load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), label)


func check(condition: bool, label: String) -> bool:
	if not condition:
		print("FAIL: " + label) # push_error goes to another file
		push_error("FAIL: " + label)
		quit(1)
	return condition
