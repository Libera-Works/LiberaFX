extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #147 fixed step (docs/design/time-determinism.md, "Fixed step"), the same check as Unreal's Libera.Runtime.FixedStep and
# Unity's LiberaFixedStepVerification. Fixtures: LiberaFx.Tests --fixed-step-fixtures <dir>; copy fixed-step.lfxp and
# fixed-step.txt next to this script. The effect has a 60 Hz fixed step and a CPU and a GPU system with the same
# emission: 30 per second, a burst in step 31 and one in step 34 (the first and the second step of a 30 fps frame).
# Played for 1 s at 30, 60 and 144 fps (manual advances, whatever --fixed-fps says), the CPU particles and the whole GPU
# particle state are the same bit for bit: the GPU runs once per step with that step's inputs. Those runs turn the
# #250 render interpolation off (it changes only what is drawn); a fourth 144 fps run with it on simulates the same
# particles bit for bit and draws each GPU particle between its last two steps by get_render_blend().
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
	if not check_pause():
		return
	var runs := {}
	for fps in [30, 60, 144]:
		var run_result: Variant = play(bytes, ids["cpu"], fps, false)
		if run_result == null:
			return
		runs[fps] = run_result
	var blended: Variant = play(bytes, ids["cpu"], 144, true)
	if blended == null:
		return
	var reference: Dictionary = runs[60]
	if not check(reference["cpu"].size() == CPU_PARTICLES, "60 fps: %d CPU particles (%d)" % [CPU_PARTICLES, reference["cpu"].size()]):
		return
	# The same particles live on the GPU.
	var gpu_alive := 0
	for index in GpuParticles.count(reference["gpu"]):
		if GpuParticles.alive(reference["gpu"], index):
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
	if not check_blend(runs[144], blended):
		return
	print("PASS: Godot fixed step gives the same CPU and GPU particles at 30, 60 and 144 fps; interpolation draws between steps")
	quit(0)


# #574 pause-burst.lfxp: bursts of a pause are born together when time moves, on the GPU as on the CPU; the first step
# runs at time 0.
func check_pause() -> bool:
	var bytes := FileAccess.get_file_as_bytes("res://pause-burst.lfxp")
	var cpu_id := FileAccess.get_file_as_string("res://pause-burst.txt").get_slice("\n", 0).strip_edges().trim_prefix("cpu ")
	if not check(not bytes.is_empty() and not cpu_id.is_empty(), "pause-burst.lfxp exists"):
		return false
	bytes[28] = 0
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "play pause-burst: %s" % player.get_gpu_error()):
		return false
	player.set_process_internal(false)
	var played := []
	for frame: Array in [[0.0, false], [1.0 / 60, false], [0.0, true], [0.0, false], [0.0, true], [1.0 / 60, false], [1.0 / 60, false]]:
		if frame[1] and not check(player.send_signal("Go") == 0, "send Go"):
			return false
		if not check(player._advance(frame[0]) == 0, "pause-burst: %s" % player.get_gpu_error()):
			return false
		var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
		if not check(gpu.get("result", -1) == 0, "pause-burst: GPU particle readback: %s" % str(gpu.get("error", ""))):
			return false
		var state: PackedByteArray = gpu["state"].to_byte_array()
		var alive := 0
		for index in GpuParticles.count(state):
			if GpuParticles.alive(state, index):
				alive += 1
		var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", cpu_id)
		played.append("%d/%d" % [cpu.size() / 10, alive])
	player.stop()
	holder.queue_free()
	return check(" ".join(played) == "2/2 2/2 2/2 2/2 2/2 8/8 8/8",
			"CPU/GPU particles: start, step, burst, pause, burst, step, step: %s" % " ".join(played))


