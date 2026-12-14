extends SceneTree

# GPU Event Points (#175, docs/design/event-points.md §6), as Unreal's Libera.Runtime.GpuEventPoints and Unity's
# LiberaGpuEventPointsVerification: GPU "Sparks" (64 slots, 16 still sparks at (0.25 i - 2, 1, 0)) fire Emit Event once
# older than 0.1 s and die at 0.2 + 0.01 i s. "Spark deaths" (deaths) and "Spark emits" (Emit Event) are their Event
# Points; GPU "Copy" moves particle i onto the i-th death + (0, 1, 0); CPU "Echo" spawns on the read-back deaths.
# Checks, every frame: each snapshot region equals, word for word, the Core reference (publishParticles with the kinds)
# over the very Events copies it read; all 16 sparks die exactly once across the frames, at their own positions; Emit
# Event copies appear; Copy ends on a death + (0, 1, 0); only Spark deaths is read back; Echo spawns.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>; copy gpu-event-points.lfxp and gpu-event-points.nodes.txt
# next to this script. Needs a real RenderingDevice (not headless) and test hooks.

const SPARKS := 16


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://gpu-event-points.lfxp")
	if not check(not bytes.is_empty(), "Fixture exists"):
		return
	var echo := ""
	for line in FileAccess.get_file_as_string("res://gpu-event-points.nodes.txt").split("\n", false):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2 and words[0] == "Echo":
			echo = words[1]
	if not check(not echo.is_empty(), "gpu-event-points.nodes.txt names Echo"):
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
	var sparks := -1
	var copy := -1
	var died: Dictionary = {} # spark index -> frames it was seen dying
	var emitted := 0
	var deaths_item: Dictionary = {}
	var emits_item: Dictionary = {}
	var echoes := 0
	for frame in 90:
		await process_frame
		if sparks < 0:
			for index in 4:
				var state: Dictionary = player.call("_test_read_gpu_particles", index)
				if state.get("result", -1) != 0:
					break
				if state["capacity"] == 64:
					sparks = index
				elif state["capacity"] == SPARKS:
					copy = index
			if not check(sparks >= 0 and copy >= 0, "Sparks and Copy are GPU systems"):
				return
		var sets: Dictionary = player.call("_test_read_gpu_point_sets", sparks)
		if not check(sets.get("result", -1) == 0, "GPU Point Set readback: " + str(sets.get("error", ""))):
			return
		var publishes: Array = sets["publishes"]
		if not check(publishes.size() == 2, "Sparks publishes Spark deaths and Spark emits"):
			return
		for item in publishes:
			if item["events"] == 1:
				deaths_item = item
			elif item["events"] == 2:
				emits_item = item
		if not check(not deaths_item.is_empty() and not emits_item.is_empty(), "One deaths and one Emit Event publish"):
			return
		if not check(compare(deaths_item) and compare(emits_item), "Frame %d: the GPU regions equal the Core reference" % frame):
			return
		var region: PackedByteArray = deaths_item["region"]
		for i in region.decode_u32(0):
			var at := point(region, deaths_item["points"], i)
			var spark := roundi((at.x + 2.0) / 0.25)
			if not check(spark >= 0 and spark < SPARKS and at.distance_to(Vector3(0.25 * spark - 2.0, 1, 0)) < 1e-4,
					"Death %d of frame %d is a spark: %s" % [i, frame, at]):
				return
			died[spark] = died.get(spark, 0) + 1
		emitted += (emits_item["region"] as PackedByteArray).decode_u32(0)
		echoes = (player.call("_test_read_cpu_particles", echo) as PackedFloat64Array).size() / 10
	print("OBS: deaths seen ", died, ", Emit Event points seen ", emitted, ", Echo particles ", echoes,
		"; deaths read_back ", deaths_item["read_back"], ", handed over ", deaths_item["handed_over"],
		"; emits read_back ", emits_item["read_back"], ", queued ", emits_item["queued"])
	if not check(died.size() == SPARKS and died.values().all(func(count): return count == 1), "Every spark dies exactly once"):
		return
	if not check(emitted >= SPARKS, "Emit Event points appear (each spark fires from 0.1 s until it dies)"):
		return
	# Copy: particle 0 sits on the first death of some frame + (0, 1, 0) (read on the GPU, one frame late).
	var copied: Dictionary = player.call("_test_read_gpu_particles", copy)
	if not check(copied.get("result", -1) == 0, "Copy readback"):
		return
	var state: PackedFloat32Array = copied["state"]
	var at0 := Vector3(state[0], state[1], state[2])
	var spark0 := roundi((at0.x + 2.0) / 0.25)
	if not check(at0.distance_to(Vector3(0.25 * spark0 - 2.0, 2, 0)) < 1e-4, "Copy particle 0 sits on a death + (0, 1, 0): %s" % at0):
		return
	if not check(deaths_item["read_back"] and not emits_item["read_back"], "Only Spark deaths is read back"):
		return
	if not check(deaths_item["handed_over"] > 0 and emits_item["queued"] == 0, "Spark deaths reaches the CPU; Spark emits never"):
		return
	if not check(echoes > 0, "CPU Echo spawns on the read-back deaths"):
		return
	player.stop()
	holder.queue_free()
	camera.queue_free()
	await process_frame
	print("PASS: Godot GPU Event Points match the Core reference")
	quit(0)


func point(region: PackedByteArray, capacity: int, i: int) -> Vector3:
	var at := (8 + i * 3) * 4
	return Vector3(region.decode_float(at), region.decode_float(at + 4), region.decode_float(at + 8))


# Word for word: the header exactly, the written points' words as floats within 1e-5 (relative above 1).
func compare(item: Dictionary) -> bool:
	var region: PackedByteArray = item["region"]
	var reference: PackedByteArray = item["reference"]
	if region.size() != reference.size() or region.size() != int(item["region_words"]) * 4:
		push_error("Region sizes differ: GPU %d, reference %d, expected %d words" % [region.size() / 4, reference.size() / 4, item["region_words"]])
		return false
	var mismatches := 0
	var written := region.decode_u32(0)
	for word in region.size() / 4:
		if word >= 8 and not used(word, int(item["points"]), written):
			continue # past the written points: readers stop at the count, the region keeps older rows there
		var same := false
		if word < 8:
			same = region.decode_u32(word * 4) == reference.decode_u32(word * 4)
		else:
			var a := region.decode_float(word * 4)
			var b := reference.decode_float(word * 4)
			same = absf(a - b) <= 1e-5 * maxf(1.0, absf(b))
		if not same:
			mismatches += 1
			if mismatches <= 8:
				print("OBS: events ", item["events"], " word ", word, " GPU ", region.decode_u32(word * 4), " reference ", reference.decode_u32(word * 4))
	return mismatches == 0


# Whether a column word of a region (columns Position 3, Normal 3, Tangent 4, UV0 2, UV1 2, Color 4, each `capacity`
# points long) belongs to one of the first `written` points.
func used(word: int, capacity: int, written: int) -> bool:
	var at := word - 8
	var start := 0
	for width in [3, 3, 4, 2, 2, 4]:
		if at < start + width * capacity:
			return (at - start) / width < written
		start += width * capacity
	return false


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
