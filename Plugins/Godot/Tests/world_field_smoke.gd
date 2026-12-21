extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# World Field (W2/W6-1 in Godot, #82 W8): the Crystal (origin) and the Aura (x = 3) share one
# native frame. Fixtures: dotnet run --project Tests -- --world-field-fixtures <dir>; copy
# crystal.lfxp, aura.lfxp, world-field.txt and world-field-kinds.txt next to this script. Same expectations as
# Unreal's Libera.Runtime.WorldField. Requires LIBERAFX_GODOT_TEST_HOOKS.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var lines := FileAccess.get_file_as_string("res://world-field.txt").strip_edges().split("\n")
	if not check(lines.size() == 2, "Two World Field fixtures"):
		return
	var players: Array = []
	var systems: Array = []
	for i in 2:
		var parts := lines[i].strip_edges().split(" ", false)
		var bytes := FileAccess.get_file_as_bytes("res://" + parts[1])
		if not check(parts.size() == 3 and not bytes.is_empty(), "Fixture " + parts[0] + " exists"):
			return
		# Root GPU particles (the Crystal's) need a manually ended root, as on Unreal.
		bytes[28] = 0
		var holder := Node3D.new()
		# The fixtures place their systems through Owner Matrix -> Draw Matrix (#92).
		holder.position = Vector3(3.0 * i, 0, 0)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
		holder.add_child(player)
		if not check(player.play_package(bytes) == 0, "Play " + parts[0] + ": " + player.get_gpu_error()):
			return
		players.append(player)
		systems.append(parts[2])
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(1.5, 0, 10)
	camera.make_current()
	for frame in 4:
		await process_frame
	for player in players:
		var stats: Dictionary = player.get_render_stats()
		if not check(stats.get("simulation_shared_frame_effects", 0) == 2, "Both effects share one native frame: " + str(stats)):
			return
	var ki := particle(players[0].call("_test_read_cpu_particles", systems[0]), 1)
	var closer := particle(players[1].call("_test_read_cpu_particles", systems[1]), 1)
	var farther := particle(players[1].call("_test_read_cpu_particles", systems[1]), 2)
	print("OBS: Crystal Ki ", ki, "; Aura pull ", closer, " / ", farther)
	if not check(ki.size() == 4 and closer.size() == 4 and farther.size() == 4, "Crystal and Aura particles alive"):
		return
	if not check(near(ki[0], 1.0 - 4.0 / 4.5) and near(ki[1], 1) and near(ki[2], 4) and near(ki[3], 1),
			"Crystal sees the nearest Aura particle 4 away"):
		return
	if not check(near(closer[0], -1.2) and near(closer[1], 0) and near(closer[3], 0.6), "Near Aura particle is pulled with weight 0.6"):
		return
	if not check(near(farther[0], -1) and near(farther[3], 0.5), "Far Aura particle is pulled with weight 0.5"):
		return
	# W6-1: the Crystal's GPU particle (effect origin) reads Ki on the GPU; Size.x = nearest x.
	var gpu: Dictionary = players[0].call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return
	var state: PackedFloat32Array = gpu["state"]
	var found := false
	var alive_bytes := state.to_byte_array()
	for index in int(gpu["capacity"]):
		if not GpuParticles.alive(alive_bytes, index):
			continue
		found = true
		var gpu_color := GpuParticles.color(alive_bytes, index)
		var color := [gpu_color.x, gpu_color.y, gpu_color.z, gpu_color.w]
		var gpu_size := GpuParticles.size(alive_bytes, index)
		print("OBS: GPU Ki ", color, ", nearest x ", gpu_size.x)
		if not check(close4(color, ki) and absf(gpu_size.x - 4) < 1e-4, "GPU and CPU read the same Ki"):
			return
		# Field kinds (docs/design/field-kinds.md): Size.y = Force x of Kinds = (Noise x Bounds) + Slope,
		# as the CPU computes it (world-field-kinds.txt). Noise in float on both sides: 1e-3.
		var kinds_expected := FileAccess.get_file_as_string("res://world-field-kinds.txt").strip_edges().to_float()
		print("OBS: GPU Kinds force x ", gpu_size.y, ", CPU ", kinds_expected)
		if not check(absf(gpu_size.y - kinds_expected) < 1e-3, "GPU reads the Field kinds as the CPU does"):
			return
		break
	if not check(found, "A GPU particle is alive"):
		return
	for player in players:
		player.stop()
	print("PASS: Godot World Field: shared CPU frame, Crystal/Aura reads and GPU Ki match Unreal")
	quit(0)


func particle(values: PackedFloat64Array, id: int) -> Array:
	for index in range(0, values.size(), 10):
		if int(values[index]) == id:
			return [values[index + 4], values[index + 5], values[index + 6], values[index + 7]]
	return []


func near(value: float, expected: float) -> bool:
	return absf(value - expected) < 1e-6


func close4(a: Array, b: Array) -> bool:
	for i in 4:
		if absf(a[i] - b[i]) > 1e-4:
			return false
	return true


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
