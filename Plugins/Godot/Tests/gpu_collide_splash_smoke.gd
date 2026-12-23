extends SceneTree

# GPU Collide Hit → Emit Event (#175, docs/design/event-points.md §6), as Unreal's Libera.Runtime.GpuCollideSplash and
# Unity's LiberaGpuCollideSplashVerification: the test graph CollideFixtures.GpuSplash's GPU "Drops" (60 a second from 3 m over a
# 4 m square) hit the ground plane; collideShape("plane:hit") fires emitEvent and ends the drop. "Drop hits" holds those
# Emit Events; the CPU "Splash" spawns at them through the readback.
# Checks, every frame for 150 frames: the "Drop hits" snapshot equals the Core reference (publishParticles, Emit Event
# kind) over the very Events copies it read (the header exactly, the written points within 1e-5); every hit lies in the
# square just above the ground (0 <= y <= 0.15, the drop as it was at the start of its landing step: 7.7 m/s x 1/60 s;
# the runner's --fixed-fps 60 keeps every step 1/60 s under load); hits happen;
# Drop hits is read back and Splash spawns.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>; copy gpu-collide-splash.lfxp and
# gpu-collide-splash.nodes.txt next to this script. Needs a real RenderingDevice (not headless) and test hooks.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://gpu-collide-splash.lfxp")
	if not check(not bytes.is_empty(), "Fixture exists"):
		return
	var splash := ""
	for line in FileAccess.get_file_as_string("res://gpu-collide-splash.nodes.txt").split("\n", false):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2 and words[0] == "Splash":
			splash = words[1]
	if not check(not splash.is_empty(), "gpu-collide-splash.nodes.txt names Splash"):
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
	var hits := 0
	var highest := 0.0
	var item: Dictionary = {}
	var splashes := 0
	var slowest := 0.0
	for frame in 150:
		await process_frame
		slowest = maxf(slowest, root.get_process_delta_time())
		var sets: Dictionary = player.call("_test_read_gpu_point_sets", 0)
		if not check(sets.get("result", -1) == 0, "GPU Point Set readback: " + str(sets.get("error", ""))):
			return
		var publishes: Array = sets["publishes"]
		if not check(publishes.size() == 1 and publishes[0]["events"] == 2, "Drops publishes Drop hits (Emit Event)"):
			return
		item = publishes[0]
		if not check(compare(item), "Frame %d: the GPU region equals the Core reference" % frame):
			return
		var region: PackedByteArray = item["region"]
		for i in region.decode_u32(0):
			var at := Vector3(region.decode_float((8 + i * 3) * 4), region.decode_float((9 + i * 3) * 4), region.decode_float((10 + i * 3) * 4))
			if not check(at.y >= 0.0 and at.y <= 0.15 and absf(at.x) <= 2.0 and absf(at.z) <= 2.0,
					"Hit %d of frame %d lands in the square just above the ground: %s" % [i, frame, at]):
				return
			highest = maxf(highest, at.y)
		hits += region.decode_u32(0)
		splashes = maxi(splashes, (player.call("_test_read_cpu_particles", splash) as PackedFloat64Array).size() / 10)
	print("OBS: hits ", hits, ", highest ", highest, ", slowest frame ", slowest, ", Splash particles ", splashes, ", read_back ", item["read_back"],
		", handed over ", item["handed_over"])
	if not check(hits > 0, "Drops hit the ground and fire Emit Event"):
		return
	if not check(item["read_back"] and item["handed_over"] > 0, "Drop hits reaches the CPU"):
		return
	if not check(splashes > 0, "CPU Splash spawns at the hits"):
		return
	player.stop()
	holder.queue_free()
	camera.queue_free()
	await process_frame
	print("PASS: Godot GPU Collide Hit events match the Core reference")
	quit(0)


func used(word: int, capacity: int, written: int) -> bool:
	var at := word - 8
	var start := 0
	for width in [3, 3, 4, 2, 2, 4]:
		if at < start + width * capacity:
			return (at - start) / width < written
		start += width * capacity
	return false


func compare(item: Dictionary) -> bool:
	var region: PackedByteArray = item["region"]
	var reference: PackedByteArray = item["reference"]
	if region.size() != reference.size() or region.size() != int(item["region_words"]) * 4:
		push_error("Region sizes differ: GPU %d, reference %d" % [region.size() / 4, reference.size() / 4])
		return false
	var written := region.decode_u32(0)
	for word in region.size() / 4:
		if word >= 8 and not used(word, int(item["points"]), written):
			continue
		var same := region.decode_u32(word * 4) == reference.decode_u32(word * 4)
		if not same and word >= 8:
			var b := reference.decode_float(word * 4)
			same = absf(region.decode_float(word * 4) - b) <= 1e-5 * maxf(1.0, absf(b))
		if not same:
			print("OBS: word ", word, " GPU ", region.decode_u32(word * 4), " reference ", reference.decode_u32(word * 4))
			return false
	return true


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
