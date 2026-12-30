extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #602 plays the scenes of the tests that are written once for every engine (docs/design/engine-tests.md) and writes down what it
# read. It judges nothing: Tools/Engine-Tests.py does. Arguments: <fixtures> <output>; the runner writes
# the scenes into <output>/scenes.json, the records go to <output>/godot.<renderer>/<scene>.json. Needs LIBERAFX_GODOT_TEST_HOOKS.
# 1/60 as a float, which is what the other engines give. Core counts it as one tick more than the double (#623), so something that is
# over exactly at the end of a step would otherwise be over one step apart.
const STEP := 0.01666666753590107

var player: Variant
var holder: Node3D
var ids := {}
var heard: Array[String] = []


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION) and GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
		push_error("The extension does not load")
		quit(1)
		return
	var arguments := OS.get_cmdline_user_args()
	var fixtures := arguments[0]
	var output := arguments[1].path_join("godot." + RenderingServer.get_current_rendering_method())
	DirAccess.make_dir_recursive_absolute(output)
	var scenes: Array = JSON.parse_string(FileAccess.get_file_as_string(arguments[1].path_join("scenes.json")))["scenes"]
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 20)
	camera.make_current()
	for scene in scenes:
		var record := {"error": "", "reads": {}, "frames": {}}
		record["error"] = await play(scene, fixtures, record)
		if holder:
			holder.queue_free()
			holder = null
		var file := FileAccess.open(output.path_join(scene["name"] + ".json"), FileAccess.WRITE)
		file.store_string(JSON.stringify(record, "", true, true))
		file.close()
	print("PASS: ", scenes.size(), " scenes played")
	quit(0)


# What went wrong, or nothing.
func play(scene: Dictionary, fixtures: String, record: Dictionary) -> String:
	ids.clear()
	heard = []
	var names := fixtures.path_join(scene["names"])
	if FileAccess.file_exists(names) == false and not scene["cpu"].is_empty():
		return "no names " + names
	for line in (FileAccess.get_file_as_string(names) if FileAccess.file_exists(names) else "").split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2:
			ids[words[0]] = words[1]
		elif words.size() == 1:
			ids["node"] = words[0]
	var bytes := FileAccess.get_file_as_bytes(fixtures.path_join(scene["effect"]))
	if bytes.is_empty():
		return "no effect " + scene["effect"]
	if scene["manualRoot"]:
		bytes[28] = 0
	holder = Node3D.new()
	var at := Transform3D(Basis(), vector(scene["position"]))
	holder.transform = at
	root.add_child(holder)
	player = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	player.signal_received.connect(func(event: RefCounted) -> void:
		if event.instance_id == "0":
			heard.append(event.name))
	if player._play_package(bytes) != 0:
		return "Play: " + player.get_gpu_error()
	player.set_process_internal(false)
	for step in scene["steps"]:
		match step["what"]:
			"step":
				var moves: bool = step.has("move")
				for frame in int(step["frames"]):
					if moves:
						at = at * Transform3D(Basis(vector(step["about"]).normalized(), -deg_to_rad(step["turn"])), vector(step["move"]))
						holder.transform = at
					if player._advance(STEP) != 0 and player.is_playing():
						return "Advance: " + player.get_gpu_error()
			"finish":
				if player.finish(step["seconds"]) != 0:
					return "Finish: " + player.get_gpu_error()
			"stop":
				player.stop()
			"signal":
				if player.send_signal(step["name"]) != 0:
					return "Signal %s: %s" % [step["name"], player.get_gpu_error()]
			"untilFinished":
				var frames := 0
				while player.is_playing() and frames < int(step["frames"]):
					player._advance(STEP)
					frames += 1
				record["frames"][step["name"]] = frames
			"read":
				var found := {"playing": player.is_playing(), "heard": heard.duplicate(), "births": {}, "cpu": {}, "gpu": {}}
				var wrong := read(scene, step["onlyIds"], found)
				if wrong:
					return wrong
				record["reads"][step["name"]] = found
			_:
				return "This player does not know the step " + step["what"]
	return ""


func read(scene: Dictionary, only_ids: bool, found: Dictionary) -> String:
	if not player.is_playing():
		for role in scene["cpu"]:
			found["cpu"][role] = []
		for wanted in scene["gpu"]:
			found["gpu"][wanted["role"]] = []
		return ""
	for role in scene["cpu"]:
		var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", ids[role])
		var rows := []
		for index in cpu.size() / 10:
			rows.append([cpu[index * 10]] if only_ids else Array(cpu.slice(index * 10, index * 10 + 10)))
		found["cpu"][role] = rows
	var taken := {}
	for wanted in scene["gpu"]:
		for emitter in 16:   # also the systems that nobody asked for
			var gpu: Dictionary = player.call("_test_read_gpu_particles", emitter)
			if gpu.get("result", -1) != 0:
				break
			var state: PackedByteArray = (gpu["state"] as PackedFloat32Array).to_byte_array()
			if taken.has(emitter) or wanted["capacity"] != 0 and GpuParticles.count(state) != int(wanted["capacity"]):
				continue
			taken[emitter] = true
			var words: PackedByteArray = gpu.get("spawn_state", PackedByteArray())
			if words.size() == 64:
				found["births"][wanted["role"]] = [words.decode_u32(12), words.decode_u32(32), words.decode_u32(20)]
			var rows := []
			for slot in GpuParticles.count(state):
				if not GpuParticles.alive(state, slot):
					continue
				var p := GpuParticles.position(state, slot)
				var c := GpuParticles.color(state, slot)
				var s := GpuParticles.size(state, slot)
				var v := GpuParticles.velocity(state, slot)
				rows.append([slot + 1] if only_ids else [slot + 1, p.x, p.y, p.z, c.x, c.y, c.z, c.w, s.x, s.y, v.x, v.y, v.z])
			found["gpu"][wanted["role"]] = rows
			break
		if not found["gpu"].has(wanted["role"]):
			return "no GPU system of %d particles" % wanted["capacity"]
	return ""


# From the axes of the effect: Godot's Z points the other way, and so a turn goes the other way too.
func vector(numbers: Array) -> Vector3:
	return Vector3(numbers[0], numbers[1], -numbers[2])
