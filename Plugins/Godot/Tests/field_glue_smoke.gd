extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# World Field glue (world-layers.md §8) in Godot, same expectations as Unreal's Libera.Runtime.FieldGlue:
# a Gust effect (origin) publishes a box of wind blowing +Y with engine physics; a Pebble effect (x = 4)
# collects the sphere a LiberaFieldSource registers at (5, 0, 0); a LiberaFieldReceiver queries the wind.
# Actor Field (#100, actor-field.md): the Hand has strength 0.5 and Channels; the Pebble effect's Spinner (CPU)
# and its GPU particle read the Around push at x = 6 and must agree (field-actor.txt); ignored effects,
# Skeleton3D bones and enabled.
# Fixtures: CommentImageSmokeTests --world-field-fixtures <dir>; copy gust.lfxp, pebble.lfxp,
# field-glue.txt and field-actor.txt next to this script. Requires LIBERAFX_GODOT_TEST_HOOKS.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var lines := FileAccess.get_file_as_string("res://field-glue.txt").strip_edges().split("\n")
	if not check(lines.size() == 2, "Two field glue fixtures"):
		return
	# field-actor.txt: "spinner <system>" and "gpu <GPU Particle node>" of the Pebble effect.
	var spinner_system := ""
	for line in FileAccess.get_file_as_string("res://field-actor.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2 and words[0] == "spinner":
			spinner_system = words[1]
	if not check(not spinner_system.is_empty(), "field-actor.txt names the Spinner"):
		return
	var players: Array = []
	var pebble_system := ""
	for i in 2:
		var parts := lines[i].strip_edges().split(" ", false)
		var bytes := FileAccess.get_file_as_bytes("res://" + parts[1])
		if not check(parts.size() == 3 and not bytes.is_empty(), "Fixture " + parts[0] + " exists"):
			return
		if i == 1:
			# Root GPU particles (the Pebble's) need a manually ended root, as on Unreal.
			bytes[28] = 0
		var holder := Node3D.new()
		# The fixtures place their systems through Owner Matrix -> Draw Matrix (#92).
		holder.position = Vector3(0 if i == 0 else 4, 0, 0)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		if not check(player._play_package(bytes) == 0, "Play " + parts[0] + ": " + player.get_gpu_error()):
			return
		players.append(player)
		pebble_system = parts[2]
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(2, 0, 10)
	camera.make_current()
	# The Hand: a Field Source sphere of radius 0.5 at (5, 0, 0), strength 0.5, Channels (0.1, 0.2, 0.3, 0.4).
	var hand: Node3D = ClassDB.instantiate("LiberaFieldSource")
	hand.tags = PackedStringArray(["Libera.Hand.Left"])
	hand.radius = 0.5
	hand.strength = 0.5
	hand.channels = Vector4(0.1, 0.2, 0.3, 0.4)
	hand.position = Vector3(5, 0, 0)
	root.add_child(hand)
	# The Receiver reads the wind at x = 2 (1 outside the box: half push).
	var receiver: Node3D = ClassDB.instantiate("LiberaFieldReceiver")
	receiver.tags = PackedStringArray(["Libera.Wind"])
	receiver.position = Vector3(2, 0, 0)
	root.add_child(receiver)
	for frame in 6:
		await process_frame
	for player in players:
		var stats: Dictionary = player.get_render_stats()
		if not check(stats.get("simulation_shared_frame_effects", 0) == 2, "Both effects share one native frame: " + str(stats)):
			return
	var wind: Dictionary = receiver.query_at(receiver.global_position)
	print("OBS: wind at the Receiver ", wind)
	var force: Vector3 = wind["force"]
	if not check(near(force.y, 1.5) and near(force.x, 0) and near(wind["influence"], 0.5) and wind["count"] == 1,
			"The Receiver reads the published wind"):
		return
	if not check(near((receiver.query_at(Vector3(0.5, 0, 0))["force"] as Vector3).y, 3), "Inside the box the wind is full"):
		return
	if not check(receiver.query_at(Vector3(10, 0, 0))["count"] == 0, "Far away there is no wind"):
		return
	if not check(receiver.get_last_physics_event_count() == 1, "One physics event"):
		return
	var center := particle(players[1].call("_test_read_cpu_particles", pebble_system), 1)
	var next := particle(players[1].call("_test_read_cpu_particles", pebble_system), 2)
	print("OBS: Pebble at the Hand ", center, ", next to it ", next)
	if not check(center.size() == 4 and near(center[1], -0.5) and near(center[2], 1), "Inside the Hand"):
		return
	# Push 2 x shape strength 0.5 x weight 0.5.
	if not check(next.size() == 4 and near(next[1], 0.5) and near(next[2], 0) and near(next[3], 0.5), "Next to the Hand"):
		return
	# #100: the Spinner at x = 6 reads Spin (radius 2, strength 2, Around): weight 0.75, push 0.75 around the Hand's
	# up axis, perpendicular to the way to the Hand; Channels x from the Hand. The GPU particle at the same place reads
	# it on the GPU: Color = (force, influence), Size = (Channels x, Channels w).
	var spin := particle(players[1].call("_test_read_cpu_particles", spinner_system), 2)
	print("OBS: Spinner next to the Hand ", spin)
	if not check(spin.size() == 4 and near(Vector3(spin[0], spin[1], spin[2]).length(), 0.75) and near(spin[0], 0) and near(spin[3], 0.1),
			"Around pushes along the Hand"):
		return
	var gpu: Dictionary = players[1].call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return
	var state: PackedFloat32Array = gpu["state"]
	var alive_bytes := state.to_byte_array()
	var found := false
	for index in int(gpu["capacity"]):
		if not GpuParticles.alive(alive_bytes, index):
			continue
		found = true
		var gpu_color := GpuParticles.color(alive_bytes, index)
		var gpu_size := GpuParticles.size(alive_bytes, index)
		print("OBS: GPU Spin ", [gpu_color.x, gpu_color.y, gpu_color.z, gpu_color.w], ", channels x ",
				gpu_size.x, " w ", gpu_size.y)
		if not check(near(gpu_color.x, spin[0]) and near(gpu_color.y, spin[1]) and near(gpu_color.z, spin[2])
				and near(gpu_color.w, 0.75) and near(gpu_size.x, 0.1) and near(gpu_size.y, 0.4),
				"GPU and CPU read the same Around push and Channels"):
			return
		break
	if not check(found, "A GPU particle is alive"):
		return
	# Ignored effects: the Pebble no longer sees the Hand.
	var ignored: Array[NodePath] = [hand.get_path_to(players[1])]
	hand.ignored_effects = ignored
	for frame in 3:
		await process_frame
	next = particle(players[1].call("_test_read_cpu_particles", pebble_system), 2)
	if not check(next.size() == 4 and near(next[3], 0), "An ignoring Hand is not seen: " + str(next)):
		return
	# Bones: the Hand moves away, but its bone Palm of a Skeleton3D stays at (5, 0, 0).
	hand.ignored_effects = [] as Array[NodePath]
	var skeleton := Skeleton3D.new()
	root.add_child(skeleton)
	skeleton.add_bone("Palm")
	skeleton.set_bone_pose_position(0, Vector3(5, 0, 0))
	hand.position = Vector3(20, 0, 0)
	hand.skeleton = hand.get_path_to(skeleton)
	hand.bones = PackedStringArray(["Palm"])
	for frame in 3:
		await process_frame
	next = particle(players[1].call("_test_read_cpu_particles", pebble_system), 2)
	if not check(next.size() == 4 and near(next[3], 0.5), "A bone places the shape: " + str(next)):
		return
	# enabled = false removes the shape.
	hand.enabled = false
	for frame in 3:
		await process_frame
	next = particle(players[1].call("_test_read_cpu_particles", pebble_system), 2)
	if not check(next.size() == 4 and near(next[3], 0), "A disabled Hand is not seen: " + str(next)):
		return
	hand.enabled = true
	hand.bones = PackedStringArray()
	hand.position = Vector3(5, 0, 0)
	for frame in 3:
		await process_frame
	next = particle(players[1].call("_test_read_cpu_particles", pebble_system), 2)
	if not check(next.size() == 4 and near(next[3], 0.5), "An enabled Hand is seen again: " + str(next)):
		return
	# A removed Field Source no longer pushes.
	hand.queue_free()
	for frame in 3:
		await process_frame
	next = particle(players[1].call("_test_read_cpu_particles", pebble_system), 2)
	if not check(next.size() == 4 and near(next[2], 0) and near(next[3], 0), "The removed Hand is gone: " + str(next)):
		return
	for player in players:
		player.stop()
	# #562: without effects the world still ages, so the Fields of the last frame are gone.
	for frame in 3:
		await process_frame
	wind = receiver.query_at(Vector3(0.5, 0, 0))
	if not check(wind["count"] == 0 and wind["force"] == Vector3.ZERO, "The wind of a stopped effect is gone: " + str(wind)):
		return
	print("PASS: Godot Field Source / Receiver, physics events and external shapes match Unreal")
	quit(0)


func particle(values: PackedFloat64Array, id: int) -> Array:
	for index in range(0, values.size(), 10):
		if int(values[index]) == id:
			return [values[index + 4], values[index + 5], values[index + 6], values[index + 7]]
	return []


func near(value: float, expected: float) -> bool:
	return absf(value - expected) < 1e-4


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
