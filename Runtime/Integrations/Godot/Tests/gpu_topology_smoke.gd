extends SceneTree

# GPU particles as Topology sources (#82 W8-4) in Godot: curl particles with a Trail, a Chain,
# a Radial and the restored rules (Spatial, Shortest Path, Propagation, Sequential, a Filtered Chain)
# that the GPU builds from its particle buffer. The test reads the counters back (playback
# never reads) and checks the built points: the strips have points and segments, the draw arguments
# cover them, positions are finite and u runs 0..1 along a strip; the image the spatial material
# reads carries the same counters. Same expectations as Unreal's Libera.Runtime.GpuTopology and
# Unity's LiberaGpuTopologyVerification. Fixtures: dotnet run --project Tests -- --topology-fixtures
# <dir>; copy the gpu-*.lfxp fixtures and gpu-topology.txt next to this script.
# Requires LIBERAFX_GODOT_TEST_HOOKS.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var lines := FileAccess.get_file_as_string("res://gpu-topology.txt").strip_edges().split("\n")
	if not check(lines.size() == 10, "Ten GPU topology fixtures (with two Custom Topologies)"):
		return
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	var white := ImageTexture.create_from_image(image)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var names: Array = []
	var players: Array = []
	for line in lines:
		var name := line.strip_edges().split(" ", false)[0]
		var bytes := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
		if not check(not bytes.is_empty(), "Fixture " + name + " exists"):
			return
		# Root GPU particles need a manually ended root, as on Unreal.
		bytes[24] = 0
		var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
		root.add_child(player)
		player.set_texture_binding("/Game/T_Ribbon", white)
		if not check(player.play_package(bytes) == 0, "Play " + name + ": " + player.get_gpu_error()):
			return
		names.append(name)
		players.append(player)
	for frame in 40:
		await process_frame
	for i in players.size():
		var name: String = names[i]
		var read: Dictionary = players[i].call("_test_read_gpu_topology", 0, 0)
		if not check(read.get("result", -1) == 0 and read.get("topologies", 0) == 1,
				name + " has one GPU topology: " + str(read.get("error", "")) + " " + str(read.get("topologies", -1))):
			return
		var counters: PackedInt64Array = read["counters"]
		var published: PackedInt64Array = read["published"]
		var points: PackedFloat32Array = read["points"]
		var built := counters[0]
		var segments := counters[1]
		var report := "%s: points=%d segments=%d vertices=%d instances=%d" % [name, built, segments, counters[4], counters[5]]
		print("OBS: ", report, " published=", published)
		if not check(built >= 2, name + " builds points: " + report):
			return
		if not check(segments >= 1 and segments < built, name + " builds segments: " + report):
			return
		if not check(counters[4] == segments * 6 and counters[5] == 1, name + " draws six vertices per segment: " + report):
			return
		if not check(published == counters, name + " publishes the same counters to its image: " + str(published)):
			return
		for p in points.size() / 12:
			var base := p * 12
			if not check(is_finite(points[base]) and is_finite(points[base + 1]) and is_finite(points[base + 2])
					and points[base + 3] >= 0, name + " points are finite with nonnegative widths"):
				return
			if not check(points[base + 8] >= -1e-4 and points[base + 9] >= -1e-4 and points[base + 9] <= 1 + 1e-4,
					name + " u and the taper run along the strips"):
				return
		if not check(players[i].get_gpu_error() == "", name + " has no GPU error: " + players[i].get_gpu_error()):
			return
	print("PASS: Godot builds every GPU topology rule like Unreal")
	quit(0)


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		print("FAIL: " + message)
		quit(1)
	return condition
