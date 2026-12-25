extends SceneTree

# CPU Topology ribbons (#82 W8-2): Ribbon renderer of particles (W3-2) and of what a Field captured
# (W4) in Godot. Same expectations as Unreal's Libera.Runtime.TopologyRibbon and FieldTethers:
# the CPU fountain alone draws no ribbon; its Trail and Chain do; the FieldTethers tethers draw
# what the core swallowed. Fixtures: dotnet run --project Tests -- --topology-fixtures <dir>;
# copy plain/trail/chain/field-tethers/field-tethers-plain/spatial/shortest-path/propagation/sequential/merged/chain-placed/
# point-set-topology/point-set-topology-plain/point-set-rings/surface .lfxp next to this script.
# point-set-rings (#183): a Point Set joined by Point Order (closed) and drawn by four Direct Ribbons, no particles.
# surface (#479): a Point Set and particles joined along the 480 edges of a ball, and those lines once more by a Chain.
# chain-placed (#92): the Chain of a fountain drawn by a Direct Draw at its own Draw Matrix (#286: one per point).


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	var white := ImageTexture.create_from_image(image)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	# 5.. topology-ops-restore T1: the restored rules and a Merge (Spatial + Chain, filtered).
	# 11, 12 (#103): a Point Set topology (sphere points joined by Spatial), without and with its Ribbon renderer.
	var names := ["plain", "trail", "chain", "field-tethers-plain", "field-tethers", "spatial", "shortest-path", "propagation", "sequential", "merged", "chain-placed",
			"point-set-topology-plain", "point-set-topology", "point-set-rings", "surface"]
	var players: Array = []
	for name: String in names:
		var bytes := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
		if not check(not bytes.is_empty(), "Fixture " + name + " exists"):
			return
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		root.add_child(player)
		player.set_texture_binding("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture", white)
		if not check(player._play_package(bytes) == 0, "Play " + name + ": " + player.get_gpu_error()):
			return
		player.set_process_internal(false)
		players.append(player)
	for step in 120:
		for player in players:
			if not check(player._advance(1.0 / 60.0) == 0, "Advance " + names[players.find(player)]):
				return
	var vertices: Array = []
	for i in names.size():
		var stats: Dictionary = players[i].get_render_stats()
		print("OBS: ", names[i], " ribbon_vertices=", stats.get("ribbon_vertices", -1),
				" updates=", stats.get("ribbon_surface_updates", -1),
				" cpu_records=", stats.get("cpu_particle_active_records", -1))
		if names[i] != "point-set-rings" and not check(stats.get("cpu_particle_active_records", 0) > 2, names[i] + " has live particles"):
			return
		vertices.append(stats.get("ribbon_vertices", 0))
	if not check(vertices[0] == 0 and vertices[3] == 0, "Effects without Ribbon renderer draw no ribbon"):
		return
	if not check(vertices[1] > 0, "The Trail ribbon draws geometry"):
		return
	if not check(vertices[2] > 0, "The Chain ribbon draws geometry"):
		return
	if not check(vertices[4] > 0, "The FieldTethers tethers draw what the core swallowed"):
		return
	for i in range(5, 11):
		if not check(vertices[i] > 0, "The " + names[i] + " ribbon draws geometry"):
			return
	if not check(vertices[9] > vertices[2] and vertices[9] > vertices[5], "The Merge draws both branches"):
		return
	if not check(vertices[10] == vertices[2], "Placement moves the Chain, not its shape"):
		return
	if not check(vertices[11] == 0 and vertices[12] > 0, "The Point Set topology draws geometry"):
		return
	if not check(vertices[13] > 0, "The Point Set rings draw without a particle system"):
		return
	if not check(vertices[14] == 480 * 4 * 3, "Every edge of the ball is drawn once in each of the three ribbons"):
		return
	# #194: Direct Draws only at the root, End automatically when idle on: the effect has no end of its own.
	if not check(players[13].is_playing(), "The Point Set rings are still playing after 2 s (a Direct Draw-only effect stays until stopped)"):
		return
	for player in players:
		player.stop()
		player.free()
	print("PASS: Godot draws particle and Field topologies with Ribbon renderer")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
