extends SceneTree

# Large worlds (#144 stage 5, docs/design/vm-typed-values.md "The float/double boundary (origin)"). Core keeps every
# effect value relative to the instance origin O (the first Owner Matrix's position); Godot places the output with
# EffectToHost x Translate(O), the translation taken relative to the sort anchor in double.
#   - Draw placement: the draw-order fixture (two Direct Draw quads 1 m in front of and behind the owner, red and
#     green) with its owner a million metres out, seen from 10 m away: both quads must cover the same pixels as the
#     same scene at the world origin (Godot's single-precision camera allows a few pixels).
#   - Particles: bounds-cpu-owner (bounds-cpu-auto drawn at its Owner Matrix) with its owner at (3, 0, -2) and at (1e6 + 3, 0, -2): the effect-relative particle
#     values must be identical, get_effect_origin must report the owner position, and the Auto box (world) must sit a
#     million metres out around origin + relative particle centres.
# Needs a real window. LIBERAFX_PIXEL_ARTIFACTS keeps the captures.
const SIZE := Vector2i(320, 240)
const FAR := Vector3(1.0e6, 0, -2.0e5)
const NEAR_OWNER := Vector3(3, 0, -2)
const MAX_CENTROID_SHIFT := 4.0 # pixels
var artifact_dir := ""
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	artifact_dir = OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	if DisplayServer.get_name() == "headless":
		push_error("FAIL: a real display backend is required")
		quit(1)
		return
	await placement()
	await particles()
	if failures == 0:
		print("PASS: Godot places effects a million metres out as at the origin (draws, particles, Auto bounds)")
		quit(0)
	else:
		push_error("FAIL: %d far-origin checks failed" % failures)
		quit(1)


func check(condition: bool, label: String) -> void:
	if condition:
		print("PASS ", label)
	else:
		failures += 1
		push_error("FAIL " + label)


# --- Draw placement --------------------------------------------------------------------------------------------------
func placement() -> void:
	var bytes := FileAccess.get_file_as_bytes("res://draw-order.lfxp")
	if bytes.is_empty():
		check(false, "compiler fixture res://draw-order.lfxp exists")
		return
	var at_zero: Dictionary = await coverage(bytes, Vector3.ZERO, "origin")
	var far: Dictionary = await coverage(bytes, FAR, "far")
	for color in ["red", "green"]:
		print("OBS ", color, ": origin ", at_zero[color], " far ", far[color])
		check(at_zero[color].count > 50, "the %s quad is drawn at the world origin" % color)
		check(far[color].count > 50, "the %s quad is drawn a million metres out" % color)
		if at_zero[color].count > 0 and far[color].count > 0:
			check(at_zero[color].centroid.distance_to(far[color].centroid) <= MAX_CENTROID_SHIFT,
					"the %s quad covers the same pixels a million metres out" % color)


