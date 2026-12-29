extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# GPU Event Points (#175, docs/design/event-points.md §6), as Unreal's Libera.Runtime.GpuEventPoints and Unity's
# LiberaGpuEventPointsVerification: GPU "Sparks" (64 slots, 16 still sparks at (0.25 i - 2, 1, 0)) fire Emit Event once
# older than 0.1 s and die at 0.2 + 0.01 i s. "Spark deaths" (deaths) and "Spark emits" (Emit Event) are their Event
# Points; GPU "Copy" moves particle i onto the i-th death + (0, 1, 0); CPU "Echo" spawns on the read-back deaths.
# Checks, every frame: each snapshot region equals, word for word, the Core reference (publishParticles with the kinds)
# over the very Events copies it read; all 16 sparks die exactly once across the frames, at their own positions; Emit
# Event copies appear; Copy ends on a death + (0, 1, 0); only Spark deaths is read back; Echo spawns.
# #347: "Spark glitter" holds only the Emit Events named Glitter, which the sparks of an even i fire, and each point has the
# spark's Velocity (0, 0, 0.00001 (i + 1)). GPU "Glitter copy" puts particle k at that Velocity of point k, times 100000.
# #193 broken links: GPU "Pairs" (8 slots) snaps the links of its four pairs at 0.25 s. "Snapped links" holds each link once:
# the middle (0.25, 0, 0.5 k), stretch 4, PointA 2 k + 1, PointB 2 k + 2. GPU "Link copy" puts particle k at
# (PointA, PointB, stretch) of link k; CPU "Link echo" spawns on the read-back links.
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
	var link_echo := ""
	for line in FileAccess.get_file_as_string("res://gpu-event-points.nodes.txt").split("\n", false):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2 and words[0] == "Echo":
			echo = words[1]
		elif words.size() == 2 and words[0] == "Linkecho":
			link_echo = words[1]
	if not check(not echo.is_empty() and not link_echo.is_empty(), "gpu-event-points.nodes.txt names Echo and Link echo"):
		return
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var holder := Node3D.new()
	root.add_child(holder)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
		return
	var sparks := -1
	var copy := -1
	var pairs := -1
	var link_copy := -1
	var snapped: Dictionary = {} # pair index -> times its link was seen breaking
	var links_item: Dictionary = {}
	var link_echoes := 0
	var died: Dictionary = {} # spark index -> frames it was seen dying
	var glitter_copy := -1
	var glitter: Dictionary = {} # spark index -> frames with its Glitter
	var emitted := 0
	var deaths_item: Dictionary = {}
	var emits_item: Dictionary = {}
	var glitter_item: Dictionary = {}
	var echoes := 0
	for frame in 90:
		await process_frame
		if sparks < 0:
			for index in 7:
				var state: Dictionary = player.call("_test_read_gpu_particles", index)
				if state.get("result", -1) != 0:
					break
				if state["capacity"] == 64:
					sparks = index
				elif state["capacity"] == SPARKS:
					copy = index
				elif state["capacity"] == 8:
					pairs = index
				elif state["capacity"] == 4:
					link_copy = index
				elif state["capacity"] == 2:
					glitter_copy = index
			if not check(sparks >= 0 and copy >= 0 and pairs >= 0 and link_copy >= 0 and glitter_copy >= 0, "Sparks, Copy, Pairs, Link copy and Glitter copy are GPU systems"):
				return
		var sets: Dictionary = player.call("_test_read_gpu_point_sets", sparks)
		if not check(sets.get("result", -1) == 0, "GPU Point Set readback: " + str(sets.get("error", ""))):
			return
		var publishes: Array = sets["publishes"]
		if not check(publishes.size() == 3, "Sparks publishes Spark deaths, Spark emits and Spark glitter"):
			return
		for item in publishes:
			if item["events"] & 255 == 1:
				deaths_item = item
			elif (item["events"] >> 8) & 255 != 0:
				glitter_item = item
			else:
				emits_item = item
		if not check(not deaths_item.is_empty() and not emits_item.is_empty() and not glitter_item.is_empty(), "One deaths and two Emit Event publishes"):
			return
		if not check(compare(deaths_item) and compare(emits_item) and compare(glitter_item), "Frame %d: the GPU regions equal the Core reference" % frame):
			return
		var region: PackedByteArray = deaths_item["region"]
		for i in region.decode_u32(0):
			var at := point(region, deaths_item["points"], i)
			var spark := roundi((at.x + 2.0) / 0.25)
			if not check(spark >= 0 and spark < SPARKS and at.distance_to(Vector3(0.25 * spark - 2.0, 1, 0)) < 1e-4,
					"Death %d of frame %d is a spark: %s" % [i, frame, at]):
				return
			died[spark] = died.get(spark, 0) + 1
		if not check_glitter(glitter_item, glitter, frame):
			return
		emitted += (emits_item["region"] as PackedByteArray).decode_u32(0)
		echoes = (player.call("_test_read_cpu_particles", echo) as PackedFloat64Array).size() / 10
		var link_sets: Dictionary = player.call("_test_read_gpu_point_sets", pairs)
		if not check(link_sets.get("result", -1) == 0, "Broken links readback: " + str(link_sets.get("error", ""))):
			return
		if not check((link_sets["publishes"] as Array).size() == 1 and link_sets["publishes"][0]["events"] == 4, "Pairs publishes its broken links"):
			return
		links_item = link_sets["publishes"][0]
		if not check(compare(links_item), "Frame %d: the broken links equal the Core reference" % frame):
			return
		if not check_links(links_item, snapped, frame):
			return
		link_echoes = maxi(link_echoes, (player.call("_test_read_cpu_particles", link_echo) as PackedFloat64Array).size() / 10)
	print("OBS: deaths seen ", died, ", Emit Event points seen ", emitted, ", Echo particles ", echoes,
		"; deaths read_back ", deaths_item["read_back"], ", handed over ", deaths_item["handed_over"],
		"; emits read_back ", emits_item["read_back"], ", queued ", emits_item["queued"])
	if not check(died.size() == SPARKS and died.values().all(func(count): return count == 1), "Every spark dies exactly once"):
		return
	if not check(emitted >= SPARKS, "Emit Event points appear (each spark fires from 0.1 s until it dies)"):
		return
	print("OBS: Glitter of sparks ", glitter)
	if not check(glitter.size() == SPARKS / 2 and emitted > glitter.values().reduce(func(sum, count): return sum + count, 0),
			"Each spark of an even index fires Glitter, and Spark emits holds more than those"):
		return
	var tinted: Dictionary = player.call("_test_read_gpu_particles", glitter_copy)
	if not check(tinted.get("result", -1) == 0, "Glitter copy readback"):
		return
	# The copy's Position is the Velocity that it read.
	var velocity := GpuParticles.position((tinted["state"] as PackedFloat32Array).to_byte_array(), 0)
	if not check(Vector2(velocity.x, velocity.y).length() < 1e-3 and absf(fposmod(velocity.z, 2.0) - 1.0) < 1e-2,
			"Glitter copy reads the Velocity (0, 0, i + 1) of an even spark: %s" % velocity):
		return
	# Copy: particle 0 sits on the first death of some frame + (0, 1, 0) (read on the GPU, one frame late).
	var copied: Dictionary = player.call("_test_read_gpu_particles", copy)
	if not check(copied.get("result", -1) == 0, "Copy readback"):
		return
	var at0 := GpuParticles.position((copied["state"] as PackedFloat32Array).to_byte_array(), 0)
	var spark0 := roundi((at0.x + 2.0) / 0.25)
	if not check(at0.distance_to(Vector3(0.25 * spark0 - 2.0, 2, 0)) < 1e-4, "Copy particle 0 sits on a death + (0, 1, 0): %s" % at0):
		return
	if not check(deaths_item["read_back"] and not emits_item["read_back"], "Only Spark deaths is read back"):
		return
	if not check(deaths_item["handed_over"] > 0 and emits_item["queued"] == 0, "Spark deaths reaches the CPU; Spark emits never"):
		return
	if not check(echoes > 0, "CPU Echo spawns on the read-back deaths"):
		return
	print("OBS: links seen breaking ", snapped, ", Link echo particles ", link_echoes, ", handed over ", links_item["handed_over"])
	if not check(snapped.size() == 4 and snapped.values().all(func(count): return count == 1), "Every link breaks exactly once"):
		return
	if not check(links_item["read_back"] and links_item["handed_over"] > 0 and link_echoes > 0, "CPU Link echo spawns on the read-back links"):
		return
	var link_state: Dictionary = player.call("_test_read_gpu_particles", link_copy)
	if not check(link_state.get("result", -1) == 0, "Link copy readback"):
		return
	var ends: PackedFloat32Array = link_state["state"]
	var stride := ends.size() / 4
	for k in 4:
		var at := Vector3(ends[k * stride], ends[k * stride + 1], ends[k * stride + 2])
		if not check(at.distance_to(Vector3(2 * k + 1, 2 * k + 2, 4)) < 1e-2, "Link copy %d reads PointA, PointB and the stretch: %s" % [k, at]):
			return
	player.stop()
	holder.queue_free()
	camera.queue_free()
	await process_frame
	print("PASS: Godot GPU Event Points match the Core reference")
	quit(0)


