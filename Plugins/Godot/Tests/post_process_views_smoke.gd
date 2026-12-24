extends SceneTree

# Post Process Screens in more than one view, and their bloom (#387, docs/design/post-process.md). Two SubViewports show one
# world; the effect stands at the origin, 5 m before the near camera and 20 m before the far one. Fixtures of
# CommentImageSmokeTests --post-process-fixtures: post-process.lfxp (exposure 1 and a red flash, all of it at 5 m, none at
# 15 m; a vignette everywhere), post-process-bloom.lfxp (bloom 2), post-process-bloom-near.lfxp (bloom 2 at 5 m, none at
# 15 m) and no-screen.lfxp. Needs a RenderingDevice.

const SIZE := Vector2i(256, 160)
const NEAR := 0
const FAR := 1

var views: Array[SubViewport] = []
var world := World3D.new()
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.background_color = Color(0.3, 0.3, 0.3)
	world.environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	for metres in [5.0, 20.0]:
		var viewport := SubViewport.new()
		viewport.size = SIZE
		viewport.world_3d = world
		viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
		root.add_child(viewport)
		var camera := Camera3D.new()
		camera.fov = 60.0
		camera.position = Vector3(0, 0, metres)
		viewport.add_child(camera)
		camera.make_current()
		views.append(viewport)
	await no_screen()
	await numbers()
	await each_view("cameras")
	# One WorldEnvironment draws both cameras with one Compositor.
	for viewport in views:
		viewport.get_camera_3d().compositor = null
	var shared := WorldEnvironment.new()
	shared.environment = world.environment
	shared.compositor = Compositor.new()
	views[NEAR].add_child(shared)
	await each_view("WorldEnvironment")
	await bloom()
	if failures == 0:
		print("PASS: Screens and their bloom in every view, as each camera sees them.")
	quit(1 if failures else 0)


func no_screen() -> void:
	var player: Variant = play("no-screen", NEAR)
	await frames(10)
	for viewport in views:
		expect(viewport.get_camera_3d().compositor == null, "An effect without a Screen adds nothing to a camera")
	player.free()


# The same picture in Forward+ (computed) and Mobile (drawn into a 10 bit colour that keeps half the light), up to a light of 2:
# one set of numbers for both renderers. The runner's --fixed-fps 60 makes the flash the same in every run.
func numbers() -> void:
	var environment := world.environment
	environment.background_energy_multiplier = 10.0
	environment.tonemap_exposure = 0.5
	await frames(4)
	var plain := [await corner_free(NEAR), await pixel(NEAR, Vector2i(2, 2))]
	var player: Variant = play("post-process", NEAR)
	await frames(20)
	var seen := [await corner_free(NEAR), await pixel(NEAR, Vector2i(2, 2)), await pixel(FAR, Vector2i(2, 2))]
	print("OBS: numbers: plain ", plain, " with the Screens ", seen, " time ", player.get_effect_time())
	for item in [[plain[0], Color(0.639, 0.639, 0.639)], [seen[0], Color(0.953, 0.871, 0.871)], [seen[1], Color(0.761, 0.639, 0.639)], [seen[2], Color(0.467, 0.467, 0.467)]]:
		var gap := maxf(absf(item[0].r - item[1].r), maxf(absf(item[0].g - item[1].g), absf(item[0].b - item[1].b)))
		expect(gap < 0.012, "Every renderer shows %s (%s)" % [item[1], item[0]])
	player.free()
	# HDR 2D gives Mobile a picture that keeps light above 2 (about 2.9 here, shown times 0.25); MSAA is resolved before the pass.
	views[NEAR].use_hdr_2d = true
	views[NEAR].msaa_3d = Viewport.MSAA_4X
	environment.background_energy_multiplier = 20.0
	environment.tonemap_exposure = 0.25
	player = play("post-process", NEAR)
	await frames(20)
	var bright := await corner_free(NEAR)
	print("OBS: HDR 2D and MSAA: ", bright)
	expect(bright.g > 0.6 and bright.r > bright.g, "HDR 2D keeps the light above 2")
	player.free()
	views[NEAR].use_hdr_2d = false
	views[NEAR].msaa_3d = Viewport.MSAA_DISABLED
	environment.background_energy_multiplier = 1.0
	environment.tonemap_exposure = 1.0
	await frames(4)


