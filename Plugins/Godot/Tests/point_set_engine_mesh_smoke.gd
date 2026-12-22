extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Engine Mesh Point Sets (#103), as Unreal's Libera.Runtime.PointSetEngineMesh: the CpuMeshSurface sample
# and the GPU Point Set fixture with their sphere replaced by the Engine Mesh "/Engine/BasicShapes/Cube.Cube",
# bound here to a 1 m BoxMesh. Every CPU and GPU particle starts on a face of the cube.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>; copy engine-mesh.lfxp, engine-mesh.system.txt
# and gpu-engine-mesh.lfxp next to this script. Needs a real RenderingDevice (not headless).
# #161: engine-mesh-tip.lfxp emits only from the tip of a 1 m cone (Point Set Weight on the effect's height), bound here
# to a Y-up CylinderMesh with top radius 0. Godot's right-handed basis mirrors Z; every particle must sit on the tip.

const IDENTITY = "/Engine/BasicShapes/Cube.Cube"
const CONE = "/Engine/BasicShapes/Cone.Cone"


class WarningLog extends Logger:
	var lines := PackedStringArray()

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor_notify: bool, _error_type: int,
			_script_backtraces: Array[ScriptBacktrace]) -> void:
		lines.append(rationale if rationale else code)


func _initialize() -> void:
	run.call_deferred()


