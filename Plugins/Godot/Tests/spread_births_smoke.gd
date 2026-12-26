extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #437 births spread along the way of a moving emitter, same expectations as Unreal's Libera.Runtime.SpreadBirths and
# Unity's LiberaSpreadBirthsVerification: the owner flies and turns every frame. The births of a frame lie apart from each
# other, and the GPU Particle has each of them where the CPU system has it (GPU slot n - 1 is CPU particle n).
# #502: with the switch off the births of a frame are together at the owner's new place, and the Emitter Delta of their first
# Update is none, on the CPU and on the GPU. #562: that Update has no time yet either, so CPU and GPU agree here too.
# Fixtures: LiberaFx.Tests --spread-births-fixtures <dir>; spread-births(-off).lfxp and spread-births.txt next to this script.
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
	if not check(ids.has("cpu"), "spread-births.txt names the CPU system"):
		return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 20)
	camera.make_current()
	for spread in [true, false]:
		if not await fly(ids["cpu"], spread):
			return
	print("Spread births: GPU and CPU agree")
	quit(0)


func fly(system: String, spread: bool) -> bool:
	var file := "res://spread-births.lfxp" if spread else "res://spread-births-off.lfxp"
	var bytes := FileAccess.get_file_as_bytes(file)
	if not check(not bytes.is_empty(), "%s exists" % file):
		return false
	# Root GPU particles need a manually ended root, as in the other package smokes.
	bytes[28] = 0
	var holder := Node3D.new()
	var current := Transform3D(Basis(), Vector3(1, 2, 3))
	holder.transform = current
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play " + file + ": " + player.get_gpu_error()):
		return false
	var step := Transform3D(Basis(Vector3(1, 1, 1).normalized(), deg_to_rad(20.0)), Vector3(0.5, 0, 0))
	for frame in 12:
		current = current * step
		holder.transform = current
		await process_frame
	var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return false
	var state: PackedByteArray = (gpu["state"] as PackedFloat32Array).to_byte_array()
	var count := cpu.size() / 10
	if not check(count > 12, "More births than frames (%d)" % count):
		return false
	var largest := 0.0
	var newborn := 0
	var newest := Vector3(cpu[(count - 1) * 10 + 1], cpu[(count - 1) * 10 + 2], cpu[(count - 1) * 10 + 3])
	var together := 0
	var previous := Vector3.INF
	for index in count:
		var at := Vector3(cpu[index * 10 + 1], cpu[index * 10 + 2], cpu[index * 10 + 3])
		var slot := int(cpu[index * 10]) - 1
		if not check(GpuParticles.alive(state, slot), "GPU particle %d is alive" % slot):
			return false
		# The Color holds what the Emitter Delta of the last Update made of the position.
		var color := GpuParticles.color(state, slot)
		if not check(color.w == cpu[index * 10 + 7], "Particle ID and a whole quotient: CPU %s, GPU %s" % [cpu[index * 10 + 7], color.w]):
			return false
		var moved := Vector3(color.x, color.y, color.z)
		var cpu_moved := Vector3(cpu[index * 10 + 4], cpu[index * 10 + 5], cpu[index * 10 + 6])
		largest = maxf(largest, GpuParticles.position(state, slot).distance_to(at))
		if spread:
			largest = maxf(largest, moved.distance_to(cpu_moved))
		elif at.distance_to(newest) < 1e-4:
			newborn += 1
			largest = maxf(largest, maxf(moved.distance_to(at), cpu_moved.distance_to(at)))
		if at.distance_to(previous) < 1e-4:
			together += 1
		previous = at
	holder.queue_free()
	print("OBS: ", count, " births, ", together, " on the place of another, ", newborn, " just born together, largest distance ", largest)
	if spread:
		return check(together == 0, "No two births share a place") \
			and check(largest < 2e-3, "The GPU has every birth where the CPU has it")
	return check(newborn > 1, "The births of the last frame are together") \
		and check(largest < 2e-3, "A birth that is not spread is where the CPU has it, and the emitter has not moved since")


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
