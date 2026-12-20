extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# GPU particles and GPU topologies as Point Set sources (#140, docs/design/gpu-point-set-sources.md), as Unreal's
# Libera.Runtime.GpuPointSetSource: GPU "Swarm" (64 slots, 16 still particles at (0.25 i - 2, 1, 0)) publishes
# "Swarm Points" (its particles) and "Swarm Lines" (its publish-only Chain topology); GPU "Copy" moves particle i onto
# point i of Swarm Points + (0, 0, 1) on the GPU; CPU "Echo" spawns on Swarm Points through the readback.
# Checks: each GPU snapshot region equals, word for word (floats within 1e-5), the Core reference
# (gpu_point_set::publishParticles / publishTopology) computed from the very buffers the snapshot read; Copy follows
# Swarm; Swarm Points is read back and handed to the CPU within a few frames, Swarm Lines never is.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>; copy gpu-point-set-source.lfxp and
# gpu-point-set-source.nodes.txt next to this script. Needs a real RenderingDevice (not headless) and test hooks.

const SWARM_POINTS := 16


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://gpu-point-set-source.lfxp")
	if not check(not bytes.is_empty(), "Fixture exists"):
		return
	var echo := ""
	for line in FileAccess.get_file_as_string("res://gpu-point-set-source.nodes.txt").split("\n", false):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2 and words[0] == "Echo":
			echo = words[1]
	if not check(not echo.is_empty(), "gpu-point-set-source.nodes.txt names Echo"):
		return
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var holder := Node3D.new()
	root.add_child(holder)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	holder.add_child(player)
	if not check(player.play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
		return
	# Swarm has 64 slots, Copy 16.
	var swarm := -1
	var copy := -1
	var handed_frame := -1
	var points: Dictionary = {}
	var lines: Dictionary = {}
	# #228: readback latency in frames grows when the machine is loaded, so run at least 12 frames and then until
	# Swarm Points has been handed over twice (it keeps flowing); 240 frames only stop a readback that never comes.
	for frame in 240:
		if frame >= 12 and points.get("handed_over", 0) >= 2:
			break
		await process_frame
		if swarm < 0:
			for index in 4:
				var state: Dictionary = player.call("_test_read_gpu_particles", index)
				if state.get("result", -1) != 0:
					break
				if state["capacity"] == 64:
					swarm = index
				elif state["capacity"] == SWARM_POINTS:
					copy = index
			if not check(swarm >= 0 and copy >= 0, "Swarm and Copy are GPU systems"):
				return
		var sets: Dictionary = player.call("_test_read_gpu_point_sets", swarm)
		if not check(sets.get("result", -1) == 0, "GPU Point Set readback: " + str(sets.get("error", ""))):
			return
		var publishes: Array = sets["publishes"]
		if not check(publishes.size() == 2, "Swarm publishes Swarm Points and Swarm Lines"):
			return
		for item in publishes:
			if item["topology"] < 0:
				points = item
			else:
				lines = item
		if handed_frame < 0 and points["handed_over"] > 0:
			handed_frame = frame + 1
	print("OBS: Swarm Points read_back ", points["read_back"], ", queued ", points["queued"], ", handed over ",
		points["handed_over"], " (first by frame ", handed_frame, "); Swarm Lines read_back ", lines["read_back"],
		", queued ", lines["queued"], ", handed over ", lines["handed_over"])
	if not check(compare(points, false), "Swarm Points: the GPU region equals the Core reference"):
		return
	if not check(compare(lines, true), "Swarm Lines: the GPU region equals the Core reference"):
		return
	var region: PackedByteArray = points["region"]
	if not check(region.decode_u32(0) == SWARM_POINTS, "Swarm Points holds the 16 live particles"):
		return
	var capacity: int = points["points"]
	for i in SWARM_POINTS:
		var at := point(region, capacity, i)
		if not check(at.distance_to(Vector3(0.25 * i - 2.0, 1, 0)) < 1e-4, "Swarm point %d is particle %d: %s" % [i, i, at]):
			return
	var line_region: PackedByteArray = lines["region"]
	print("OBS: Swarm Lines points ", line_region.decode_u32(0), ", segments ", line_region.decode_u32(4),
		", length ", line_region.decode_float(8), ", kind ", line_region.decode_u32(20))
	if not check(line_region.decode_u32(0) == SWARM_POINTS and line_region.decode_u32(4) == SWARM_POINTS - 1
			and line_region.decode_u32(20) == 1, "Swarm Lines is the 16-point chain (15 segments)"):
		return
	if not check(absf(line_region.decode_float(8) - 0.25 * (SWARM_POINTS - 1)) < 1e-4, "Swarm Lines is 3.75 long"):
		return
	# Copy: particle i = point i of Swarm Points + (0, 0, 1), read on the GPU (one frame late; Swarm stands still).
	var copied: Dictionary = player.call("_test_read_gpu_particles", copy)
	if not check(copied.get("result", -1) == 0, "Copy readback"):
		return
	var state: PackedFloat32Array = copied["state"]
	var state_bytes := state.to_byte_array()
	for i in SWARM_POINTS:
		if not check(GpuParticles.alive(state_bytes, i), "Copy particle %d is alive" % i):
			return
		var at := GpuParticles.position(state_bytes, i)
		var expected := point(region, capacity, i) + Vector3(0, 0, 1)
		if not check(at.distance_to(expected) < 1e-4, "Copy particle %d sits on Swarm point %d + (0, 0, 1): %s" % [i, i, at]):
			return
	# Readback only for CPU readers: Echo reads Swarm Points; nothing reads Swarm Lines on the CPU.
	if not check(points["read_back"] and not lines["read_back"], "Only Swarm Points is read back"):
		return
	if not check(handed_frame > 0 and points["handed_over"] >= 2, "Swarm Points reaches the CPU, more than once"):
		return
	if not check(lines["queued"] == 0 and lines["handed_over"] == 0, "Swarm Lines is never read back"):
		return
	var echoes: PackedFloat64Array = player.call("_test_read_cpu_particles", echo)
	print("OBS: Echo particles ", echoes.size() / 10)
	if not check(echoes.size() >= 10, "CPU Echo spawns on the read-back Swarm Points"):
		return
	player.stop()
	holder.queue_free()
	camera.queue_free()
	await process_frame
	print("PASS: Godot GPU Point Set sources match the Core reference")
	quit(0)


# Point i's Position (column 0) of a region with `capacity` points.
func point(region: PackedByteArray, capacity: int, i: int) -> Vector3:
	var at := (8 + i * 3) * 4
	return Vector3(region.decode_float(at), region.decode_float(at + 4), region.decode_float(at + 8))


# Word for word: the header and corner indices exactly, every other word as a float within 1e-5 (relative above 1).
func compare(item: Dictionary, topology: bool) -> bool:
	var region: PackedByteArray = item["region"]
	var reference: PackedByteArray = item["reference"]
	if region.size() != reference.size() or region.size() != int(item["region_words"]) * 4:
		push_error("Region sizes differ: GPU %d, reference %d, expected %d words" % [region.size() / 4, reference.size() / 4, item["region_words"]])
		return false
	var capacity: int = item["points"]
	var corners := 8 + 18 * capacity
	var corners_end := corners + 3 * int(item["primitives"]) if topology else corners
	var mismatches := 0
	for word in region.size() / 4:
		var exact := word < 8 or (word >= corners and word < corners_end)
		var same := false
		if exact:
			same = region.decode_u32(word * 4) == reference.decode_u32(word * 4)
		else:
			var a := region.decode_float(word * 4)
			var b := reference.decode_float(word * 4)
			same = absf(a - b) <= 1e-5 * maxf(1.0, absf(b))
		if not same:
			mismatches += 1
			if mismatches <= 8:
				print("OBS: word ", word, " GPU ", region.decode_u32(word * 4), " (", region.decode_float(word * 4), ") reference ",
					reference.decode_u32(word * 4), " (", reference.decode_float(word * 4), ")")
	print("OBS: ", "lines" if topology else "points", " region ", region.size() / 4, " words, mismatches ", mismatches,
		(", built %d segments %d" % [item["built"], item["segments"]]) if topology else "")
	return mismatches == 0


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
