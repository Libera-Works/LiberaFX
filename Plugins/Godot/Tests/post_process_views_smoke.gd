extends SceneTree

# What effects ask for on the screen, in more than one view (#387, #526, docs/design/post-process.md). Two SubViewports show one
# world; the effects stand at the origin, 5 m before the near camera and 20 m before the far one. Fixtures of
# CommentImageSmokeTests --post-process-fixtures: post-process.lfxp (a red flash of 0.6: all of it at 5 m, none at 15 m, none when the effect
# is out of view), vignette.lfxp (0.5, everywhere) and nothing.lfxp. Needs a RenderingDevice.

const SIZE := Vector2i(256, 160)
const NEAR := 0
const FAR := 1

var views: Array[SubViewport] = []
var world := World3D.new()
var controller: Variant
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
	await nothing()
	controller = ClassDB.instantiate("LiberaPostProcessController")
	views[NEAR].add_child(controller)
	await numbers()
	await each_view("cameras")
	# One WorldEnvironment draws both cameras with one Compositor.
	for viewport in views:
		viewport.get_camera_3d().compositor = null
	var shared := WorldEnvironment.new()
	shared.environment = world.environment
	shared.compositor = Compositor.new()
	views[NEAR].add_child(shared)
	controller.add_passes(shared.compositor)
	await each_view("WorldEnvironment")
	if failures == 0:
		print("PASS: every view shows what the effects ask for, as its camera sees them.")
	quit(1 if failures else 0)


func nothing() -> void:
	var player: Variant = play("nothing", NEAR)
	await frames(10)
	for viewport in views:
		expect(viewport.get_camera_3d().compositor == null, "An effect that asks for nothing adds nothing to a camera")
	player.free()


# The same picture in Forward+ and in Mobile (a 10 bit colour that keeps half the light), up to a light of 2.
func numbers() -> void:
	var environment := world.environment
	environment.background_energy_multiplier = 10.0
	environment.tonemap_exposure = 0.5
	await frames(4)
	var plain := [await middle(NEAR), await pixel(NEAR, Vector2i(2, 2))]
	var players := both()
	await frames(20)
	var seen := [await middle(NEAR), await pixel(NEAR, Vector2i(2, 2)), await pixel(FAR, Vector2i(2, 2))]
	print("OBS: numbers: plain ", plain, " with the effects ", seen)
	for item in [[plain[0], Color(0.639, 0.639, 0.639)], [seen[0], Color(0.835, 0.639, 0.639)], [seen[1], Color(0.726, 0.467, 0.467)], [seen[2], Color(0.467, 0.467, 0.467)]]:
		var gap := maxf(absf(item[0].r - item[1].r), maxf(absf(item[0].g - item[1].g), absf(item[0].b - item[1].b)))
		expect(gap < 0.015, "Every renderer shows %s (%s)" % [item[1], item[0]])
	release(players)
	# HDR 2D gives Mobile a picture that keeps light above 2 (about 2.9 here, shown times 0.125 as linear light: 0.37); MSAA is resolved before the passes.
	views[NEAR].use_hdr_2d = true
	views[NEAR].msaa_3d = Viewport.MSAA_4X
	environment.background_energy_multiplier = 40.0
	environment.tonemap_exposure = 0.125
	players = both()
	await frames(20)
	var bright := await middle(NEAR)
	print("OBS: HDR 2D and MSAA: ", bright)
	expect(bright.g > 0.3 and bright.r > bright.g + 0.02, "HDR 2D keeps the light above 2")
	release(players)
	views[NEAR].use_hdr_2d = false
	views[NEAR].msaa_3d = Viewport.MSAA_DISABLED
	environment.background_energy_multiplier = 1.0
	environment.tonemap_exposure = 1.0
	await frames(4)


func each_view(name: String) -> void:
	var before := [await middle(NEAR), await middle(FAR)]
	var players := both()
	await frames(20)
	var during := [await middle(NEAR), await middle(FAR)]
	var dark := [luminance(await pixel(NEAR, Vector2i(2, 2))), luminance(await pixel(FAR, Vector2i(2, 2)))]
	print("OBS: ", name, ": before ", before, " during ", during, " corners ", dark)
	expect(flash(during[NEAR], before[NEAR]), name + ": the near view is red")
	expect(same(during[FAR], before[FAR]), name + ": the far view has no flash")
	expect(dark[FAR] < luminance(before[FAR]) * 0.9, name + ": the far view has the vignette")
	# The nearest camera is another one when they change places: the values belong to the place, not to the player's own view.
	var near := views[NEAR].get_camera_3d()
	var far := views[FAR].get_camera_3d()
	near.position.z = 20
	far.position.z = 5
	await frames(4)
	during = [await middle(NEAR), await middle(FAR)]
	print("OBS: ", name, ": places changed ", during)
	expect(flash(during[FAR], before[FAR]) and same(during[NEAR], before[NEAR]), name + ": the values follow the cameras")
	near.position.z = 5
	far.position.z = 20
	near.rotation.y = PI
	await frames(4)
	expect(same(await middle(NEAR), before[NEAR]), name + ": no flash with the effect behind the camera")
	near.rotation.y = 0
	release(players)
	# A camera that the game names is the only one.
	players = both(near)
	await frames(20)
	dark = [luminance(await pixel(NEAR, Vector2i(2, 2))), luminance(await pixel(FAR, Vector2i(2, 2)))]
	during = [await middle(NEAR), await middle(FAR)]
	print("OBS: ", name, ": only the near camera ", during, " corners ", dark)
	expect(flash(during[NEAR], before[NEAR]), name + ": the named camera has it")
	expect(absf(dark[FAR] - luminance(before[FAR])) < 0.02, name + ": the other camera has nothing")
	players[0].stop()
	await frames(4)
	expect(same(await middle(NEAR), before[NEAR]), name + ": stop() ends the flash")
	release(players)
	await frames(4)
	expect(absf(luminance(await pixel(NEAR, Vector2i(2, 2))) - luminance(before[NEAR])) < 0.02, name + ": nothing is left when the effects are gone")


func flash(seen: Color, before: Color) -> bool:
	return seen.r > before.r + 0.2 and absf(seen.g - before.g) < 0.02


func same(seen: Color, before: Color) -> bool:
	return absf(seen.r - before.r) < 0.02 and absf(seen.g - before.g) < 0.02


func both(camera: Camera3D = null) -> Array:
	return [play("post-process", NEAR, camera), play("vignette", NEAR, camera)]


func release(players: Array) -> void:
	for player: Variant in players:
		player.free()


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


func middle(view: int) -> Color:
	return await pixel(view, SIZE / 2)


func luminance(colour: Color) -> float:
	return colour.r * 0.2126 + colour.g * 0.7152 + colour.b * 0.0722


func expect(condition: bool, label: String) -> void:
	if not condition:
		failures += 1
		push_error("FAIL: " + label)
