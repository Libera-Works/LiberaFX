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
	if not check(lines.size() == 15, "Fifteen GPU topology fixtures (two Custom Topologies, a looped, a placed and an interpolated Chain, two surfaces)"):
		return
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
		bytes[28] = 0
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		root.add_child(player)
		if not check(player._play_package(bytes) == 0, "Play " + name + ": " + player.get_gpu_error()):
			return
		names.append(name)
		players.append(player)
	for frame in 40:
		await process_frame
	# #92: mean built point (effect world) per fixture: gpu-chain-placed is gpu-chain drawn by a Direct Draw at
	# (1000, 0, 500); the system's own Draw Matrix (1000, 0, 0) does not apply to it (#286: one Draw Matrix per point).
	var means := {}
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
		var spares := 0
		for p in points.size() / 12:
			var base := p * 12
			if not check(is_finite(points[base]) and is_finite(points[base + 1]) and is_finite(points[base + 2])
					and points[base + 3] >= 0, name + " points are finite with nonnegative widths"):
				return
			if not check(points[base + 8] >= -1e-4, name + " u runs along the strips"):
				return
			# #301: lane y is the spare side direction, packed as a float in [2, 4), or 0 (no turn).
			var spare := points[base + 9]
			if not check(spare == 0 or (spare >= 2 and spare < 4), name + " keeps a spare side direction or none"):
				return
			spares += 1 if spare != 0 else 0
		if not check(name != "gpu-chain" or spares > 0, "gpu-chain stores spare side directions"):
			return
		if not check(players[i].get_gpu_error() == "", name + " has no GPU error: " + players[i].get_gpu_error()):
			return
		var shown: int = mini(built, points.size() / 12)
		if name == "gpu-chain-loop" and not check_loop(points, shown, name):
			return
		if name == "gpu-surface" and not check(segments == 120 and built == 240, "gpu-surface joins 42 particles along the 120 edges of a ball: " + report):
			return
		if name == "gpu-seams" and not check(segments == 18 and built == 36, "gpu-seams joins 8 particles along the 18 lines of a box: " + report):
			return
		if name == "gpu-interpolated" and not check_interpolated(points, shown, segments, name):
			return
		var mean := Vector3.ZERO
		for p in shown:
			mean += Vector3(points[p * 12], points[p * 12 + 1], points[p * 12 + 2]) / maxi(shown, 1)
		means[name] = mean
	if means.has("gpu-chain") and means.has("gpu-chain-placed"):
		var offset: Vector3 = means["gpu-chain-placed"] - means["gpu-chain"]
		print("OBS: gpu-chain-placed - gpu-chain mean point: ", offset)
		if not check(absf(offset.x - 1000) < 100 and absf(offset.y) < 100 and absf(offset.z - 500) < 100,
				"The placed GPU Chain is built in effect world (the Direct Draw's Draw Matrix alone): " + str(offset)):
			return
	print("PASS: Godot builds every GPU topology rule like Unreal")
	quit(0)


# #409: Interpolate (Linear, 8 pieces): seven points between two particles, on the straight line between them. Same check
# as Unreal and Unity.
func check_interpolated(points: PackedFloat32Array, shown: int, segments: int, name: String) -> bool:
	const PIECES := 8
	if not check(segments % PIECES == 0, name + " divides every link into 8 (%d segments)" % segments):
		return false
	var bits := points.to_byte_array()
	var added := 0
	for p in shown:
		var first := bits.decode_u32((p * 12 + 10) * 4) & 0x7fffffff
		var step := (p - first) % PIECES
		var from := p - step
		if step == 0 or from + PIECES >= shown:
			continue
		var place := func(i: int) -> Vector3: return Vector3(points[i * 12], points[i * 12 + 1], points[i * 12 + 2])
		var a: Vector3 = place.call(from)
		var b: Vector3 = place.call(from + PIECES)
		var here: Vector3 = place.call(p)
		var expected := a.lerp(b, step / float(PIECES))
		if not check(here.distance_to(expected) <= 1e-3 + 1e-4 * a.distance_to(b),
				name + " point %d lies on its link: %s for %s" % [p, here, expected]):
			return false
		added += 1 if a.distance_to(b) > 1e-3 else 0
	print("OBS: ", name, " added points checked: ", added)
	return check(added >= PIECES - 1, name + " puts points between the particles")


# #186: the Loop closes every strip of three or more points: bit 31 on its first index marks it, and its last point is
# the seam, the first point again with U at the loop length (1, Stretch). Same check as Unreal and Unity.
func check_loop(points: PackedFloat32Array, shown: int, name: String) -> bool:
	var bits := points.to_byte_array()
	var closed := 0
	for p in shown:
		var first_bits := bits.decode_u32((p * 12 + 10) * 4)
		var first := first_bits & 0x7fffffff
		var last := bits.decode_u32((p * 12 + 11) * 4)
		if first != p or (first_bits & 0x80000000) == 0 or last >= shown:
			continue
		closed += 1
		var same := true
		for lane in 4:
			same = same and points[last * 12 + lane] == points[p * 12 + lane]
		if not check(same and absf(points[last * 12 + 8] - 1.0) < 1e-4,
				name + " closes strip %d at its seam %d (u %f)" % [p, last, points[last * 12 + 8]]):
			return false
	print("OBS: ", name, " closed strips seen: ", closed)
	return check(closed >= 1, name + " closes its strips")


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		print("FAIL: " + message)
		quit(1)
	return condition