func spawn(path: String, gpu: bool) -> Variant:
	var bytes := FileAccess.get_file_as_bytes(path)
	if not check(not bytes.is_empty(), "Fixture exists: " + path):
		return null
	if gpu:
		bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	var box := BoxMesh.new()
	box.size = Vector3.ONE
	if not check(player.set_mesh_binding(IDENTITY, box) == 0, "Bind the cube"):
		return null
	if not check(player._play_package(bytes) == 0, "Play " + path + ": " + player.get_gpu_error()):
		return null
	return player


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()

	# Unbound: play refuses.
	var unbound: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(unbound)
	if not check(unbound._play_package(FileAccess.get_file_as_bytes("res://engine-mesh.lfxp")) != 0, "Play without the binding fails"):
		return
	unbound.queue_free()

	var cpu: Variant = spawn("res://engine-mesh.lfxp", false)
	if cpu == null:
		return
	if not check(cpu._advance(0.0) == 0, "Advance"):
		return
	var system := FileAccess.get_file_as_string("res://engine-mesh.system.txt").strip_edges()
	var values: PackedFloat64Array = cpu.call("_test_read_cpu_particles", system)
	var count := values.size() / 10
	var on_face := 0
	var top := 0
	var bottom := 0
	for i in count:
		var p := Vector3(values[i * 10 + 1], values[i * 10 + 2], values[i * 10 + 3])
		var extent := maxf(absf(p.x), maxf(absf(p.y), absf(p.z)))
		if extent > 0.49 and extent < 0.6:
			on_face += 1
		if p.y > 0.4:
			top += 1
		if p.y < -0.4:
			bottom += 1
	print("OBS: CPU ", count, " particles, ", on_face, " on a face, ", top, " top, ", bottom, " bottom")
	if not check(count == 256 and on_face == count and top > 0 and bottom > 0, "Every CPU particle starts on a face of the cube"):
		return
	cpu.stop()

	# #161: the cone's tip only, on the effect's up axis (0, 0.5, 0).
	var tip: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(tip)
	var cone := CylinderMesh.new()
	cone.top_radius = 0.0
	cone.bottom_radius = 0.5
	cone.height = 1.0
	if not check(tip.set_mesh_binding(CONE, cone) == 0, "Bind the cone"):
		return
	if not check(tip._play_package(FileAccess.get_file_as_bytes("res://engine-mesh-tip.lfxp")) == 0, "Play the tip effect"):
		return
	if not check(tip._advance(0.0) == 0, "Advance the tip effect"):
		return
	var tip_system := FileAccess.get_file_as_string("res://engine-mesh-tip.system.txt").strip_edges()
	var tip_values: PackedFloat64Array = tip.call("_test_read_cpu_particles", tip_system)
	var tip_count := tip_values.size() / 10
	var on_tip := 0
	for i in tip_count:
		var p := Vector3(tip_values[i * 10 + 1], tip_values[i * 10 + 2], tip_values[i * 10 + 3])
		if absf(p.y - 0.5) < 1e-3 and Vector2(p.x, p.z).length() < 1e-3:
			on_tip += 1
		if i == 0:
			print("OBS: tip particle ", p)
	print("OBS: tip ", tip_count, " particles, ", on_tip, " on the tip")
	if not check(tip_count == 256 and on_tip == tip_count, "Every particle starts on the cone's tip"):
		return
	tip.stop()

	# #192: three copies of the cube, 2 m along X and 4 m along Z apart, made by a Procedural Model of the Attribute Graph.
	var row: Variant = spawn("res://engine-mesh-row.lfxp", false)
	if row == null:
		return
	if not check(row._advance(0.0) == 0, "Advance the row effect"):
		return
	var row_values: PackedFloat64Array = row.call("_test_read_cpu_particles", FileAccess.get_file_as_string("res://engine-mesh-row.system.txt").strip_edges())
	var row_count := row_values.size() / 10
	var copies := [0, 0, 0]
	for i in row_count:
		var p := Vector3(row_values[i * 10 + 1], row_values[i * 10 + 2], row_values[i * 10 + 3])
		var copy := clampi(roundi(p.x / 2), 0, 2)
		p -= Vector3(2, 0, 4) * copy
		if absf(maxf(absf(p.x), maxf(absf(p.y), absf(p.z))) - 0.5) < 1e-3:
			copies[copy] += 1
	print("OBS: row ", row_count, " particles, on the copies ", copies)
	if not check(row_count == 256 and copies.min() > 40 and copies[0] + copies[1] + copies[2] == row_count,
			"Every particle starts on a copy of the cube, and each copy has particles"):
		return
	row.stop()

	# #192: too many copies for a Procedural Model: the set is empty, and the log says once why, for both players of the effect.
	var log := WarningLog.new()
	OS.add_logger(log)
	for _player in 2:
		var full: Variant = spawn("res://engine-mesh-full.lfxp", false)
		if full == null:
			return
		for _step in 3:
			if not check(full._advance(1.0 / 60) == 0, "Advance the effect with too many copies"):
				return
		full.stop()
	OS.remove_logger(log)
	var told := 0
	for line in log.lines:
		if "is empty: its Procedural Model cannot be built: with " in line and "of the Point Set 'Cube' it has too many vertices" in line:
			told += 1
	print("OBS: an empty Point Set was told ", told, " time(s): ", log.lines)
	if not check(told == 1, "One warning says which Point Set is empty and why"):
		return

	var gpu: Variant = spawn("res://gpu-engine-mesh.lfxp", true)
	if gpu == null:
		return
	# 500 ms of 1/60 s frames (the runner's --fixed-fps 60).
	for _frame in 30:
		await process_frame
	var read: Dictionary = gpu.call("_test_read_gpu_particles", 0)
	if not check(read.get("result", -1) == 0, "GPU particle readback: " + str(read.get("error", ""))):
		return
	var state: PackedFloat32Array = read["state"]
	var state_bytes := state.to_byte_array()
	var alive := 0
	var gpu_on_face := 0
	var axis_normal := 0
	var twelve := 0
	for index in int(read["capacity"]):
		if not GpuParticles.alive(state_bytes, index):
			continue
		alive += 1
		var gpu_position := GpuParticles.position(state_bytes, index)
		var extent := maxf(absf(gpu_position.x), maxf(absf(gpu_position.y), absf(gpu_position.z)))
		if extent > 0.499 and extent < 0.501:
			gpu_on_face += 1
		var gpu_color := GpuParticles.color(state_bytes, index)
		var normal := Vector3(gpu_color.x, gpu_color.y, gpu_color.z)
		if absf(maxf(absf(normal.x), maxf(absf(normal.y), absf(normal.z))) - 1.0) < 1e-3 and absf(normal.length() - 1.0) < 1e-3:
			axis_normal += 1
		if gpu_color.w == 12:
			twelve += 1
		if alive == 1:
			print("OBS: GPU particle ", gpu_position, ", normal ", normal, ", triangles ", gpu_color.w)
	print("OBS: GPU alive ", alive, ", on a face ", gpu_on_face, ", axis normals ", axis_normal, ", 12 triangles ", twelve)
	if not check(alive == 64 and gpu_on_face == 64 and axis_normal == 64 and twelve == 64, "Every GPU particle starts on the cube"):
		return
	gpu.stop()
	print("PASS: Godot Engine Mesh Point Sets match Unreal")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
