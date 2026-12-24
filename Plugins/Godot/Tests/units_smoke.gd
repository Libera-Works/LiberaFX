extends SceneTree

# #162 units (docs/design/units.md): units.lfxp of CommentImageSmokeTests --units-fixtures <dir>
# (WorldFieldTests.WriteUnitsFixture) played on an owner node with scale 2 that moves +x at 1 m/s from x = 2 m.
# After 60 frames of 1/60 s:
#   - each Probe particle's Field readings (its colour) match units.txt, which Core produced under the Unity and Unreal
#     bases: the owner's position and scale reach the Field in metres;
#   - the drawn sprites (the CPU draw's Auto box, padding 0) sit at x = 5 and 7 m and are Size x 20 m x 0.05 high: the
#     Render Graph sizes them by their camera distance, so the camera, the positions and the owner's scale must each be
#     converted exactly once (a distance taken in the owner's scaled space would halve them).
# Godot basis: effect (x, y, z) is Godot (x, y, -z), 1 unit per metre. Needs a real window.
const EPSILON := 0.002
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
	if DisplayServer.get_name() == "headless":
		push_error("FAIL: a real display backend is required")
		quit(1)
		return
	var lines := FileAccess.get_file_as_string("res://units.txt").strip_edges().split("\n")
	var system := ""
	var owner_line := PackedFloat64Array()
	var camera_line := PackedFloat64Array()
	var probes := []
	for line in lines:
		var parts: PackedStringArray = line.strip_edges().split(" ")
		var values := PackedFloat64Array()
		for index in range(1, parts.size()):
			values.append(parts[index].to_float())
		match parts[0]:
			"system": system = parts[1]
			"owner": owner_line = values
			"camera": camera_line = values
			"probe": probes.append(values)
	var start := owner_line[0]
	var speed := owner_line[1]
	var scale_factor := owner_line[2]
	var frames := int(owner_line[3])
	var camera := Camera3D.new()
	root.add_child(camera)
	# Effect (6, 0, -20) looking +z: Godot (6, 0, 20) looking -z (the default).
	camera.position = Vector3(camera_line[0], camera_line[1], -camera_line[2])
	camera.make_current()
	var owner := Node3D.new()
	owner.position = Vector3(start, 0, 0)
	owner.scale = Vector3.ONE * scale_factor
	root.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	var bytes := FileAccess.get_file_as_bytes("res://units.lfxp")
	if bytes.is_empty() or player._play_package(bytes) != 0 or not player.is_playing():
		push_error("FAIL: units.lfxp does not play")
		quit(1)
		return
	player.set_process_internal(false)
	await process_frame
	for frame in range(1, frames + 1):
		owner.position = Vector3(start + speed * frame / 60.0, 0, 0)
		player._advance(1.0 / 60.0)
		await process_frame
	await process_frame
	# Field readings (the particle colour) as Core gives them in both bases.
	var values: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
	var sizes := []
	check(values.size() == 10 * probes.size(), "both Probe particles live (%d values)" % values.size())
	for index in range(min(probes.size(), values.size() / 10)):
		var offset := index * 10
		var reading := [values[offset + 4], values[offset + 5], values[offset + 6], values[offset + 7]]
		var expected: PackedFloat64Array = probes[index]
		var same := true
		for lane in range(4):
			same = same and absf(reading[lane] - expected[lane]) < EPSILON
		print("OBS probe ", index, ": ", reading, " expected ", expected)
		check(same, "probe %d: the Field reads the owner's position and scale in metres" % index)
		sizes.append(values[offset + 9])
	# The drawn sprites: the CPU draw's world box (Auto, padding 0), Godot units = metres.
	var boxes := []
	for entry in player.get_render_stats().get("draw_bounds", []):
		if entry.kind == "cpu":
			boxes.append(entry.transform * entry.aabb)
	check(boxes.size() == 1, "one CPU draw box (%d)" % boxes.size())
	if boxes.size() == 1 and not sizes.is_empty():
		var box: AABB = boxes[0]
		var centre := box.get_center()
		var distance := Vector2(1, camera_line[2]).length() # each particle is 1 m off the camera's x and 20 m in front
		var size: float = sizes[0] * distance * camera_line[3]
		var ratio := box.size.y * 0.5 / size
		print("OBS box ", box, " centre ", centre, " expected size ", size, " ratio ", ratio)
		check(absf(centre.x - 6) < 0.05 and absf(centre.y) < 0.05 and absf(centre.z) < 0.05,
				"the particles are drawn around x = 6 m (owner at 3 m, scale 2)")
		check(box.size.x * 0.5 > 1 and box.size.x * 0.5 < 1 + 0.75 * size,
				"the particles are 2 m apart (1 m local spacing x owner scale 2)")
		check(ratio > 0.45 and ratio < 0.75, "the sprites are Size x camera distance x 0.05 in metres (half height %f)" % ratio)
	player.stop()
	if failures == 0:
		print("PASS: Godot plays units.lfxp in metres: Field readings, positions and camera-distance sizes match Core")
		quit(0)
	else:
		push_error("FAIL: %d units checks failed" % failures)
		quit(1)


func check(condition: bool, label: String) -> void:
	if condition:
		print("PASS ", label)
	else:
		failures += 1
		push_error("FAIL " + label)
