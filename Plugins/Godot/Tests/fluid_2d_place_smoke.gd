extends SceneTree

# Where the plane of a Fluid 2D stands and which way round, by the list place.txt (Tests/Fluid2DPlaceFixtures.cs says what its
# lines mean). Unreal and Unity check the same list. Here it comes in four parts, each a smoke of its own (smokes.json says which
# part is its place.txt): fluid_2d_place_material_smoke, fluid_2d_place_samples_smoke and fluid_3d_place_lit_smoke extend this one.
# A frame is drawn every few steps, as in a game: all steps of a sample in one frame are one long piece of work for the GPU.
const STEPS_PER_FRAME := 5
const SIZE := 256
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func fail(message: String) -> void:
	push_error("FAIL: " + message)
	failures += 1


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var viewport := SubViewport.new()
	viewport.size = Vector2i(SIZE, SIZE)
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var black := WorldEnvironment.new()
	black.environment = Environment.new()
	black.environment.background_mode = Environment.BG_COLOR
	black.environment.background_color = Color.BLACK
	viewport.add_child(black)
	var camera := Camera3D.new()
	viewport.add_child(camera)
	camera.make_current()
	var sun := DirectionalLight3D.new()
	sun.visible = false
	viewport.add_child(sun)
	var player: Variant = null
	var before: Image = null
	var picture: Image = null
	var checks := 0
	var plays := 0
	for line in FileAccess.get_file_as_string("res://place.txt").split("\n", false):
		var words := line.split(" ", false)
		match words[0]:
			"camera":
				camera.look_at_from_position(point(words, 1), point(words, 4))
				camera.fov = float(words[7])
				camera.projection = Camera3D.PROJECTION_PERSPECTIVE
			"orthographic":
				camera.look_at_from_position(point(words, 1), point(words, 4))
				camera.size = float(words[7])
				camera.projection = Camera3D.PROJECTION_ORTHOGONAL
			"play":
				if player != null:
					player.stop()
					player.queue_free()
				player = ClassDB.instantiate("LiberaFxEffect")
				viewport.add_child(player)
				if player._play_package(FileAccess.get_file_as_bytes("res://" + words[1])) != 0:
					fail("%s does not play: %s" % [words[1], player.get_gpu_error()])
					break
				player.set_process_internal(false)
				print("play %s, %s steps" % [words[1], words[2]])
				plays += 1
				var began := Time.get_ticks_msec()
				var slowest := 0
				var last := began
				for frame in int(words[2]):
					if player._advance(1.0 / 60.0) != 0:
						fail("%s does not advance: %s" % [words[1], player.get_gpu_error()])
						break
					if frame % STEPS_PER_FRAME == STEPS_PER_FRAME - 1:
						await process_frame
						slowest = maxi(slowest, Time.get_ticks_msec() - last)
						last = Time.get_ticks_msec()
				for frame in 3:
					await process_frame
				await RenderingServer.frame_post_draw
				before = picture
				picture = viewport.get_texture().get_image()
				print("  %d ms, slowest %d steps %d ms, video memory %d MB" % [Time.get_ticks_msec() - began, STEPS_PER_FRAME, slowest,
					RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_VIDEO_MEM_USED) / 1048576])
			"tier":
				ClassDB.class_call_static("LiberaFxQuality", "set_tier", int(words[1]))
				if int(words[2]) > 0:
					for frame in int(words[2]):
						if player._advance(1.0 / 60.0) != 0:
							fail("%s: %s" % [line, player.get_gpu_error()])
							break
					for frame in 3:
						await process_frame
					await RenderingServer.frame_post_draw
					before = picture
					picture = viewport.get_texture().get_image()
			"ambient":
				black.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
				black.environment.ambient_light_color = Color(float(words[1]), float(words[2]), float(words[3])).linear_to_srgb()
			"sun":
				sun.visible = float(words[4]) > 0.0
				sun.light_energy = float(words[4])
				var towards := point(words, 1)
				sun.look_at_from_position(Vector3.ZERO, -towards, Vector3.UP if absf(towards.normalized().y) < 0.99 else Vector3.RIGHT)
			"shows":
				var there := brightness(picture, camera, words, 1)
				if absf(there - float(words[4])) > float(words[4]) * 0.1:
					fail("%s: light %.3f" % [line, there])
				checks += 1
			"picture":
				load("res://liberafx_test_capture.gd").save(picture, words[1])
			"wet", "dry":
				var at := camera.unproject_position(point(words, 1))
				var colour := picture.get_pixel(clampi(int(at.x), 0, SIZE - 1), clampi(int(at.y), 0, SIZE - 1))
				var light := maxf(colour.r, maxf(colour.g, colour.b))
				if light <= 0.1 if words[0] == "wet" else light >= 0.02:
					fail("%s: pixel %s has light %.3f" % [line, at, light])
				checks += 1
			"moved":
				var sum := Vector2.ZERO
				var weight := 0.0
				for y in SIZE:
					for x in SIZE:
						var a := picture.get_pixel(x, y)
						var b := before.get_pixel(x, y)
						var change := absf(a.r - b.r) + absf(a.g - b.g) + absf(a.b - b.b)
						if change >= 0.02:
							sum += Vector2(x, y) * change
							weight += change
				var centre := sum / maxf(weight, 1e-9)
				for other in range(4, words.size() - 2, 3):
					if weight <= 0 or centre.distance_to(camera.unproject_position(point(words, 1))) >= centre.distance_to(camera.unproject_position(point(words, other))):
						fail("%s: the change is around pixel %s" % [line, centre])
				checks += 1
			"brighter":
				var light := brightness(picture, camera, words, 1)
				for other in range(4, words.size() - 2, 3):
					var less := brightness(picture, camera, words, other)
					if light <= 0.05 or light < less * 1.2:
						fail("%s: light %.3f, and %.3f at %d" % [line, light, less, other])
				checks += 1
			"even":
				var level := brightness(picture, camera, words, 1)
				for other in range(4, words.size() - 2, 3):
					var seen := brightness(picture, camera, words, other)
					if level <= 0.05 or absf(seen - level) > level * 0.1:
						fail("%s: light %.3f, and %.3f at %d" % [line, level, seen, other])
				checks += 1
			"dim":
				var shown := brightness(picture, camera, words, 1)
				if shown >= float(words[4]):
					fail("%s: light %.3f" % [line, shown])
				checks += 1
			_:
				fail("unknown line in place.txt: " + line)
	ClassDB.class_call_static("LiberaFxQuality", "set_tier", -1)
	if plays == 0:
		fail("the list plays nothing")
	if failures == 0:
		print("PASS: the plane of a Fluid 2D stands where its matrix puts it (%d plays, %d checks)" % [plays, checks])
	quit(0 if failures == 0 else 1)


# Red and green light at a point, linear.
func brightness(picture: Image, camera: Camera3D, words: PackedStringArray, index: int) -> float:
	var at := camera.unproject_position(point(words, index))
	var colour := picture.get_pixel(clampi(int(at.x), 0, SIZE - 1), clampi(int(at.y), 0, SIZE - 1)).srgb_to_linear()
	return colour.r + colour.g


# Effect space (X right, Y up, Z forward) in Godot, whose Z comes towards the camera.
func point(words: PackedStringArray, index: int) -> Vector3:
	return Vector3(float(words[index]), float(words[index + 1]), -float(words[index + 2]))
