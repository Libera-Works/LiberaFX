extends SceneTree

# #150 the Light Renderer (lights.lfxp, Tests/LightsFixture.cs): five white particles 1 m apart along x, each a light of
# brightness 2 and radius 3 m; three are lights at once, the ones with the lowest ids: x = -3, -2 and -1. They light a white
# floor 1 m below exactly as three OmniLight3D of energy 2, range 3 and attenuation 2 at the same places. lights-fake.lfxp asks
# for fake lights; the Compatibility renderer makes engine lights of them and says so once (Forward+ and Mobile: fake_lights_smoke).
# lights-gpu.lfxp has the same lights from GPU particles (Forward+ and Mobile), a few frames later.
# Hidden or freed, the effect leaves no light.
# Fixtures: LiberaFx.Tests --visual-check-fixtures.
const SIZE := 256
var failures := 0
var viewport: SubViewport


class NoteLog:
	extends Logger
	var lock := Mutex.new()
	var notes: Array[String] = []

	func _log_message(message: String, _error: bool) -> void:
		if message.contains("fake light"):
			lock.lock()
			notes.append(message)
			lock.unlock()


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		GDExtensionManager.load_extension(EXTENSION)
	var log := NoteLog.new()
	OS.add_logger(log)
	scene()
	var dark := await look(null, "lights-none")
	black(dark, "without a light the floor is black")

	var lamps := Node3D.new()
	viewport.add_child(lamps)
	for x in [-3, -2, -1]:
		var lamp := OmniLight3D.new()
		lamp.light_energy = 2
		lamp.omni_range = 3
		lamp.omni_attenuation = 2
		lamp.position = Vector3(x, 0, 0)
		lamps.add_child(lamp)
	var expected := await look(null, "lights-reference")
	lamps.free()
	check(brightest(expected) > 0.5, "the lamps light the floor: %f" % brightest(expected))

	var effect: Variant = play("lights.lfxp")
	var seen := await look(effect, "lights")
	same(seen, expected, "the effect lights the floor as three lamps")
	check(log.notes.is_empty(), "engine lights need no note: %s" % [log.notes])
	effect.visible = false
	black(await look(effect, "lights-hidden"), "a hidden effect gives no light")
	effect.visible = true
	same(await look(effect, "lights-shown"), expected, "shown again it does")
	effect.free()
	black(await look(null, "lights-freed"), "a freed effect leaves no light")

	if RenderingServer.get_current_rendering_method() != "gl_compatibility":
		effect = play("lights-gpu.lfxp")
		await look(effect, "lights-gpu-first")
		same(await look(effect, "lights-gpu"), expected, "GPU particles light the floor as three lamps")
		effect.visible = false
		black(await look(null, "lights-gpu-hidden"), "hidden GPU particles give no light")
		effect.visible = true
		same(await look(null, "lights-gpu-shown"), expected, "shown again they do")
		effect.free()
		black(await look(null, "lights-gpu-freed"), "freed GPU particles leave no light")
	else:
		for turn in 2:
			effect = play("lights-fake.lfxp")
			seen = await look(effect, "lights-fake")
			same(seen, expected, "fake lights are engine lights here")
			effect.free()
		check(log.notes.size() == 1, "one note in the run: %s" % [log.notes])
	OS.remove_logger(log)
	if failures == 0:
		print("PASS: the Light Renderer's particles light the scene as lamps of the same strength")
	quit(1 if failures > 0 else 0)


func scene() -> void:
	viewport = SubViewport.new()
	viewport.size = Vector2i(SIZE, SIZE)
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	viewport.own_world_3d = true
	root.add_child(viewport)
	var plain := Environment.new()
	plain.background_mode = Environment.BG_COLOR
	plain.background_color = Color.BLACK
	plain.ambient_light_source = Environment.AMBIENT_SOURCE_DISABLED
	plain.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	var camera := Camera3D.new()
	camera.environment = plain
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 10.0
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(0, 10, 0), Vector3.ZERO, Vector3.FORWARD)
	camera.make_current()
	var white := StandardMaterial3D.new()
	white.specular_mode = BaseMaterial3D.SPECULAR_DISABLED
	var plane := PlaneMesh.new()
	plane.size = Vector2(12, 12)
	plane.material = white
	var ground := MeshInstance3D.new()
	ground.mesh = plane
	ground.position.y = -1
	viewport.add_child(ground)


func play(file: String) -> Variant:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(effect)
	effect.set_process_internal(false)
	check(effect._play_package(FileAccess.get_file_as_bytes("res://" + file)) == 0, "%s plays: %s" % [file, effect.get_gpu_error()])
	return effect


func look(effect: Variant, label: String) -> Image:
	for frame in 6:
		if effect:
			check(effect._advance(1.0 / 60.0) == 0, "%s: frame %d advances" % [label, frame])
		await process_frame
	await RenderingServer.frame_post_draw
	return load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), label)


func brightest(image: Image) -> float:
	var top := 0.0
	for y in range(0, SIZE, 4):
		for x in range(0, SIZE, 4):
			top = maxf(top, image.get_pixel(x, y).get_luminance())
	return top


# The largest difference of brightness between two pictures.
func difference(one: Image, other: Image) -> float:
	var most := 0.0
	for y in range(0, SIZE, 4):
		for x in range(0, SIZE, 4):
			most = maxf(most, absf(one.get_pixel(x, y).get_luminance() - other.get_pixel(x, y).get_luminance()))
	return most


# Where the light of a picture has its middle, in pixels: tells a light at a wrong place from one of a wrong strength.
func middle(image: Image) -> Vector2:
	var sum := Vector2.ZERO
	var weight := 0.0
	for y in range(0, SIZE, 4):
		for x in range(0, SIZE, 4):
			var light := image.get_pixel(x, y).get_luminance()
			sum += Vector2(x, y) * light
			weight += light
	return sum / weight if weight > 0 else Vector2.ZERO


func same(seen: Image, expected: Image, label: String) -> void:
	check(difference(seen, expected) < 0.02, "%s: the largest difference is %.3f of at most 0.02; the middle of the light is at %s, expected %s; the brightest is %.3f, expected %.3f" %
			[label, difference(seen, expected), middle(seen), middle(expected), brightest(seen), brightest(expected)])


func black(seen: Image, label: String) -> void:
	check(brightest(seen) < 0.02, "%s: the brightest is %.3f of at most 0.02, the middle of the light is at %s" % [label, brightest(seen), middle(seen)])


func check(condition: bool, label: String) -> void:
	if not condition:
		failures += 1
		print("FAIL: " + label) # push_error goes to another file
		push_error("FAIL: " + label)
