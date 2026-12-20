extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #197 Moving Home in Godot, same expectations as Unreal's Libera.Runtime.MovingHome and Unity's
# LiberaMovingHomeVerification. Each of a CPU and a GPU pair has a calm and a pushed particle whose Home drifts on the
# same curl noise; a Spring pulls each particle to its Home. The pushed one (ages 0.5-1 s) leaves the calm path and
# settles back onto it, far from where both were born.
# Fixtures: LiberaFx.Tests --moving-home-fixtures <dir>; copy moving-home.lfxp and moving-home.txt next to this script.
# Requires LIBERAFX_GODOT_TEST_HOOKS.

const BIRTH := Vector3(0, 1, 0)


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var ids := {}
	for line in FileAccess.get_file_as_string("res://moving-home.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2:
			ids[words[0]] = words[1]
	if not check(ids.has("cpu-calm") and ids.has("cpu-pushed"), "moving-home.txt names the CPU systems"):
		return
	var bytes := FileAccess.get_file_as_bytes("res://moving-home.lfxp")
	if not check(not bytes.is_empty(), "moving-home.lfxp exists"):
		return
	# Root GPU particles need a manually ended root, as in the other package smokes.
	bytes[28] = 0
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	holder.add_child(player)
	if not check(player.play_package(bytes) == 0, "Play moving-home: " + player.get_gpu_error()):
		return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 20)
	camera.make_current()
	# During the push (age about 0.9 s): the pushed particles have left the calm path.
	await wait_seconds(0.9)
	var pair := read_pairs(player, ids)
	if pair.is_empty():
		return
	print("OBS: during the push CPU separation ", pair[0].distance_to(pair[1]), " GPU separation ", pair[2].distance_to(pair[3]))
	if not check(pair[0].distance_to(pair[1]) > 0.1, "The push moves the CPU particle off the calm path"):
		return
	if not check(pair[2].distance_to(pair[3]) > 0.1, "The push moves the GPU particle off the calm path"):
		return
	await wait_seconds(7.5)
	pair = read_pairs(player, ids)
	if pair.is_empty():
		return
	print("OBS: after 8 s CPU separation ", pair[0].distance_to(pair[1]), " drift ", pair[0].distance_to(BIRTH),
		" GPU separation ", pair[2].distance_to(pair[3]), " drift ", pair[2].distance_to(BIRTH))
	if not check(pair[0].distance_to(pair[1]) < 0.005, "The pushed CPU particle is back on the calm path"):
		return
	if not check(pair[2].distance_to(pair[3]) < 0.005, "The pushed GPU particle is back on the calm path"):
		return
	if not check(pair[0].distance_to(BIRTH) > 0.5 and pair[2].distance_to(BIRTH) > 0.5,
			"The paths drifted away from the birth place (Home moved)"):
		return
	print("Moving Home: pushed particles rejoin the calm path on CPU and GPU")
	quit(0)


# The effect advances with the frame time, so wall-clock seconds are effect seconds (the push window has slack).
func wait_seconds(seconds: float) -> void:
	await create_timer(seconds).timeout
	await process_frame


# [cpu calm, cpu pushed, gpu A, gpu B] positions, or [] after reporting a failure.
func read_pairs(player: Variant, ids: Dictionary) -> Array:
	var calm := position(player.call("_test_read_cpu_particles", ids["cpu-calm"]))
	var pushed := position(player.call("_test_read_cpu_particles", ids["cpu-pushed"]))
	if not check(calm.is_finite() and pushed.is_finite(), "The CPU particles are alive"):
		return []
	var gpu := []
	for program in 2:
		var result: Dictionary = player.call("_test_read_gpu_particles", program)
		if not check(result.get("result", -1) == 0, "GPU particle readback: " + str(result.get("error", ""))):
			return []
		var state: PackedFloat32Array = result["state"]
		var alive_bytes := state.to_byte_array()
		for index in int(result["capacity"]):
			if GpuParticles.alive(alive_bytes, index):
				gpu.append(GpuParticles.position(alive_bytes, index))
				break
	if not check(gpu.size() == 2, "Both GPU particles are alive"):
		return []
	return [calm, pushed, gpu[0], gpu[1]]


# The first CPU particle's position from _test_read_cpu_particles (id, position, color, size per particle).
func position(values: PackedFloat64Array) -> Vector3:
	if values.size() < 10:
		return Vector3(INF, INF, INF)
	return Vector3(values[1], values[2], values[3])


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
