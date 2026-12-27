extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Indirect GPU spawn (#212, docs/design/gpu-event-spawn.md), as Unreal's Libera.Runtime.GpuEventSpawn and Unity's
# LiberaGpuEventSpawnVerification: gpu-fireworks.lfxp's 8 GPU "Rockets" (x = 0.5 i - 1.75) rise and die at
# 0.3 + 0.05 i s; GPU "Sparks" spawn 24 children per death on the GPU (Events so far x 24), each at its rocket's death.
# After 90 frames, as the CPU event spawn would: SpawnState holds 8 events taken and 192 births, none dropped; 192 sparks
# live, in 8 groups of 24 at one point each: rocket i's death, (0.5 i - 1.75, 2 (0.3 + 0.05 i), 0) within 0.05.
# gpu-fireworks-group.lfxp is the same with both systems in a Spawnable Group that starts once: the same numbers.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>; copy both next to this script.
# Needs a real RenderingDevice (not headless) and test hooks.

const ROCKETS := 8
const PER_EVENT := 24


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	for file: String in ["gpu-fireworks.lfxp", "gpu-fireworks-group.lfxp"]:
		print("OBS: ", file)
		if not await matches(file):
			return
	print("PASS: Godot GPU event spawn matches the CPU event spawn, also in a Spawnable Group")
	quit(0)


func matches(file: String) -> bool:
	var bytes := FileAccess.get_file_as_bytes("res://" + file)
	if not check(not bytes.is_empty(), "Fixture exists: " + file):
		return false
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var holder := Node3D.new()
	root.add_child(holder)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
		return false
	for frame in 90:
		await process_frame
		# #574: a pause of two frames after each step loses no birth: the events wait for the step that takes them.
		for still in 2:
			if not check(player._advance(0.0) == 0, "Pause: " + player.get_gpu_error()):
				return false
	var sparks: Dictionary = {}
	for index in 4:
		var state: Dictionary = player.call("_test_read_gpu_particles", index)
		if state.get("result", -1) != 0:
			break
		if state["capacity"] == 512:
			sparks = state
	if not check(not sparks.is_empty(), "Sparks are a GPU system (512 slots)"):
		return false
	var words: PackedByteArray = sparks["spawn_state"]
	if not check(words.size() == 64, "Sparks keep a SpawnState"):
		return false
	var births := words.decode_u32(12)
	var events := words.decode_u32(32)
	var dropped := words.decode_u32(20)
	print("OBS: SpawnState births ", births, ", events ", events, ", takes ", words.decode_u32(16), ", dropped ", dropped,
		", set ", words.decode_u32(24), ", K ", words.decode_u32(28))
	if not check(events == ROCKETS and births == ROCKETS * PER_EVENT and dropped == 0 and words.decode_u32(28) == PER_EVENT,
			"8 rocket deaths spawn 24 sparks each, none dropped"):
		return false
	var state: PackedFloat32Array = sparks["state"]
	var groups: Dictionary = {}
	var alive := 0
	var particles := state.to_byte_array()
	for slot in 512:
		if not GpuParticles.alive(particles, slot):
			continue
		alive += 1
		var at := GpuParticles.position(particles, slot)
		var rocket := roundi((at.x + 1.75) / 0.5)
		if not groups.has(rocket):
			groups[rocket] = []
		groups[rocket].append(at)
	print("OBS: alive sparks ", alive, ", groups ", groups.keys())
	if not check(alive == ROCKETS * PER_EVENT and groups.size() == ROCKETS, "192 sparks live, from every rocket"):
		return false
	var previous_y := -INF
	for rocket in range(ROCKETS):
		if not check(groups.has(rocket), "Rocket %d spawns" % rocket):
			return false
		var points: Array = groups[rocket]
		var first: Vector3 = points[0]
		print("OBS: rocket ", rocket, ": ", points.size(), " sparks at ", first)
		if not check(points.size() == PER_EVENT and points.all(func(at): return at.distance_to(first) < 1e-5), "24 sparks at rocket %d's death" % rocket):
			return false
		if not check(absf(first.x - (0.5 * rocket - 1.75)) < 1e-4 and first.y > previous_y and absf(first.y - 2.0 * (0.3 + 0.05 * rocket)) < 0.05,
				"Rocket %d's sparks start at its death, higher than the earlier rockets'" % rocket):
			return false
		previous_y = first.y
	player.stop()
	holder.queue_free()
	camera.queue_free()
	await process_frame
	return true


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		quit(1)
	return condition
