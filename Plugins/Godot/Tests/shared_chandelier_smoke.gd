extends SceneTree

# #201 stage C: Shared Point Sets in Godot, same expectations as the .NET --shared-chandelier scenario, Unreal's
# Libera.Runtime.SharedChandelier and Unity's LiberaSharedChandelierVerification. Three chandeliers carry a
# LiberaPointSource under one shared name (A: child nodes, B: local points, C: set_world_points); ONE effect spawns a
# flame on every candle. B leaves the tree: its candles read Alive 0 (flames of size 0) during the grace, then they are
# gone. Before anything publishes, the effect's read is a dangling read (#203 stage C).
# #217: dependency-check.godot.lfxp's table has a resource that exists, one that does not and one named only by its
# display name: check_package_dependencies reports exactly the last two, without loading anything.
# #367: shared-directions.lfxp on a turned and scaled player reads places, velocities, aims, rotations and radii sent in
# Godot's axes; every particle is where the fixture says.
# Fixtures: LiberaFx.Tests --shared-chandelier-fixtures <dir>; copy shared-chandelier.lfxp, shared-chandelier.txt,
# shared-directions.lfxp, shared-directions.txt and dependency-check.godot.lfxp next to this script. Requires LIBERAFX_GODOT_TEST_HOOKS.

var system := ""
var shared_name := ""
var removed := ""
var rise := 0.0
var life := 0.0
var size := 0.0
var tolerance := 0.0
var chandeliers := {} # name -> {position, candles}
var order: Array[String] = []


func _initialize() -> void:
	run.call_deferred()


# Libera (x right, y up, z forward) metres -> Godot (z backward).
func to_godot(v: Vector3) -> Vector3:
	return Vector3(v.x, v.y, -v.z)


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	for line in FileAccess.get_file_as_string("res://shared-chandelier.txt").strip_edges().split("\n"):
		var w := line.strip_edges().split(" ", false)
		match w[0]:
			"system": system = w[1]
			"name": shared_name = w[1]
			"remove": removed = w[1]
			"rise": rise = float(w[1])
			"life": life = float(w[1])
			"size": size = float(w[1])
			"tolerance": tolerance = float(w[1])
			"chandelier":
				chandeliers[w[1]] = {"position": Vector3(float(w[2]), float(w[3]), float(w[4])), "candles": []}
				order.append(w[1])
			"candle": chandeliers[w[1]]["candles"].append(Vector3(float(w[2]), float(w[3]), float(w[4])))
	if not check(system != "" and shared_name != "" and chandeliers.size() == 3, "shared-chandelier.txt is complete"):
		return
	var bytes := FileAccess.get_file_as_bytes("res://shared-chandelier.lfxp")
	if not check(not bytes.is_empty(), "shared-chandelier.lfxp exists"):
		return
	if not check_dependencies():
		return
	# Frames near 60 a second: the removal grace counts frames, the checks wait for flames to age by time.
	Engine.max_fps = 60
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 2, 10)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play shared-chandelier"):
		return
	# A probe source (no name) to ask the shared world about dangling reads before anything publishes.
	var probe: Variant = ClassDB.instantiate("LiberaPointSource")
	root.add_child(probe)
	await wait(3, 0.0)
	var dangling: PackedStringArray = probe.get_unpublished_shared_point_names()
	if not check(dangling.size() == 1 and dangling[0] == shared_name, "An unpublished shared name the effect reads dangles: " + str(dangling)):
		return
	if not check_missing_point():
		return
	var nodes := {}
	for chandelier_name in order:
		var chandelier: Dictionary = chandeliers[chandelier_name]
		var source: Variant = ClassDB.instantiate("LiberaPointSource")
		source.shared_name = shared_name
		root.add_child(source)
		source.global_position = to_godot(chandelier["position"])
		if chandelier_name == "A":
			source.include_children = true
			for candle in chandelier["candles"]:
				var child := Node3D.new()
				source.add_child(child)
				child.global_position = to_godot(candle)
		elif chandelier_name == "B":
			var local := PackedVector3Array()
			for candle in chandelier["candles"]:
				local.append(to_godot(candle) - to_godot(chandelier["position"]))
			source.local_points = local
		else:
			var world := PackedVector3Array()
			for candle in chandelier["candles"]:
				world.append(to_godot(candle))
			source.set_world_points(world)
		nodes[chandelier_name] = source
	if not spawn_arrows():
		return
	await wait(60, 0.6)
	if not check(probe.get_unpublished_shared_point_names().is_empty(), "A published name no longer dangles"):
		return
	var flames := read_flames(player)
	var candles := []
	for chandelier_name in order:
		candles.append_array(chandeliers[chandelier_name]["candles"])
	print("OBS: ", flames.size(), " flames over ", candles.size(), " candles")
	if not check(flames.size() > 0, "The effect spawns flames"):
		return
	for flame in flames:
		if not check(candles.any(func(c): return on_candle(flame, c)), "Flame at " + str(flame[0]) + " sits on no candle"):
			return
		if not check(absf(flame[1] - size) < 1e-5, "Published candles burn at full size (Alive 1)"):
			return
	for candle in candles:
		if not check(flames.any(func(f): return on_candle(f, candle)), "Candle " + str(candle) + " has a flame"):
			return
	var stats: Dictionary = probe.get_shared_point_stats(shared_name)
	if not check(stats.get("publishers", 0) == 3 and stats.get("points", 0) == candles.size() and stats.get("readers", 0) == 1,
			"Three publishers, six candles, one reader: " + str(stats)):
		return
	if not check_arrows():
		return
	# B leaves the tree: its LiberaPointSource leaves the name.
	nodes[removed].queue_free()
	await wait(40, 0.6)
	var gone: Array = chandeliers[removed]["candles"]
	flames = read_flames(player)
	var on_removed := 0
	for flame in flames:
		var at_removed: bool = gone.any(func(c): return on_candle(flame, c))
		if at_removed:
			on_removed += 1
		if not check(flame[1] < 1e-6 if at_removed else absf(flame[1] - size) < 1e-5,
				"Flame at " + str(flame[0]) + " has size " + str(flame[1]) + " after the removal"):
			return
	print("OBS: ", on_removed, " flames on the removed candles during the grace")
	if not check(on_removed > 0, "The removed candles read Alive 0 (size 0) during the grace"):
		return
	await wait(150, 0.0)
	flames = read_flames(player)
	if not check(not flames.any(func(f): return gone.any(func(c): return on_candle(f, c))), "After the grace the removed candles are gone"):
		return
	stats = probe.get_shared_point_stats(shared_name)
	if not check(stats.get("publishers", 0) == 2, "Two publishers remain: " + str(stats)):
		return
	print("Shared chandelier: one effect lights every chandelier's candles")
	quit(0)


