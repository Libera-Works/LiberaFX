extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #437 births spread along the way of a moving emitter, same expectations as Unreal's Libera.Runtime.SpreadBirths and
# Unity's LiberaSpreadBirthsVerification: the owner flies and turns every frame. The births of a frame lie apart from each
# other, and the GPU Particle has each of them where the CPU system has it (GPU slot n - 1 is CPU particle n).
# Fixtures: LiberaFx.Tests --spread-births-fixtures <dir>; spread-births.lfxp and spread-births.txt next to this script.
# Requires LIBERAFX_GODOT_TEST_HOOKS.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var ids := {}
	for line in FileAccess.get_file_as_string("res://spread-births.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2:
			ids[words[0]] = words[1]
	var bytes := FileAccess.get_file_as_bytes("res://spread-births.lfxp")
	if not check(ids.has("cpu") and not bytes.is_empty(), "The spread births fixture exists"):
		return
	# Root GPU particles need a manually ended root, as in the other package smokes.
	bytes[28] = 0
	var holder := Node3D.new()
	var current := Transform3D(Basis(), Vector3(1, 2, 3))
	holder.transform = current
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play spread-births: " + player.get_gpu_error()):
		return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 20)
	camera.make_current()
	var step := Transform3D(Basis(Vector3(1, 1, 1).normalized(), deg_to_rad(20.0)), Vector3(0.5, 0, 0))
	for frame in 12:
		current = current * step
		holder.transform = current
		await process_frame
	var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", ids["cpu"])
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return
	var state: PackedByteArray = (gpu["state"] as PackedFloat32Array).to_byte_array()
	var count := cpu.size() / 10
	if not check(count > 12, "More births than frames (%d)" % count):
		return
	var largest := 0.0
	var together := 0
	var previous := Vector3.INF
	for index in count:
		var at := Vector3(cpu[index * 10 + 1], cpu[index * 10 + 2], cpu[index * 10 + 3])
		var slot := int(cpu[index * 10]) - 1
		if not check(GpuParticles.alive(state, slot), "GPU particle %d is alive" % slot):
			return
		largest = maxf(largest, GpuParticles.position(state, slot).distance_to(at))
		# The Color holds what the Emitter Delta of the last Update made of the position.
		var color := GpuParticles.color(state, slot)
		largest = maxf(largest, Vector3(color.x, color.y, color.z).distance_to(
				Vector3(cpu[index * 10 + 4], cpu[index * 10 + 5], cpu[index * 10 + 6])))
		if at.distance_to(previous) < 1e-4:
			together += 1
		previous = at
	print("OBS: ", count, " births, ", together, " on the place of another, largest GPU to CPU distance ", largest)
	if not check(together == 0, "No two births share a place"):
		return
	if not check(largest < 2e-3, "The GPU has every birth where the CPU has it"):
		return
	print("Spread births: GPU and CPU agree")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