func each_view(name: String) -> void:
	var before := [await corner_free(NEAR), await corner_free(FAR)]
	var player: Variant = play("post-process", NEAR)
	await frames(20)
	var during := [await corner_free(NEAR), await corner_free(FAR)]
	var dark := [luminance(await pixel(NEAR, Vector2i(2, 2))), luminance(await pixel(FAR, Vector2i(2, 2)))]
	print("OBS: ", name, ": before ", before, " during ", during, " corners ", dark)
	expect(during[NEAR].g > before[NEAR].g * 1.3 and during[NEAR].r > during[NEAR].g + 0.05, name + ": the near view is brighter and red")
	expect(absf(during[FAR].g - before[FAR].g) < 0.02, name + ": the far view has no flash")
	expect(dark[FAR] < luminance(before[FAR]) * 0.9, name + ": the far view has the vignette")
	# The nearest camera is another one when they change places: the values belong to the place, not to the player's own view.
	var near := views[NEAR].get_camera_3d()
	var far := views[FAR].get_camera_3d()
	near.position.z = 20
	far.position.z = 5
	await frames(4)
	during = [await corner_free(NEAR), await corner_free(FAR)]
	print("OBS: ", name, ": places changed ", during)
	expect(during[FAR].g > before[FAR].g * 1.3 and absf(during[NEAR].g - before[NEAR].g) < 0.02, name + ": the values follow the cameras")
	near.position.z = 5
	far.position.z = 20
	player.free()
	# A camera that the game names is the only one.
	player = play("post-process", NEAR, near)
	await frames(20)
	dark = [luminance(await pixel(NEAR, Vector2i(2, 2))), luminance(await pixel(FAR, Vector2i(2, 2)))]
	during = [await corner_free(NEAR), await corner_free(FAR)]
	print("OBS: ", name, ": only the near camera ", during, " corners ", dark)
	expect(during[NEAR].g > before[NEAR].g * 1.3, name + ": the named camera has it")
	expect(absf(dark[FAR] - luminance(before[FAR])) < 0.02, name + ": the other camera has nothing")
	player.free()
	await frames(4)
	expect(absf((await corner_free(NEAR)).g - before[NEAR].g) < 0.01, name + ": nothing is left when the effect is gone")


