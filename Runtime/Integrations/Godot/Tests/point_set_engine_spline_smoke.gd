extends SceneTree

# Engine Spline Point Sets (#105), as Unreal's Libera.Runtime.PointSetEngineSpline: the CpuMeshSurface sample with
# its sphere replaced by the Engine Spline slot "Rail", emitting 256 particles evenly along it. A Path3D next to the
# player (the default binding) holds a closed Bezier circle of radius 3 in the XZ plane; every particle starts on it.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>; copy engine-spline.lfxp and engine-spline.system.txt
# next to this script.

const HANDLE = 3.0 * 0.5522847


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var path := Path3D.new()
	var curve := Curve3D.new()
	curve.add_point(Vector3(3, 0, 0), Vector3(0, 0, -HANDLE), Vector3(0, 0, HANDLE))
	curve.add_point(Vector3(0, 0, 3), Vector3(HANDLE, 0, 0), Vector3(-HANDLE, 0, 0))
	curve.add_point(Vector3(-3, 0, 0), Vector3(0, 0, HANDLE), Vector3(0, 0, -HANDLE))
	curve.add_point(Vector3(0, 0, -3), Vector3(-HANDLE, 0, 0), Vector3(HANDLE, 0, 0))
	curve.closed = true
	path.curve = curve
	root.add_child(path)

	var bytes := FileAccess.get_file_as_bytes("res://engine-spline.lfxp")
	if not check(not bytes.is_empty(), "Fixture exists"):
		return
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	if not check(player.play_package(bytes) == 0, "Play the Engine Spline effect"):
		return
	if not check(player.advance(0.0) == 0, "Advance"):
		return
	var system := FileAccess.get_file_as_string("res://engine-spline.system.txt").strip_edges()
	var values: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
	var count := values.size() / 10
	var on_circle := 0
	var positive_x := 0
	var positive_z := 0
	for i in count:
		var p := Vector3(values[i * 10 + 1], values[i * 10 + 2], values[i * 10 + 3])
		if absf(Vector2(p.x, p.z).length() - 3.0) < 0.05 and absf(p.y) < 0.01:
			on_circle += 1
		if p.x > 0.0:
			positive_x += 1
		if p.z > 0.0:
			positive_z += 1
		if i == 0:
			print("OBS: first particle ", p)
	print("OBS: CPU ", count, " particles, ", on_circle, " on the circle, ", positive_x, " +x, ", positive_z, " +z")
	if not check(count == 256 and on_circle == count and positive_x > 100 and positive_z > 100,
			"Every particle starts on the Path3D circle, all the way round"):
		return
	player.stop()
	print("PASS: Godot Engine Spline Point Sets match Unreal")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
