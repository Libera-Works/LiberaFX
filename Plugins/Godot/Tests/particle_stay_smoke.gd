extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #465 particles that stay until the effect ends, same expectations as Unreal's Libera.Runtime.ParticleStay and Unity's
# LiberaParticleStayVerification: two CPU and two GPU systems whose particles stay (the Age stops at 0.6 and at 1 of the
# Lifetime) play beside a CPU and a GPU system whose particles disappear. Finish plays the rest of the life.
# Particle n lives 0.05 + 0.05 n s; its Color is (Age, Age / Lifetime, Lifetime). GPU slot n - 1 is CPU particle n.
# Fixtures: LiberaFx.Tests --particle-stay-fixtures <dir>; particle-stay.lfxp and .txt next to this script.
# Requires LIBERAFX_GODOT_TEST_HOOKS.
const STEP := 1.0 / 60.0
const COUNT := 8
const CAPACITY := {"part": 8, "full": 16, "short": 32}
const STOPS := {"part": 0.6, "full": 1.0}

var ids := {}


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	for line in FileAccess.get_file_as_string("res://particle-stay.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2:
			ids[words[0]] = words[1]
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 8)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://particle-stay.lfxp")) == 0, "Play: " + player.get_gpu_error()):
		return
	for frame in 40:
		if not check(player._advance(STEP) == 0, "Advance: " + player.get_gpu_error()):
			return
	for role in ["part", "full"]:
		var ages := compare(player, role)
		if not check(ages.size() == COUNT, "%s: all %d stay on the CPU and the GPU, %d do" % [role, COUNT, ages.size()]):
			return
		for id in ages:
			if not check(absf(ages[id] - STOPS[role] * life(id)) < 1e-4, "%s: the Age of particle %d stops at %f" % [role, id, ages[id]]):
				return
	if not check(compare(player, "short").is_empty(), "Without the setting they disappear in the same effect"):
		return
	if not check(player.finish() == 0, "Finish"):
		return
	for frame in 5:
		player._advance(STEP)
	var rest := compare(player, "part")
	if not check(rest.size() == 5 and player.is_playing(), "After Finish the rest of the life plays: %d live" % rest.size()):
		return
	for id in rest:
		if not check(absf(rest[id] - 0.6 * life(id) - 5 * STEP) < 1e-4, "The Age of particle %d goes on to %f" % [id, rest[id]]):
			return
	if not check(compare(player, "full").is_empty(), "With the stop at 1 nothing is left to play"):
		return
	var frames := 5
	while player.is_playing() and frames < 60:
		player._advance(STEP)
		frames += 1
	if not check(frames >= 26 and frames <= 32, "Finish waits for the longest life a GPU particle can have, 0.45 s: %d frames" % frames):
		return
	print("PASS: Godot particles stay until the effect ends, on the CPU and the GPU")
	quit(0)


func life(id: int) -> float:
	return 0.05 + 0.05 * id


# id -> Age of the living particles of a CPU system, when its GPU twin has the same ones with the same values.
func compare(player: Variant, role: String) -> Dictionary:
	var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", ids["cpu-" + role])
	var state := PackedByteArray()
	for emitter in 3:
		var gpu: Dictionary = player.call("_test_read_gpu_particles", emitter)
		if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
			return {}
		var bytes: PackedByteArray = (gpu["state"] as PackedFloat32Array).to_byte_array()
		if GpuParticles.count(bytes) == CAPACITY[role]:
			state = bytes
	if not check(not state.is_empty(), role + ": the GPU system is there"):
		return {}
	var ages := {}
	for index in cpu.size() / 10:
		ages[int(cpu[index * 10])] = cpu[index * 10 + 4]
	for slot in CAPACITY[role]:
		if not check(GpuParticles.alive(state, slot) == ages.has(slot + 1), "%s: particle %d lives on both or on none" % [role, slot + 1]):
			return {}
		if ages.has(slot + 1):
			var color := GpuParticles.color(state, slot)
			if not check(absf(color.x - ages[slot + 1]) < 1e-4 and absf(GpuParticles.age(state, slot) - ages[slot + 1]) < 1e-4 and color.y < 1.0,
					"%s: the GPU has the Age of particle %d: %s, %f" % [role, slot + 1, color, ages[slot + 1]]):
				return {}
	return ages


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