# The Glitter points of one frame: sparks of even indices, with the Velocity in the first user column.
func check_glitter(item: Dictionary, seen: Dictionary, frame: int) -> bool:
	var region: PackedByteArray = item["region"]
	var capacity: int = item["points"]
	for i in region.decode_u32(0):
		var spark := roundi((point(region, capacity, i).x + 2.0) / 0.25)
		var lane := (8 + 18 * capacity + i * 4) * 4
		var velocity := Vector3(region.decode_float(lane), region.decode_float(lane + 4), region.decode_float(lane + 8))
		if not check(spark % 2 == 0 and velocity.distance_to(Vector3(0, 0, 0.00001 * (spark + 1))) < 1e-7,
				"Glitter %d of frame %d: spark %d, Velocity %s" % [i, frame, spark, velocity]):
			return false
		seen[spark] = seen.get(spark, 0) + 1
	return true


# The broken links of one frame: the region's PointA and PointB columns follow the 18 words a point of every region.
func check_links(item: Dictionary, snapped: Dictionary, frame: int) -> bool:
	var region: PackedByteArray = item["region"]
	var capacity: int = item["points"]
	if not check(capacity == 64, "Pairs has room for 8 links a particle (%d)" % capacity):
		return false
	for i in region.decode_u32(0):
		var at := point(region, capacity, i)
		var pair := roundi(at.z / 0.5)
		var stretch := region.decode_float((8 + 10 * capacity + i * 2) * 4)
		var rest := region.decode_float((8 + 12 * capacity + i * 2) * 4)
		var a := region.decode_float((8 + 18 * capacity + i * 4) * 4)
		var b := region.decode_float((8 + 22 * capacity + i * 4) * 4)
		if not check(pair >= 0 and pair < 4 and at.distance_to(Vector3(0.25, 0, 0.5 * pair)) < 1e-3 and absf(stretch - 4.0) < 1e-2
				and absf(rest - 0.1) < 1e-4 and a == 2 * pair + 1 and b == 2 * pair + 2,
				"Link %d of frame %d: %s, stretch %f, rest %f, ends %f and %f" % [i, frame, at, stretch, rest, a, b]):
			return false
		snapped[pair] = snapped.get(pair, 0) + 1
	return true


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


# Whether a column word of a region (columns Position 3, Normal 3, Tangent 4, UV0 2, UV1 2, Color 4; broken links also PointA 4, PointB 4; each `capacity`
# points long) belongs to one of the first `written` points.
func used(word: int, capacity: int, written: int) -> bool:
	var at := word - 8
	var start := 0
	for width in [3, 3, 4, 2, 2, 4, 4, 4]:
		if at < start + width * capacity:
			return (at - start) / width < written
		start += width * capacity
	return false


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