# #374: of three nodes the second does not exist: the third stays point 2.
func check_missing_point() -> bool:
	var hands: Variant = ClassDB.instantiate("LiberaPointSource")
	hands.shared_name = "Hero/Hands"
	root.add_child(hands)
	for entry in [["Left", -0.3], ["Right", 0.3]]:
		var node := Node3D.new()
		node.name = entry[0]
		hands.add_child(node)
		node.position = Vector3(entry[1], 0, 0)
	var paths: Array[NodePath] = [^"Left", ^"NoSuchNode", ^"Right"]
	hands.points = paths
	var ok := check(hands.publish(), "A source with a missing node publishes")
	var places: PackedVector3Array = hands.get_published_points()
	ok = ok and check(places.size() == 3 and places[0].is_equal_approx(Vector3(-0.3, 0, 0)) and places[2].is_equal_approx(Vector3(0.3, 0, 0)),
			"The node after the missing one keeps its number: " + str(places))
	var stats: Dictionary = hands.get_shared_point_stats("Hero/Hands")
	ok = ok and check(stats.get("publishers", 0) == 1 and stats.get("points", 0) == 2, "Only the nodes that are there count as points: " + str(stats))
	hands.set_point_attribute("Alive", [1.0])
	ok = ok and check(not hands.publish(), "Alive stays reserved")
	hands.free()
	return ok


var arrow_player: Variant
var arrow_system := ""
var arrow_owner := Vector3.ZERO # Libera metres
var arrow_radius := 0.0
var arrow_tolerance := 0.0
var arrow_targets := []


