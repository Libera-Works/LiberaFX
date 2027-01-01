extends SceneTree

# #150 stage 2, the fake lights in Forward+ and Mobile (lights-fake.lfxp, Tests/LightsFixture.cs): five white particles 1 m apart
# along x, each a light of brightness 2 and radius 3 m, 1 m above a grey floor. All five are lights, although the card allows three
# engine lights. Every pixel of the floor is compared with the formula of docs/design/light-renderer.md (sections 3 and 7.2), for each
# size of the sum, from above without perspective and at a slant with it. Hidden, freed or in another world there is no light.
# The slanting camera then stands outside, at the border of and inside the lights, and its near plane cuts them (#558). A box in the
# light shows the edges: half the size may not look different from the full size there.
# With MSAA Forward+ draws the same, and Mobile makes engine lights and says so once.
# lights-gpu-fake.lfxp has the same lights from GPU particles: alone, behind those of the CPU, and out of view.
const SIZE := 512
const FLOOR := -1.0
# Of the box in the light. Measured before and after #558: 64 and 1 (Mobile 36 and 8), with MSAA 211 and 154.
const EDGE_PIXELS := 20
const EDGE_PIXELS_MSAA := 180
var failures := 0
var world: World3D
var views: Array[SubViewport] = []
var mobile := false
var effects := 1 # that light the floor at once


class NoteLog:
	extends Logger
	var lock := Mutex.new()
	var notes: Array[String] = []
	var refused := {}

	func _log_message(message: String, _error: bool) -> void:
		if message.contains("fake light"):
			lock.lock()
			notes.append(message)
			lock.unlock()

	# What Godot itself refuses, such as a texture that a pass reads and draws into: the picture may be right all the same.
	func _log_error(_function: String, file: String, line: int, code: String, rationale: String, _editor_notify: bool,
			error_type: int, _backtraces: Array[ScriptBacktrace]) -> void:
		if error_type == ERROR_TYPE_WARNING: _log_message(rationale if rationale else code, false) # the plugin's notes are warnings
		if error_type == ERROR_TYPE_ERROR and file.begins_with("servers/rendering"):
			lock.lock()
			refused["%s (%s:%d)" % [rationale if rationale else code, file, line]] = true
			lock.unlock()


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		GDExtensionManager.load_extension(EXTENSION)
	mobile = RenderingServer.get_current_rendering_method() == "mobile"
	var log := NoteLog.new()
	OS.add_logger(log)
	world = World3D.new()
	view(world, true)
	view(world, false)
	view(World3D.new(), true) # another world, with the same floor
	var quality: Variant = ClassDB.instantiate("LiberaFxQuality")
	check(quality.get_fake_light_resolution() == 0.0, "automatic is the default")
	var dark := await look(null, "fake-none")
	var effect: Variant = play()

	for case in [[0.0, 0.5], [1.0, 1.0], [0.5, 0.5], [0.33, 1.0 / 3.0], [0.25, 0.25]]:
		quality.set_fake_light_resolution(case[0])
		var seen := await look(effect, "fake-%d" % roundi(case[0] * 100))
		for index in 2:
			var used: float = quality.get_used_fake_light_resolution(views[index].get_camera_3d())
			check(absf(used - case[1]) < 0.001, "a resolution of %.2f draws the sum at %.3f, expected %.3f" % [case[0], used, case[1]])
			lit(seen[index], dark[index], views[index].get_camera_3d(), "resolution %.2f, camera %d" % [case[0], index])
		same(seen[2], dark[2], "another world gets no light")
		check(quality.get_used_fake_light_resolution(views[2].get_camera_3d()) == 0.0, "a camera without a fake light has no sum")
	quality.set_fake_light_resolution(-1.0)
	quality.set_fake_light_resolution(NAN)
	check(quality.get_fake_light_resolution() == 0.25, "a wrong resolution changes nothing")
	quality.set_fake_light_resolution(0.0)

	effect.visible = false
	same((await look(effect, "fake-hidden"))[0], dark[0], "a hidden effect gives no light")
	effect.visible = true
	lit((await look(effect, "fake-shown"))[0], dark[0], views[0].get_camera_3d(), "shown again")
	check(log.notes.is_empty(), "a fake light that is drawn needs no note: %s" % [log.notes])

	await inside(effect, "")

	for item in views:
		item.msaa_3d = Viewport.MSAA_4X
	effect.visible = false
	dark = await look(effect, "fake-msaa-none")
	effect.visible = true
	var smooth := await look(effect, "fake-msaa")
	if mobile:
		check(log.notes.size() == 1, "one note about MSAA: %s" % [log.notes])
		check(difference(smooth[0], dark[0]) > 0.1, "engine lights take over: %f" % difference(smooth[0], dark[0]))
	else:
		for index in 2:
			lit(smooth[index], dark[index], views[index].get_camera_3d(), "MSAA, camera %d" % index)
		await inside(effect, "MSAA, ")
		await edges(effect, quality, "MSAA, ")
	for item in views:
		item.msaa_3d = Viewport.MSAA_DISABLED
	await edges(effect, quality, "")
	effect.free()
	dark = await look(null, "fake-gone")
	# Past the time after which the targets are freed, then a new light makes them again.
	for frame in 130:
		await process_frame
	same((await look(null, "fake-freed"))[0], dark[0], "nothing changes when the targets go")
	effect = play()
	lit((await look(effect, "fake-again"))[0], dark[0], views[0].get_camera_3d(), "after a pause")
	await gpu(effect, dark, quality)
	# The program ends while the light is on.
	OS.remove_logger(log)
	check(log.refused.is_empty(), "Godot refuses nothing that the lights draw: %s" % [log.refused.keys()])
	quality.free()
	if failures == 0:
		print("PASS: fake lights light the floor as the formula says, in every size of the sum")
	quit(1 if failures > 0 else 0)


