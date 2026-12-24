extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #224 Spawn timing (docs/design/time-determinism.md, "Start step"), the same checks as Unreal's
# Libera.Runtime.SpawnTiming and Unity's LiberaSpawnTimingVerification. Fixtures: LiberaFx.Tests --spawn-timing-fixtures
# <dir>; copy spawn-timing.lfxp and spawn-timing.txt next to this script. One CPU and one GPU system burst 8 particles
# at (0, 1, 0) moving +X at 1 m/s. _play_package runs the start step: both systems hold 8 particles at x = 0 before any
# frame, and each manual step of 1/60 s moves them by 1/60 m, matching the CPU reference (liberafx_spawn_timing_tests).
# Needs LIBERAFX_GODOT_TEST_HOOKS and a real RenderingDevice (not headless).

const STEP := 1.0 / 60.0
const COUNT := 8
const FRAMES := 3


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	if not check(RenderingServer.get_rendering_device() != null, "GPU particles need a RenderingDevice"):
		return
	var ids := {}
	for line in FileAccess.get_file_as_string("res://spawn-timing.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2:
			ids[words[0]] = words[1]
	if not check(ids.has("cpu"), "spawn-timing.txt names the CPU system"):
		return
	var bytes := FileAccess.get_file_as_bytes("res://spawn-timing.lfxp")
	if not check(not bytes.is_empty(), "spawn-timing.lfxp exists"):
		return
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var holder := Node3D.new()
	root.add_child(holder)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 5)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play spawn-timing: " + player.get_gpu_error()):
		return
	player.set_process_internal(false)
	for frame in FRAMES + 1:
		if frame > 0 and not check(player._advance(STEP) == 0, "Frame %d: %s" % [frame, player.get_gpu_error()]):
			return
		if not check_frame(player, ids["cpu"], frame):
			return
	player.stop()
	print("PASS: Godot spawn timing matches the CPU reference (the start step births the burst)")
	quit(0)


func check_frame(player: Variant, cpu_id: String, frame: int) -> bool:
	var expected := frame / 60.0
	var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", cpu_id)
	var cpu_count := cpu.size() / 10
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return false
	var state: PackedFloat32Array = gpu["state"]
	var state_bytes := state.to_byte_array()
	var gpu_count := 0
	var worst := 0.0
	for index in int(gpu["capacity"]):
		if not GpuParticles.alive(state_bytes, index):
			continue
		gpu_count += 1
		worst = maxf(worst, GpuParticles.position(state_bytes, index).distance_to(Vector3(expected, 1, 0)))
	for index in cpu_count:
		worst = maxf(worst, Vector3(cpu[index * 10 + 1], cpu[index * 10 + 2], cpu[index * 10 + 3]).distance_to(Vector3(expected, 1, 0)))
	print("OBS: frame %d: CPU %d, GPU %d particles, worst distance from x = %f: %f" % [frame, cpu_count, gpu_count, expected, worst])
	if not check(cpu_count == COUNT and gpu_count == COUNT, "Frame %d holds %d CPU and %d GPU particles (CPU %d, GPU %d)" % [frame, COUNT, COUNT, cpu_count, gpu_count]):
		return false
	return check(worst < 1e-4, "Frame %d: every particle is at x = %f (worst %f)" % [frame, expected, worst])


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