# #367: the values as a Godot game has them (Godot's axes, metres).
func spawn_arrows() -> bool:
	var arrow_name := ""
	var scale := Vector3.ONE
	var forward := Vector3.FORWARD
	var up := Vector3.UP
	var places := PackedVector3Array()
	var speeds := []
	var aims := []
	for line in FileAccess.get_file_as_string("res://shared-directions.txt").strip_edges().split("\n"):
		var w := line.strip_edges().split(" ", false)
		var v := []
		if w.size() >= 4:
			for i in range(1, w.size() - 2, 3):
				v.append(Vector3(float(w[i]), float(w[i + 1]), float(w[i + 2])))
		match w[0]:
			"system": arrow_system = w[1]
			"name": arrow_name = w[1]
			"radius": arrow_radius = float(w[1])
			"tolerance": arrow_tolerance = float(w[1])
			"owner": arrow_owner = v[0]
			"ownerscale": scale = v[0]
			"forward": forward = to_godot(v[0])
			"up": up = to_godot(v[0])
			"arrow":
				places.append(to_godot(v[0]))
				speeds.append(to_godot(v[1]))
				aims.append(to_godot(v[2]))
				arrow_targets.append(v[3])
	if not check(arrow_system != "" and arrow_name != "" and arrow_targets.size() == 6, "shared-directions.txt is complete"):
		return false
	var look := Basis.looking_at(forward, up)
	var turns := []
	var radii := []
	for place in places:
		turns.append(look.get_rotation_quaternion())
		radii.append(arrow_radius)
	var source: Variant = ClassDB.instantiate("LiberaPointSource")
	source.shared_name = arrow_name
	root.add_child(source)
	source.set_world_points(places)
	source.set_point_attribute("Velocity", speeds)
	source.set_point_attribute("Normal", aims)
	source.set_point_attribute("Rotation", turns)
	source.set_point_attribute("Radius", radii)
	arrow_player = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(arrow_player)
	arrow_player.global_transform = Transform3D(look * Basis.from_scale(scale), to_godot(arrow_owner))
	return check(arrow_player.play_package(FileAccess.get_file_as_bytes("res://shared-directions.lfxp")) == 0, "Play shared-directions")


func check_arrows() -> bool:
	var values: PackedFloat64Array = arrow_player.call("_test_read_cpu_particles", arrow_system)
	var found := {}
	for i in range(0, values.size() - 9, 10):
		var at := arrow_owner + Vector3(values[i + 1], values[i + 2], values[i + 3])
		var target := -1
		for t in arrow_targets.size():
			if at.distance_to(arrow_targets[t]) < 2.0 * arrow_tolerance:
				target = t
		if not check(target >= 0, "The arrow particle at " + str(at) + " is where no arrow points"):
			return false
		if not check(absf(values[i + 8] - arrow_radius) < 1e-5, "The radius arrives in metres"):
			return false
		found[target] = true
	print("OBS: ", values.size() / 10, " arrow particles on ", found.size(), " targets")
	return check(found.size() == arrow_targets.size(), "Every arrow has a particle")


# At least `frames` frames and `seconds` seconds of 1/60 s frames (the runner's --fixed-fps 60).
func wait(frames: int, seconds: float) -> void:
	for i in maxi(frames, ceili(seconds * 60.0)):
		await process_frame


# [[position, size], ...] in Libera metres from _test_read_cpu_particles (id, position, color, size per particle).
func read_flames(player: Variant) -> Array:
	var values: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
	var out := []
	for i in range(0, values.size() - 9, 10):
		out.append([Vector3(values[i + 1], values[i + 2], values[i + 3]), values[i + 8]])
	return out


func on_candle(flame: Array, candle: Vector3) -> bool:
	var p: Vector3 = flame[0]
	return absf(p.x - candle.x) < tolerance and absf(p.z - candle.z) < tolerance and \
		p.y > candle.y - tolerance and p.y < candle.y + rise * life + 0.05


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition


# #217: the hard dependencies of the dependency-check package's table.
func check_dependencies() -> bool:
	var package := FileAccess.get_file_as_bytes("res://dependency-check.godot.lfxp")
	if not check(not package.is_empty(), "dependency-check.godot.lfxp exists"):
		return false
	var problems: PackedStringArray = ClassDB.class_call_static("LiberaFxEffect", "check_package_dependencies", package)
	var text := "\n".join(problems)
	return check(problems.size() == 2 and text.contains("res://liberafx_missing/gone.tres") and text.contains("Lantern Glass") and
			not text.contains("res://liberafx.gdextension") and not text.contains("builtin:") and not text.contains("Candle Flame"),
			"The table's missing resource and display-name-only resource are reported, nothing else (%s)" % [text])
