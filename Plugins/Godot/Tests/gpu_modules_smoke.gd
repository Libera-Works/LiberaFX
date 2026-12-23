extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #175 box 5 GPU standard modules in Godot, same expectations as Unreal's Libera.Runtime.GpuModules and Unity's
# LiberaGpuModulesVerification: the GpuStandardModules sample runs the same module stack (Initialize Particle, Point
# Attraction Force, Limit Velocity, Velocity / Color / Size over Life) on a CPU row (standard CPU modules) and a GPU row
# (the same groups in kernels) 2 m in front of it; the size of both rows swings with a Wave (#207). Every setting is deterministic, so each GPU particle, moved back by the row
# offset, must match a CPU particle's position, color and size.
# The effect also has a variable (#359) in the Update of each row (their blue) and in the Effect Graph (the red of a
# particle of its own): it starts at 0.75 and is set to 0.25 after half a second, so it is read back before and after.
# Fixtures: LiberaFx.Tests --gpu-modules-fixtures <dir>; copy gpu-modules.lfxp and gpu-modules.txt next to this
# script. Requires LIBERAFX_GODOT_TEST_HOOKS.

const FRAMES := 60
const BEFORE_SET := 20


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var cpu_system := ""
	var effect_system := ""
	var offset := 0.0
	for line in FileAccess.get_file_as_string("res://gpu-modules.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2 and words[0] == "cpu":
			cpu_system = words[1]
		elif words.size() == 2 and words[0] == "effect":
			effect_system = words[1]
		elif words.size() == 2 and words[0] == "offset":
			offset = float(words[1])
	if not check(not cpu_system.is_empty() and not effect_system.is_empty() and offset > 0.0,
			"gpu-modules.txt names the CPU systems and the row offset"):
		return
	var bytes := FileAccess.get_file_as_bytes("res://gpu-modules.lfxp")
	if not check(not bytes.is_empty(), "gpu-modules.lfxp exists"):
		return
	# Root GPU particles need a manually ended root, as in the other package smokes.
	bytes[28] = 0
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play gpu-modules: " + player.get_gpu_error()):
		return
	if not check(refuses_another_table(bytes), "Another instruction table is refused and names the node pack"):
		return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	for frame in BEFORE_SET:
		await process_frame
	if not variables_are(player, cpu_system, effect_system, 0.75):
		return
	for frame in FRAMES - BEFORE_SET:
		await process_frame
	if not variables_are(player, cpu_system, effect_system, 0.25):
		return
	# CPU particles: id, position (3), color (4), size (2).
	var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", cpu_system)
	var cpu_count := cpu.size() / 10
	if not check(cpu_count == 16, "16 CPU particles alive (%d)" % cpu_count):
		return
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return
	var state: PackedFloat32Array = gpu["state"]
	var alive_bytes := state.to_byte_array()
	var matched := 0
	var worst_position := 0.0
	var worst_color := 0.0
	var worst_size := 0.0
	for index in int(gpu["capacity"]):
		if not GpuParticles.alive(alive_bytes, index):
			continue
		var gpu_position := GpuParticles.position(alive_bytes, index)
		var position := gpu_position - Vector3(0, 0, offset)
		var gpu_color := GpuParticles.color(alive_bytes, index)
		var color := [gpu_color.x, gpu_color.y, gpu_color.z, gpu_color.w]
		var gpu_size := GpuParticles.size(alive_bytes, index)
		var size := [gpu_size.x, gpu_size.y]
		# The nearest CPU particle (the rows start 0.5 m apart).
		var best := -1
		var best_distance := INF
		for other in cpu_count:
			var at := other * 10
			var distance := position.distance_to(Vector3(cpu[at + 1], cpu[at + 2], cpu[at + 3]))
			if distance < best_distance:
				best_distance = distance
				best = other
		var at := best * 10
		worst_position = maxf(worst_position, best_distance)
		for lane in 4:
			worst_color = maxf(worst_color, absf(color[lane] - cpu[at + 4 + lane]))
		for lane in 2:
			worst_size = maxf(worst_size, absf(size[lane] - cpu[at + 8 + lane]))
		if matched == 0:
			print("OBS: GPU ", position, " color ", color, " size ", size, "; CPU ",
				Vector3(cpu[at + 1], cpu[at + 2], cpu[at + 3]), " color ", [cpu[at + 4], cpu[at + 5], cpu[at + 6], cpu[at + 7]])
		matched += 1
	print("OBS: %d GPU particles; worst position %.2e m, color %.2e, size %.2e" % [matched, worst_position, worst_color, worst_size])
	if not check(matched == 16, "16 GPU particles alive (%d)" % matched):
		return
	if not check(worst_position < 2e-3 and worst_color < 2e-3 and worst_size < 1e-3,
			"GPU modules match the CPU modules (position %.5f, color %.5f, size %.5f)" % [worst_position, worst_color, worst_size]):
		return
	print("GPU standard modules: the GPU row matches the CPU row")
	quit(0)


# #359: the variable of the CPU row, of the GPU row and of the Effect Graph.
func variables_are(player: Variant, cpu_system: String, effect_system: String, value: float) -> bool:
	var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", cpu_system)
	var effect: PackedFloat64Array = player.call("_test_read_cpu_particles", effect_system)
	if not check(cpu.size() == 160 and effect.size() == 10, "The CPU particles with variables live (%d, %d)" % [cpu.size(), effect.size()]):
		return false
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return false
	var bytes: PackedByteArray = (gpu["state"] as PackedFloat32Array).to_byte_array()
	var seen: Array[float] = [effect[4]]
	for index in 16:
		seen.append(cpu[index * 10 + 6])
	for index in int(gpu["capacity"]):
		if GpuParticles.alive(bytes, index):
			seen.append(GpuParticles.color(bytes, index).z)
	print("OBS: variables: Effect Graph %f, CPU %f, GPU %f, %d in all" % [seen[0], seen[1], seen[-1], seen.size()])
	return check(seen.size() == 33 and seen.all(func(one: float) -> bool: return absf(one - value) < 1e-4),
			"The variables of the Effect Graph, 16 CPU and 16 GPU particles are %.2f: %s" % [value, seen])


# #294: the package played above matches this engine's instruction table; with another table hash it must not play.
func refuses_another_table(bytes: PackedByteArray) -> bool:
	var other := bytes.duplicate()
	var key := "\"table\":\"".to_ascii_buffer()
	var changed := 0
	var at := other.find(key[0])
	while at >= 0 and at + key.size() + 8 <= other.size():
		if other.slice(at, at + key.size()) == key:
			for digit in 8:
				other[at + key.size() + digit] = 48
			changed += 1
		at = other.find(key[0], at + 1)
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	var result: int = player._play_package(other)
	var error: String = player.get_gpu_error()
	print("OBS: %d table hashes changed; result %d: %s" % [changed, result, error])
	holder.queue_free()
	return changed > 0 and result != 0 and error.contains("'libera.nodes.gpu' does not match this engine's shaders")


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
