extends SceneTree

# World Field glue (world-layers.md §8) in Godot, same expectations as Unreal's Libera.Runtime.FieldGlue:
# a Gust effect (origin) publishes a box of wind blowing +Y with engine physics; a Pebble effect (x = 4)
# collects the sphere a LiberaFieldSource registers at (5, 0, 0); a LiberaFieldReceiver queries the wind.
# Fixtures: CommentImageSmokeTests --world-field-fixtures <dir>; copy gust.lfxp, pebble.lfxp and
# field-glue.txt next to this script. Requires LIBERAFX_GODOT_TEST_HOOKS.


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
	var players: Array = []
	var pebble_system := ""
	for i in 2:
		var parts := lines[i].strip_edges().split(" ", false)
		var bytes := FileAccess.get_file_as_bytes("res://" + parts[1])
		if not check(parts.size() == 3 and not bytes.is_empty(), "Fixture " + parts[0] + " exists"):
			return
		var holder := Node3D.new()
		# The fixtures place their systems through Owner Matrix -> Draw Matrix (#92).
		holder.position = Vector3(0 if i == 0 else 4, 0, 0)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
		holder.add_child(player)
		if not check(player.play_package(bytes) == 0, "Play " + parts[0]):
			return
		players.append(player)
		pebble_system = parts[2]
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(2, 0, 10)
	camera.make_current()
	# The Hand: a Field Source sphere of radius 0.5 at (5, 0, 0).
	var hand: Node3D = ClassDB.instantiate("LiberaFieldSource")
	hand.tags = PackedStringArray(["Libera.Hand.Left"])
	hand.radius = 0.5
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
	if not check(next.size() == 4 and near(next[1], 0.5) and near(next[2], 0) and near(next[3], 1), "Next to the Hand"):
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