# 1 s of frames at fps, then a quarter step more (the frame deltas do not add up to exactly 1 s; the extra time, less
# than a step, makes every frame rate run the same 60 steps). Returns {cpu: id -> position bits, gpu: state bytes,
# blend, previous, previous_valid, drawn} (#250: the CPU particles are read with interpolation off).
func play(bytes: PackedByteArray, cpu_id: String, fps: int, interpolate: bool) -> Variant:
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player.set_render_interpolation(interpolate) == 0, "%d fps: render interpolation %s" % [fps, interpolate]):
		return null
	if not check(player._play_package(bytes) == 0, "%d fps: play fixed-step: %s" % [fps, player.get_gpu_error()]):
		return null
	player.set_process_internal(false)
	for frame in fps:
		if not check(player._advance(1.0 / fps) == 0, "%d fps frame %d: %s" % [fps, frame, player.get_gpu_error()]):
			return null
	if not check(player._advance(1.0 / 240.0) == 0, "%d fps last frame: %s" % [fps, player.get_gpu_error()]):
		return null
	var blend: float = player.get_render_blend()
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "%d fps: GPU particle readback: %s" % [fps, str(gpu.get("error", ""))]):
		return null
	if not check(player.set_render_interpolation(false) == 0, "%d fps: render interpolation off" % fps):
		return null
	var cpu_values: PackedFloat64Array = player.call("_test_read_cpu_particles", cpu_id)
	var cpu := {}
	for index in cpu_values.size() / 10:
		var position := PackedFloat64Array([cpu_values[index * 10 + 1], cpu_values[index * 10 + 2], cpu_values[index * 10 + 3]])
		cpu[cpu_values[index * 10]] = position.to_byte_array()
	var state: PackedFloat32Array = gpu["state"]
	player.stop()
	holder.queue_free()
	return {"cpu": cpu, "gpu": state.to_byte_array(), "blend": blend, "previous": gpu.get("previous", PackedByteArray()),
		"previous_valid": gpu.get("previous_valid", false), "drawn": gpu.get("drawn", PackedByteArray())}


# #250: the interpolating run simulates the same particles as the plain 144 fps run, and draws each slot that holds the
# same particle as before the last step (alive both times, same seed, not younger) mixed by the blend: position and age
# (floats 0-3), colour (8-11), size and rotation (12-14); every other word, and every other slot, is the last step's.
func check_blend(plain: Dictionary, blended: Dictionary) -> bool:
	if not check(blended["cpu"] == plain["cpu"], "interpolating 144 fps: the same CPU particles"):
		return false
	if not check(blended["gpu"] == plain["gpu"], "interpolating 144 fps: the same GPU particle state bit for bit"):
		return false
	if not check(is_equal_approx(plain["blend"], 1.0), "144 fps without interpolation draws the last step (%f)" % plain["blend"]):
		return false
	var blend: float = blended["blend"]
	if not check(blend > 0.0 and blend < 1.0, "interpolating 144 fps draws between steps (%f)" % blend):
		return false
	var particles: PackedByteArray = blended["gpu"]
	var previous: PackedByteArray = blended["previous"]
	var drawn: PackedByteArray = blended["drawn"]
	if not check(blended["previous_valid"] and previous.size() == particles.size() and drawn.size() == particles.size(),
			"interpolating 144 fps has the previous step and the drawn particles"):
		return false
	var mixed_slots := 0
	for slot in GpuParticles.count(particles):
		var same: bool = GpuParticles.alive(particles, slot) and GpuParticles.alive(previous, slot) and \
			GpuParticles.seed(particles, slot) == GpuParticles.seed(previous, slot) and \
			GpuParticles.age(previous, slot) <= GpuParticles.age(particles, slot)
		if same:
			mixed_slots += 1
		# Position, age, colour, size and rotation mix; the rest is the last step's.
		for attribute in GpuParticles.OFFSETS:
			var lanes: int = {"Position": 3, "Velocity": 3, "Color": 4, "Size": 2}.get(attribute, 1)
			for lane in lanes:
				var at: int = slot * GpuParticles.STRIDE + GpuParticles.OFFSETS[attribute] + lane * 4
				if same and attribute in ["Position", "Age", "Color", "Size", "Rotation"]:
					var p := previous.decode_float(at)
					var want := p + (particles.decode_float(at) - p) * blend
					if not check(absf(drawn.decode_float(at) - want) <= 1e-5 * maxf(1.0, absf(want)),
							"slot %d %s is drawn mixed (%f, want %f)" % [slot, attribute, drawn.decode_float(at), want]):
						return false
				elif not check(drawn.decode_u32(at) == particles.decode_u32(at), "slot %d %s is drawn as the last step" % [slot, attribute]):
					return false
	print("OBS: interpolating 144 fps: blend %f, %d slots mixed" % [blend, mixed_slots])
	return check(mixed_slots > 10, "interpolating 144 fps mixes the live particles (%d)" % mixed_slots)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