# A bright bar of the same size in both pictures; the light beside it is Godot's glow.
func bloom() -> void:
	var environment := world.environment
	environment.background_color = Color.BLACK
	environment.glow_enabled = true
	environment.glow_intensity = 0.02
	for viewport in views:
		var bar := MeshInstance3D.new()
		var quad := QuadMesh.new()
		quad.size = Vector2(0.4, 0.4)
		bar.mesh = quad
		var material := StandardMaterial3D.new()
		material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
		material.albedo_color = Color(4, 4, 4)
		bar.material_override = material
		viewport.get_camera_3d().add_child(bar)
		bar.position.z = -2
	await frames(10)
	var before := [await halo(NEAR), await halo(FAR)]
	var player: Variant = play("post-process-bloom", NEAR)
	await frames(10)
	var during := [await halo(NEAR), await halo(FAR)]
	print("OBS: bloom before ", before, " during ", during)
	expect(before[NEAR] > 0.001, "The scene glows by itself")
	expect(during[NEAR] > before[NEAR] * 2.0 and during[FAR] > before[FAR] * 2.0, "Bloom makes the glow of both views stronger")
	expect(environment.glow_enabled and is_equal_approx(environment.glow_intensity, 0.02), "The game's Environment keeps its numbers")
	# The game changes its Environment while the effect plays.
	environment.background_color = Color(0, 0, 0.5)
	await frames(4)
	expect((await pixel(NEAR, Vector2i(2, 2))).b > 0.4, "The view follows the game's Environment")
	environment.background_color = Color.BLACK
	player.free()
	await frames(4)
	var after := [await halo(NEAR), await halo(FAR)]
	print("OBS: bloom after ", after)
	expect(absf(after[NEAR] - before[NEAR]) < 0.005 and absf(after[FAR] - before[FAR]) < 0.005, "The glow is as before when the effect is gone")
	player = play("post-process-bloom-near", NEAR)
	await frames(10)
	during = [await halo(NEAR), await halo(FAR)]
	print("OBS: bloom at 5 m and at 20 m ", during)
	expect(during[NEAR] > before[NEAR] * 2.0 and absf(during[FAR] - before[FAR]) < 0.005, "Each view has the bloom of its own distance")
	player.free()
	# The effect's own camera (its viewport's) is out of reach and looks away, the other one is near.
	var own := views[NEAR].get_camera_3d()
	var other := views[FAR].get_camera_3d()
	own.position.z = 200
	own.rotation.y = PI
	other.position.z = 5
	player = play("post-process-bloom-near", NEAR)
	await frames(10)
	during = [await halo(NEAR), await halo(FAR)]
	print("OBS: the effect's own camera far away ", during)
	expect(during[FAR] > before[FAR] * 2.0 and absf(during[NEAR] - before[NEAR]) < 0.005, "A far first camera takes nothing from a near second one")
	player.free()
	own.position.z = 5
	own.rotation.y = 0
	other.position.z = 20
	# A game without glow: Bloom switches it on.
	environment.glow_enabled = false
	await frames(4)
	var none := await halo(NEAR)
	player = play("post-process-bloom", NEAR)
	await frames(10)
	var lit := await halo(NEAR)
	print("OBS: bloom without glow ", none, " during ", lit)
	expect(none < 0.001 and lit > 0.01 and not environment.glow_enabled, "Bloom shows in a scene without glow")
	player.free()
	# No Environment at all.
	world.environment = null
	for child in views[NEAR].get_children():
		if child is WorldEnvironment:
			child.environment = null
	await frames(4)
	none = await halo(NEAR)
	player = play("post-process-bloom", NEAR)
	await frames(10)
	lit = await halo(NEAR)
	print("OBS: bloom without an Environment ", none, " during ", lit)
	expect(lit > none + 0.01, "Bloom shows without an Environment")
	player.free()
	await frames(4)
	expect(absf(await halo(NEAR) - none) < 0.005, "Without an Environment nothing is left either")


func play(name: String, view: int, camera: Camera3D = null) -> Variant:
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % name)
	expect(not bytes.is_empty(), name + ".lfxp exists")
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	views[view].add_child(player)
	if camera != null:
		player.set_camera_path(player.get_path_to(camera))
	expect(player._play_package(bytes) == 0, "Play " + name)
	return player


func frames(count: int) -> void:
	for _frame in count:
		await process_frame


func pixel(view: int, at: Vector2i) -> Color:
	await RenderingServer.frame_post_draw
	return views[view].get_texture().get_image().get_pixel(at.x, at.y)


func corner_free(view: int) -> Color:
	return await pixel(view, SIZE / 2)


# Beside the bar: it is 0.4 m wide at 2 m, so 28 pixels in a picture 160 high.
func halo(view: int) -> float:
	return luminance(await pixel(view, SIZE / 2 + Vector2i(20, 0)))


func luminance(colour: Color) -> float:
	return colour.r * 0.2126 + colour.g * 0.7152 + colour.b * 0.0722


func expect(condition: bool, label: String) -> void:
	if not condition:
		failures += 1
		push_error("FAIL: " + label)
