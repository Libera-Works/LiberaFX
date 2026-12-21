extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #182 GPU Emitter Delta Matrix in Godot, same expectations as Unreal's Libera.Runtime.GpuEmitterDelta and Unity's
# LiberaGpuEmitterDeltaVerification: the effect's Owner Matrix is the Emitter Matrix of a CPU system and of a GPU
# Particle. The owner moves by one fixed step D (0.5 along X and a 10 degree turn) every frame, so each simulation step
# has a non-identity Emitter Delta Matrix. The CPU system writes Decompose(Delta Matrix) Position and Rotation
# (Quaternion) into its particle; the GPU Particle does the same from emitterDeltaMatrix, and Velocity =
# emitterDeltaPosition. GPU and CPU must agree.
# Fixtures: LiberaFx.Tests --emitter-delta-fixtures <dir>; copy emitter-delta.lfxp and emitter-delta.txt next to this
# script. Requires LIBERAFX_GODOT_TEST_HOOKS.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var cpu_system := ""
	for line in FileAccess.get_file_as_string("res://emitter-delta.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2 and words[0] == "cpu":
			cpu_system = words[1]
	if not check(not cpu_system.is_empty(), "emitter-delta.txt names the CPU system"):
		return
	var bytes := FileAccess.get_file_as_bytes("res://emitter-delta.lfxp")
	if not check(not bytes.is_empty(), "emitter-delta.lfxp exists"):
		return
	# Root GPU particles need a manually ended root, as in the other package smokes.
	bytes[28] = 0
	var holder := Node3D.new()
	var start := Transform3D(Basis(), Vector3(1, 2, 3))
	holder.transform = start
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	holder.add_child(player)
	if not check(player.play_package(bytes) == 0, "Play emitter-delta: " + player.get_gpu_error()):
		return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 20)
	camera.make_current()
	# D: half a metre along its own X and 10 degrees about its own Y, once per frame (transform_n+1 = transform_n * D).
	var step := Transform3D(Basis(Vector3.UP, deg_to_rad(10.0)), Vector3(0.5, 0, 0))
	var current := start
	for frame in 8:
		current = current * step
		holder.transform = current
		await process_frame
	var cpu := particle(player.call("_test_read_cpu_particles", cpu_system), 1)
	if not check(cpu.size() == 7, "The CPU particle is alive"):
		return
	print("OBS: CPU delta position ", [cpu[0], cpu[1], cpu[2]], " quaternion ", [cpu[3], cpu[4], cpu[5], cpu[6]])
	if not check(1.0 - absf(cpu[6]) > 1e-3 and Vector3(cpu[0], cpu[1], cpu[2]).length() > 0.1,
			"The CPU Delta Matrix turns and moves"):
		return
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return
	var state: PackedFloat32Array = gpu["state"]
	var alive_bytes := state.to_byte_array()
	var found := false
	for index in int(gpu["capacity"]):
		if not GpuParticles.alive(alive_bytes, index):
			continue
		found = true
		var gpu_position := GpuParticles.position(alive_bytes, index)
		var position := [gpu_position.x, gpu_position.y, gpu_position.z]
		var velocity := GpuParticles.velocity(alive_bytes, index)
		var gpu_color := GpuParticles.color(alive_bytes, index)
		var quaternion := [gpu_color.x, gpu_color.y, gpu_color.z, gpu_color.w]
		print("OBS: GPU delta position ", position, " quaternion ", quaternion, " delta position ", velocity)
		for lane in 3:
			if not check(near(position[lane], cpu[lane]), "GPU Decompose(Emitter Delta Matrix) Position matches the CPU"):
				return
		for lane in 4:
			if not check(near(quaternion[lane], cpu[3 + lane]), "GPU Rotation (Quaternion) of the delta matches the CPU"):
				return
		if not check(velocity.is_finite() and velocity.length() > 0.1, "GPU Emitter Delta Position moves"):
			return
		break
	if not check(found, "A GPU particle is alive"):
		return
	print("GPU Emitter Delta: GPU and CPU agree")
	quit(0)


# Position and Color of CPU particle `id` from _test_read_cpu_particles (id, position, color, size per particle).
func particle(values: PackedFloat64Array, id: int) -> Array:
	for index in range(0, values.size(), 10):
		if int(values[index]) == id:
			return [values[index + 1], values[index + 2], values[index + 3],
				values[index + 4], values[index + 5], values[index + 6], values[index + 7]]
	return []


func near(value: float, expected: float) -> bool:
	return absf(value - expected) < 1e-4 + 1e-4 * absf(expected)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
