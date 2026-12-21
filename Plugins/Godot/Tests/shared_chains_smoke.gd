extends SceneTree

# #193 One effect hangs the chain of every lamp in the scene, same expectations as Unreal's Libera.Runtime.SharedChains and
# Unity's LiberaSharedChainsVerification. Three nodes publish their chain (LiberaPointSource, attribute InvMass) under one
# shared name; particles show where the effect's Constrain Points put the points. A lamp moves: its hook follows. A lamp
# leaves the tree: its points read Alive 0 (size 0) during the grace, then they are gone; the other chains hang on.
# Fixtures: LiberaFx.Tests --shared-chains-fixtures <dir>; copy shared-chains.lfxp and shared-chains.txt next to this
# script. Requires LIBERAFX_GODOT_TEST_HOOKS.

var system := ""
var shared_name := ""
var moved := ""
var removed := ""
var move := Vector3.ZERO
var points := 0
var spacing := 0.0
var size := 0.0
var tolerance := 0.0
var lamps := {} # name -> {hook, node, lowest}
# The lamps with a particle at their hook, with particles of full size, and with particles of size 0.
var hooks := {}
var present := {}
var gone := {}
var played := 0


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
	for line in FileAccess.get_file_as_string("res://shared-chains.txt").strip_edges().split("\n"):
		var w := line.strip_edges().split(" ", false)
		match w[0]:
			"system": system = w[1]
			"name": shared_name = w[1]
			"points": points = int(w[1])
			"spacing": spacing = float(w[1])
			"size": size = float(w[1])
			"tolerance": tolerance = float(w[1])
			"remove": removed = w[1]
			"move":
				moved = w[1]
				move = Vector3(float(w[2]), float(w[3]), float(w[4]))
			"lamp": lamps[w[1]] = {"hook": Vector3(float(w[2]), float(w[3]), float(w[4])), "node": null, "lowest": 0.0}
	if not check(system != "" and shared_name != "" and lamps.size() == 3 and lamps.has(moved) and lamps.has(removed) and points > 1,
			"shared-chains.txt is complete"):
		return
	var bytes := FileAccess.get_file_as_bytes("res://shared-chains.lfxp")
	if not check(not bytes.is_empty(), "shared-chains.lfxp exists"):
		return
	Engine.max_fps = 60
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 2, 10)
	camera.make_current()
	for lamp_name in lamps:
		var source: Variant = ClassDB.instantiate("LiberaPointSource")
		var local := PackedVector3Array()
		var mass := []
		for point in points:
			local.append(to_godot(Vector3(point * spacing, 0, 0)))
			mass.append(Vector4(0.0 if point == 0 else 1.0, 0, 0, 0))
		source.local_points = local
		source.set_point_attribute("InvMass", mass)
		source.shared_name = shared_name
		source.position = to_godot(lamps[lamp_name]["hook"])
		root.add_child(source)
		lamps[lamp_name]["node"] = source
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	if not check(player.play_package(bytes) == 0, "Play shared-chains"):
		return
	if not await frames(player, 60, true):
		return
	for lamp_name in lamps:
		print("OBS: lamp ", lamp_name, " hung ", lamps[lamp_name]["lowest"], " m below its hook")
		if not check(hooks.has(lamp_name), "Lamp " + lamp_name + ": the hook stays"):
			return
		if not check(lamps[lamp_name]["lowest"] > 0.5 * (points - 1) * spacing, "Lamp " + lamp_name + ": the chain falls from it"):
			return

	# One lamp moves, one goes. The particles of the old hook live on for a moment.
	lamps[moved]["hook"] += move
	lamps[moved]["node"].position = to_godot(lamps[moved]["hook"])
	lamps[removed]["node"].queue_free()
	if not await frames(player, 30, false):
		return
	if not await frames(player, 1, true):
		return
	if not check(hooks.has(moved), "The hook follows its lamp"):
		return
	if not check(gone.size() == 1 and gone.has(removed),
			"The points of the lamp that went read Alive 0 (size 0) during the grace: " + str(gone.keys())):
		return
	if not check(present.size() == 2 and not present.has(removed), "The others hang on"):
		return
	if not await frames(player, 150, true):
		return
	if not check(gone.is_empty() and present.size() == 2 and not present.has(removed), "After the grace they are gone"):
		return
	print("Shared chains: one effect hangs every lamp's chain")
	quit(0)


# `count` frames; after each, every particle is within reach of one lamp's hook (when `strict`).
func frames(player: Variant, count: int, strict: bool) -> bool:
	var reach := (points - 1) * spacing * 1.1
	for frame in count:
		await process_frame
		played += 1
		hooks.clear()
		present.clear()
		gone.clear()
		# id, position, color, size per particle, in Libera metres.
		var values: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
		for i in range(0, values.size() - 9, 10):
			var at := Vector3(values[i + 1], values[i + 2], values[i + 3])
			var found := ""
			for lamp_name in lamps:
				if at.distance_to(lamps[lamp_name]["hook"]) < reach:
					found = lamp_name
			if found == "":
				# A place no point holds (before the lamps publish, after a lamp's grace) reads the origin and Alive 0.
				if strict and not (at.length() < 1e-6 and values[i + 8] < 1e-6):
					return check(false, "The point at " + str(at) + " hangs from no hook, frame " + str(played))
				continue
			if absf(values[i + 8] - size) < 1e-5:
				present[found] = true
			else:
				gone[found] = true
			if at.distance_to(lamps[found]["hook"]) < tolerance:
				hooks[found] = true
			lamps[found]["lowest"] = maxf(lamps[found]["lowest"], lamps[found]["hook"].y - at.y)
	return true


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