# cpu: the effect that plays. dark: without one.
func gpu(cpu: Variant, dark: Array, quality: Variant) -> void:
	var particles: Variant = play("lights-gpu-fake.lfxp")
	effects = 2
	await look(cpu, "fake-gpu-first")
	var seen := await look(particles, "fake-gpu-and-cpu")
	for index in 2:
		lit(seen[index], dark[index], views[index].get_camera_3d(), "GPU and CPU particles, camera %d" % index)
	effects = 1
	cpu.visible = false
	await look(cpu, "fake-gpu-cpu-hidden")
	seen = await look(particles, "fake-gpu")
	for index in 2:
		lit(seen[index], dark[index], views[index].get_camera_3d(), "GPU particles, camera %d" % index)
	same(seen[2], dark[2], "another world gets no light of GPU particles")
	# Hidden and shown without another step.
	particles.visible = false
	same((await look(null, "fake-gpu-hidden"))[0], dark[0], "hidden GPU particles give no light")
	particles.visible = true
	lit((await look(null, "fake-gpu-shown"))[0], dark[0], views[0].get_camera_3d(), "GPU particles shown again")
	# Out of view there is no pass.
	var camera := views[1].get_camera_3d()
	var before := camera.global_transform
	camera.look_at_from_position(Vector3(0, 0, 300), Vector3(0, 0, 400))
	await look(particles, "fake-gpu-away")
	check(quality.get_used_fake_light_resolution(camera) == 0.0, "a camera that sees no GPU light has no pass")
	check(quality.get_used_fake_light_resolution(views[0].get_camera_3d()) > 0.0, "the other camera has")
	camera.global_transform = before
	if not mobile:
		for item in views:
			item.msaa_3d = Viewport.MSAA_4X
		particles.visible = false
		var rough := await look(particles, "fake-gpu-msaa-none")
		particles.visible = true
		seen = await look(particles, "fake-gpu-msaa")
		for index in 2:
			lit(seen[index], rough[index], views[index].get_camera_3d(), "GPU particles with MSAA, camera %d" % index)
		for item in views:
			item.msaa_3d = Viewport.MSAA_DISABLED
	particles.free()
	same((await look(null, "fake-gpu-gone"))[0], dark[0], "freed GPU particles leave no light")
	cpu.visible = true
	await look(cpu, "fake-gpu-end")


