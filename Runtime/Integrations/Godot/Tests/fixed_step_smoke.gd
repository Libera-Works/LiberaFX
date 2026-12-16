extends SceneTree

# #147 fixed step (docs/design/time-determinism.md, "Fixed step"), the same check as Unreal's Libera.Runtime.FixedStep and
# Unity's LiberaFixedStepVerification. Fixtures: LiberaFx.Tests --fixed-step-fixtures <dir>; copy fixed-step.lfxp and
# fixed-step.txt next to this script. The effect has a 60 Hz fixed step and a CPU and a GPU system with the same
# emission: 30 per second, a burst in step 31 and one in step 34 (the first and the second step of a 30 fps frame).
# Played for 1 s at 30, 60 and 144 fps (manual advances, whatever --fixed-fps says), the CPU particles and the whole GPU
# particle state are the same bit for bit: the GPU runs once per step with that step's inputs.
# Needs LIBERAFX_GODOT_TEST_HOOKS and a real RenderingDevice (not headless).

const CPU_PARTICLES := 38 # 30 per second for 1 s, plus bursts of 5 and 3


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
	for line in FileAccess.get_file_as_string("res://fixed-step.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2:
			ids[words[0]] = words[1]
	if not check(ids.has("cpu"), "fixed-step.txt names the CPU system"):
		return
	var bytes := FileAccess.get_file_as_bytes("res://fixed-step.lfxp")
	if not check(not bytes.is_empty(), "fixed-step.lfxp exists"):
		return
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 5)
	camera.make_current()
	var runs := {}
	for fps in [30, 60, 144]:
		var run_result: Variant = play(bytes, ids["cpu"], fps)
		if run_result == null:
			return
		runs[fps] = run_result
	var reference: Dictionary = runs[60]
	if not check(reference["cpu"].size() == CPU_PARTICLES, "60 fps: %d CPU particles (%d)" % [CPU_PARTICLES, reference["cpu"].size()]):
		return
	# The same particles live on the GPU (80-byte particles, alive flag at byte 68, as in spawn_timing_smoke).
	var gpu_alive := 0
	for index in reference["gpu"].size() / 80:
		if reference["gpu"].decode_u32(index * 80 + 68) != 0:
			gpu_alive += 1
	if not check(gpu_alive == CPU_PARTICLES, "60 fps: %d GPU particles (%d)" % [CPU_PARTICLES, gpu_alive]):
		return
	for fps in [30, 144]:
		var other: Dictionary = runs[fps]
		print("OBS: %d fps: %d CPU particles, %d GPU bytes" % [fps, other["cpu"].size(), other["gpu"].size()])
		if not check(other["cpu"] == reference["cpu"], "%d fps: the CPU particles match 60 fps bit for bit" % fps):
			return
		if not check(other["gpu"] == reference["gpu"], "%d fps: the GPU particle state matches 60 fps bit for bit" % fps):
			return
	print("PASS: Godot fixed step gives the same CPU and GPU particles at 30, 60 and 144 fps")
	quit(0)


# 1 s of frames at fps, then a quarter step more (the frame deltas do not add up to exactly 1 s; the extra time, less
# than a step, makes every frame rate run the same 60 steps). Returns {cpu: id -> position bits, gpu: state bytes}.
func play(bytes: PackedByteArray, cpu_id: String, fps: int) -> Variant:
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	holder.add_child(player)
	if not check(player.play_package(bytes) == 0, "%d fps: play fixed-step: %s" % [fps, player.get_gpu_error()]):
		return null
	player.set_process(false)
	for frame in fps:
		if not check(player.advance(1.0 / fps) == 0, "%d fps frame %d: %s" % [fps, frame, player.get_gpu_error()]):
			return null
	if not check(player.advance(1.0 / 240.0) == 0, "%d fps last frame: %s" % [fps, player.get_gpu_error()]):
		return null
	var cpu_values: PackedFloat64Array = player.call("_test_read_cpu_particles", cpu_id)
	var cpu := {}
	for index in cpu_values.size() / 10:
		var position := PackedFloat64Array([cpu_values[index * 10 + 1], cpu_values[index * 10 + 2], cpu_values[index * 10 + 3]])
		cpu[cpu_values[index * 10]] = position.to_byte_array()
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "%d fps: GPU particle readback: %s" % [fps, str(gpu.get("error", ""))]):
		return null
	var state: PackedFloat32Array = gpu["state"]
	player.stop()
	holder.queue_free()
	return {"cpu": cpu, "gpu": state.to_byte_array()}


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
