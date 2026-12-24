extends SceneTree

# #164 engine content, as Unreal's Libera.Runtime.EngineContent.SplineFollow: spline-follow.lfxp of CommentImageSmokeTests
# --engine-content-fixtures <dir> is CurveFixtures.Orbit on the Engine Spline slot "Rail" with Follow Curve at 1/16 of the
# loop a second and no orbit radius. A Path3D next to the player (the default binding) is a closed circle of radius 3 m
# in the XZ plane; the 8 particles are born on the 45 degree grid of that circle and after 60 frames of 1/60 s each has
# ridden 22.5 degrees along it, still on the circle.
const HANDLE := 3 * 0.5522847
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
	var system := ""
	var particles := 0
	var radius := 0.0
	var frames := 0
	var shift := 0.0
	for line in FileAccess.get_file_as_string("res://spline-follow.txt").strip_edges().split("\n"):
		var parts: PackedStringArray = line.strip_edges().split(" ")
		match parts[0]:
			"system": system = parts[1]
			"follow":
				particles = parts[1].to_int()
				radius = parts[2].to_float()
				frames = parts[3].to_int()
				shift = parts[4].to_float()
	var handle := HANDLE * radius / 3
	var path := Path3D.new()
	var curve := Curve3D.new()
	curve.add_point(Vector3(radius, 0, 0), Vector3(0, 0, -handle), Vector3(0, 0, handle))
	curve.add_point(Vector3(0, 0, radius), Vector3(handle, 0, 0), Vector3(-handle, 0, 0))
	curve.add_point(Vector3(-radius, 0, 0), Vector3(0, 0, handle), Vector3(0, 0, -handle))
	curve.add_point(Vector3(0, 0, -radius), Vector3(-handle, 0, 0), Vector3(handle, 0, 0))
	curve.closed = true
	path.curve = curve
	root.add_child(path)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	var bytes := FileAccess.get_file_as_bytes("res://spline-follow.lfxp")
	if bytes.is_empty() or player._play_package(bytes) != 0:
		push_error("FAIL: spline-follow.lfxp does not play")
		quit(1)
		return
	player.set_process_internal(false)
	player._advance(1.0 / 60.0)
	var born := offsets(player, system, particles, radius)
	for frame in range(frames):
		player._advance(1.0 / 60.0)
	var rode := offsets(player, system, particles, radius)
	print("OBS grid offsets at birth ", born, ", after ", frames, " frames ", rode, " (expected ", shift, ")")
	check(born.size() == particles and rode.size() == particles, "every particle is alive and on the circle")
	for i in born.size():
		check(born[i] < 1.0, "particle %d is born on the 45 degree grid" % i)
	for i in rode.size():
		check(absf(rode[i] - shift) < 2.0, "particle %d has ridden %s degrees along the Path3D" % [i, shift])
	player.stop()
	if failures == 0:
		print("PASS: Godot particles ride the Engine Spline as on Unreal")
		quit(0)
	else:
		push_error("FAIL: %d spline follow checks failed" % failures)
		quit(1)


# How far each particle sits off the 45 degree grid of the circle (folded to 0..22.5); empty when one left the circle.
func offsets(player: Variant, system: String, particles: int, radius: float) -> Array:
	var values: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
	var result := []
	if values.size() != 10 * particles:
		push_error("FAIL: %d particles alive, expected %d" % [values.size() / 10, particles])
		return result
	for i in particles:
		var p := Vector3(values[i * 10 + 1], values[i * 10 + 2], values[i * 10 + 3])
		if absf(Vector2(p.x, p.z).length() - radius) >= 0.05 or absf(p.y) >= 0.01:
			push_error("FAIL: particle %d %s is off the circle" % [i, p])
			return []
		var angle := rad_to_deg(atan2(p.z, p.x))
		var offset := fposmod(angle, 45.0)
		result.append(minf(offset, 45.0 - offset))
	return result


func check(condition: bool, label: String) -> void:
	if condition:
		print("PASS ", label)
	else:
		failures += 1
		push_error("FAIL " + label)