# The lights stand at x -3 to 1, y 0 and reach 3 m.
func inside(effect: Variant, label: String) -> void:
	var camera := views[1].get_camera_3d()
	var before := camera.global_transform
	var near := camera.near
	for case in [["outside", Vector3(-1, 2, 7), 0.05], ["at the border of the middle light", Vector3(-1, 0.5, sqrt(8.75)), 0.05],
			["inside", Vector3(-1, 0.6, 1.2), 0.05], ["in a light", Vector3(-1, 0.3, 0.1), 0.05],
			["cut by the near plane", Vector3(-1, 1, 3.5), 1.5], ["inside, cut by the near plane", Vector3(-1, 1.5, 1), 1.5]]:
		camera.near = case[2]
		camera.look_at_from_position(case[1], Vector3(-0.7, FLOOR, -1))
		effect.visible = false
		var dark := await look(effect, "fake-inside-none")
		effect.visible = true
		var seen := await look(effect, "fake-inside")
		lit(seen[1], dark[1], camera, "%scamera %s" % [label, case[0]])
	camera.near = near
	camera.global_transform = before


# A box between the lights: along its edges the sides are equally far from the camera but not equally lit.
func edges(effect: Variant, quality: Variant, label: String) -> void:
	var box := MeshInstance3D.new()
	box.mesh = BoxMesh.new()
	box.mesh.size = Vector3(1.6, 0.8, 1.6)
	var grey := StandardMaterial3D.new()
	grey.albedo_color = Color(0.7, 0.7, 0.7)
	grey.specular_mode = BaseMaterial3D.SPECULAR_DISABLED
	box.material_override = grey
	box.position = Vector3(-0.5, FLOOR + 0.4, 1.6)
	box.rotation_degrees.y = 35
	views[0].add_child(box)
	quality.set_fake_light_resolution(1.0)
	var whole: Image = (await look(effect, "fake-edges-100"))[1]
	quality.set_fake_light_resolution(0.5)
	var half: Image = (await look(effect, "fake-edges-50"))[1]
	quality.set_fake_light_resolution(0.0)
	box.free()
	var wrong := 0
	for y in SIZE:
		for x in SIZE:
			var one := whole.get_pixel(x, y)
			var other := half.get_pixel(x, y)
			if absf(one.r - other.r) > 0.1 * maxf(one.r, other.r) + 0.02:
				wrong += 1
	print("%sedges: %d pixels of the half size differ from the full size" % [label, wrong])
	check(wrong < (EDGE_PIXELS if label.is_empty() else EDGE_PIXELS_MSAA), "%sedges: %d pixels of the half size differ from the full size" % [label, wrong])


func view(of: World3D, from_above: bool) -> void:
	var item := SubViewport.new()
	item.size = Vector2i(SIZE, SIZE)
	item.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	item.use_hdr_2d = true # linear values, not cut at 1
	item.world_3d = of
	root.add_child(item)
	var plain := Environment.new()
	plain.background_mode = Environment.BG_COLOR
	plain.background_color = Color.BLACK
	plain.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	plain.ambient_light_color = Color(1, 0.8, 0.6)
	plain.ambient_light_energy = 0.2
	plain.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	var camera := Camera3D.new()
	camera.environment = plain
	item.add_child(camera)
	if from_above:
		camera.projection = Camera3D.PROJECTION_ORTHOGONAL
		camera.size = 10.0
		camera.look_at_from_position(Vector3(0, 10, 0), Vector3.ZERO, Vector3.FORWARD)
	else:
		camera.look_at_from_position(Vector3(1, 3, 5), Vector3(-1, FLOOR, 0))
	camera.make_current()
	views.append(item)
	if views.size() == 2: # the floor is there already
		return
	var grey := StandardMaterial3D.new()
	grey.albedo_color = Color(0.7, 0.7, 0.7)
	grey.specular_mode = BaseMaterial3D.SPECULAR_DISABLED
	var plane := PlaneMesh.new()
	plane.size = Vector2(40, 40)
	plane.material = grey
	var ground := MeshInstance3D.new()
	ground.mesh = plane
	ground.position.y = FLOOR
	item.add_child(ground)