func coverage(bytes: PackedByteArray, base: Vector3, label: String) -> Dictionary:
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	viewport.world_3d.environment = environment
	var camera := Camera3D.new()
	camera.fov = 30.0
	camera.far = 100.0
	viewport.add_child(camera)
	# Oblique, so the quad in front and the one behind both show.
	camera.look_at_from_position(base + Vector3(2.5, 1.5, 10), base)
	camera.make_current()
	var owner := Node3D.new()
	owner.position = base
	viewport.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if player._play_package(bytes) != 0 or not player.is_playing():
		check(false, label + ": draw-order.lfxp plays")
	player.set_process_internal(false)
	for i in range(4):
		player._advance(1.0 / 60.0)
		await process_frame
	await RenderingServer.frame_post_draw
	var image: Image = load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), "viewport")
	if not artifact_dir.is_empty():
		image.save_png(artifact_dir.path_join("far-origin-" + label + ".png"))
	var origin: PackedFloat64Array = player.get_effect_origin()
	print("OBS ", label, " effect origin ", origin)
	check(origin.size() == 4 and origin[3] == 1.0 and Vector3(origin[0], origin[1], origin[2]).distance_to(base) < 1e-3,
			label + ": the effect origin is the owner position")
	# #375: a rotation (kind 7) turns with the axes and a length (kind 8) only changes units.
	check(player.convert_coordinates(PackedFloat64Array([0.1, 0.2, 0.3, 0.9]), 7, true) == PackedFloat64Array([-0.1, -0.2, 0.3, 0.9]),
			label + ": an effect rotation is Godot's")
	check(player.convert_coordinates(PackedFloat64Array([0.25]), 8, true) == PackedFloat64Array([0.25]),
			label + ": an effect length is in metres")
	check(player.convert_coordinates(PackedFloat64Array([1, 2]), 7, true).is_empty(), label + ": a wrong width is refused")
	var out := {"red": {"count": 0, "centroid": Vector2.ZERO}, "green": {"count": 0, "centroid": Vector2.ZERO}}
	for y in range(image.get_height()):
		for x in range(image.get_width()):
			var pixel := image.get_pixel(x, y)
			var key := ""
			if pixel.r > 0.6 and pixel.g < 0.3 and pixel.b < 0.3:
				key = "red"
			elif pixel.g > 0.6 and pixel.r < 0.3 and pixel.b < 0.3:
				key = "green"
			if key.is_empty():
				continue
			out[key].count += 1
			out[key].centroid += Vector2(x, y)
	for key in out:
		if out[key].count > 0:
			out[key].centroid /= float(out[key].count)
	player.stop()
	viewport.queue_free()
	await process_frame
	return out


# --- Particles -------------------------------------------------------------------------------------------------------
func particles() -> void:
	var bytes := FileAccess.get_file_as_bytes("res://bounds-cpu-owner.lfxp")
	var system := FileAccess.get_file_as_string("res://bounds-cpu-system.txt").strip_edges()
	if bytes.is_empty() or system.is_empty():
		check(false, "compiler fixtures res://bounds-cpu-owner.lfxp and bounds-cpu-system.txt exist")
		return
	var near := play(bytes, NEAR_OWNER)
	var far := play(bytes, FAR + NEAR_OWNER)
	if near.is_empty() or far.is_empty():
		return
	for i in range(30):
		near.player._advance(1.0 / 60.0)
		far.player._advance(1.0 / 60.0)
		await process_frame
	var a: PackedFloat64Array = near.player.call("_test_read_cpu_particles", system)
	var b: PackedFloat64Array = far.player.call("_test_read_cpu_particles", system)
	check(not a.is_empty() and a == b, "effect-relative particles are identical a million metres out (%d values)" % a.size())
	var origin: PackedFloat64Array = far.player.get_effect_origin()
	var o := Vector3(origin[0], origin[1], origin[2]) if origin.size() >= 3 else Vector3.ZERO
	check(o.distance_to(FAR + NEAR_OWNER) < 1e-3, "the far effect origin is its owner position: " + str(o))
	var boxes := []
	for entry in far.player.get_render_stats().get("draw_bounds", []):
		if entry.kind == "cpu":
			boxes.append(entry.transform * entry.aabb)
	var inside := boxes.size() == 1
	if inside:
		# Godot's single-precision world: 1e6 m is 0.0625 m apart, so the box may miss a centre by that much.
		var box: AABB = boxes[0].grow(0.25)
		for i in range(0, b.size(), 10):
			var centre := o + Vector3(b[i + 1], b[i + 2], -b[i + 3]) # Godot basis (x, y, -z)
			inside = inside and box.has_point(centre)
	print("OBS far Auto box ", boxes)
	check(inside, "the far Auto box holds origin + every relative particle centre")
	for scene in [near, far]:
		scene.player.stop()
		scene.owner.queue_free()
	await process_frame


func play(bytes: PackedByteArray, position: Vector3) -> Dictionary:
	var owner := Node3D.new()
	owner.position = position
	root.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if player._play_package(bytes) != 0 or not player.is_playing():
		check(false, "bounds-cpu-owner.lfxp plays at " + str(position))
		return {}
	player.set_process_internal(false)
	return {"owner": owner, "player": player}