func play(file := "lights-fake.lfxp") -> Variant:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	views[0].add_child(effect)
	effect.set_process_internal(false)
	check(effect._play_package(FileAccess.get_file_as_bytes("res://" + file)) == 0, "%s plays: %s" % [file, effect.get_gpu_error()])
	return effect


func look(effect: Variant, label: String) -> Array:
	for frame in 6:
		if effect:
			check(effect._advance(1.0 / 60.0) == 0, "%s: frame %d advances" % [label, frame])
		await process_frame
	await RenderingServer.frame_post_draw
	var pictures := []
	for index in views.size():
		var image := views[index].get_texture().get_image()
		var kept: Image = image.duplicate()
		kept.convert(Image.FORMAT_RGBA8)
		load("res://liberafx_test_capture.gd").save(kept, "%s-%d" % [label, index])
		pictures.append(image)
	return pictures


# Every 16th pixel that shows the floor, against the formula.
func lit(seen: Image, dark: Image, camera: Camera3D, label: String) -> void:
	var worst := 0.0
	var where := ""
	var strongest := 0.0
	for y in range(8, SIZE, 16):
		for x in range(8, SIZE, 16):
			var pixel := Vector2(x + 0.5, y + 0.5)
			var from := camera.project_ray_origin(pixel)
			var way := camera.project_ray_normal(pixel)
			if way.y > -0.05:
				continue
			var place := from + way * ((FLOOR - from.y) / way.y)
			if absf(place.x) > 19 or absf(place.z) > 19:
				continue
			var before := dark.get_pixel(x, y)
			var arrives := 0.0
			for light in 5:
				arrives += 2.0 * effects * light_at(Vector3(light - 3, 0, 0), place)
			var top := maxf(before.r, maxf(before.g, before.b))
			var weight := 0.4 / (top + 0.004) * (0.2 + 0.8 * top / (top + 0.006)) * arrives
			var after := seen.get_pixel(x, y)
			for channel in 3:
				var expected: float = before[channel] + (before[channel] + 0.004) * weight
				strongest = maxf(strongest, expected)
				var off: float = absf(after[channel] - expected) - 0.02 * expected
				if off > worst:
					worst = off
					where = "%s: %s, expected %.3f in channel %d, before %s" % [Vector2i(x, y), after, expected, channel, before]
	check(strongest > 0.4, "%s: the light is bright enough to compare: %.3f" % [label, strongest])
	check(worst < 0.01, "%s: the floor is %.3f off at %s" % [label, worst, where])


# Core's falloff and the wrap of a quarter, for the floor.
func light_at(light: Vector3, place: Vector3) -> float:
	var way := light - place
	var d := way.length()
	if d >= 3.0:
		return 0.0
	var edge := 1.0 - pow(d / 3.0, 4)
	return edge * edge / (maxf(d, 0.2) ** 2) * clampf((way.y / d + 0.25) / 1.25, 0.0, 1.0)


func difference(one: Image, other: Image) -> float:
	var most := 0.0
	for y in range(0, SIZE, 8):
		for x in range(0, SIZE, 8):
			most = maxf(most, absf(one.get_pixel(x, y).get_luminance() - other.get_pixel(x, y).get_luminance()))
	return most


func same(seen: Image, expected: Image, label: String) -> void:
	check(difference(seen, expected) < 0.005, "%s: the largest difference is %.4f" % [label, difference(seen, expected)])


func check(condition: bool, label: String) -> void:
	if not condition:
		failures += 1
		print("FAIL: " + label) # push_error goes to another file
		push_error("FAIL: " + label)
