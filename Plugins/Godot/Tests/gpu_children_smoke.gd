extends SceneTree

# #274 (docs/design/gpu-children.md): many instances of one Spawnable template that holds a GPU Particle.
# gpu-children.lfxp of CommentImageSmokeTests --draw-order-fixtures <dir> (DrawOrderTests.GpuChildren.cs) starts one
# more instance of "Child" at the position of every firing of the valued signal "Child" (gpu-children-sparse.lfxp: 16,384
# particles a child, about 100 alive). With 1, 4, 16 and 64 children (sparse: 60):
# the compute lists, simulation dispatches and uploads per frame (test hooks) and the wall-clock ms per frame (steady
# state after the 2 s particle life), each with the systems of one template batched (one pool, one dispatch per kernel) and
# unbatched (_test_set_gpu_batching(false)). A normal run plays a few frames of each case, for the counts and checks;
# run-godot-smokes.py --timings (LIBERAFX_SMOKE_TIMINGS=1) gives the milliseconds, under the measure lock.
# Correctness: 16 children stepped by hand at 1/60 s for 90 frames hold the same particle bytes batched and unbatched, and
# the batched run takes fewer simulation dispatches. #309 (docs/design/gpu-live-particles.md): both ways also equal the same
# run with every simulation dispatch over every slot (_test_set_gpu_live_only(false)), in fewer thread groups; with
# gpu-children-dense.lfxp (4,096 particles a child, 33 or 34 a frame) one spawn range crosses the end of the ring.
# LIBERAFX_GPU_LIVE_CASES="<absolute package path>=<children>;...": only the timings of these cases, which
# Tools/Benchmarks/measure-gpu-live.py starts under the measure lock and reads (the "GPU-LIVE|" lines).
const LIVE_ROUNDS := 5
const LIVE_FRAMES := 600
const WARMUP := 150
var timed := OS.get_environment("LIBERAFX_SMOKE_TIMINGS") == "1"
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED) # wall-clock ms per frame, not the display rate
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(7, 4, 20)
	if not OS.get_environment("LIBERAFX_GPU_LIVE_CASES").is_empty():
		ProjectSettings.set_setting("libera_fx/shaders/project_interpreter", OS.get_environment("LIBERAFX_GPU_LIVE_INTERPRETER")) # #326
		await live_timings(OS.get_environment("LIBERAFX_GPU_LIVE_CASES"))
		quit(1 if failures > 0 else 0)
		return
	var batched_state: Array = await stepped_state(true)
	var batched_dispatches: int = last_dispatches
	var batched_groups: int = last_groups
	var single_state: Array = await stepped_state(false)
	var single_dispatches: int = last_dispatches
	var single_groups: int = last_groups
	print("gpu_children_smoke: 16 children, 90 frames: %d simulation dispatches unbatched, %d batched" % [single_dispatches, batched_dispatches])
	if check(batched_state.size() == single_state.size() and batched_state.size() >= 16, "16 GPU systems read back (%d, %d)" % [batched_state.size(), single_state.size()]):
		for index in batched_state.size():
			check(batched_state[index] == single_state[index], "system %d: batched particles equal unbatched" % index)
	check(batched_dispatches < single_dispatches, "batching takes fewer dispatches")
	for item in [["gpu-children.lfxp", 90], ["gpu-children-dense.lfxp", 130]]:
		for batching in [false, true]:
			var live_state: Array = batched_state if batching else single_state # the first item is what played above
			var live_groups: int = batched_groups if batching else single_groups
			if item[0] != "gpu-children.lfxp":
				live_state = await stepped_state(batching, item[0], item[1])
				live_groups = last_groups
			var full_state: Array = await stepped_state(batching, item[0], item[1], false)
			var name: String = "%s, %s" % [item[0], "batched" if batching else "unbatched"]
			print("gpu_children_smoke: %s, %d frames: %d thread groups over every slot, %d over the spawn ranges" % [name, item[1], last_groups, live_groups])
			check(live_state.size() >= 16 and live_state == full_state, "%s: the same particles as over every slot" % name)
			check(live_groups > 0 and live_groups * 10 <= last_groups * 7, "%s: fewer thread groups" % name)
	for batching in [false, true]:
		player_call_batching(batching)
		await timings(batching)
	player_call_batching(true)
	quit(1 if failures > 0 else 0)


var last_dispatches := 0
var last_groups := 0


func player_call_batching(enabled: bool) -> void:
	var probe: Variant = ClassDB.instantiate("LiberaFxEffect")
	probe.call("_test_set_gpu_batching", enabled)
	probe.free()


func make_player(file: String, most := 64) -> Variant:
	var bytes := FileAccess.get_file_as_bytes(file if file.is_absolute_path() else "res://" + file)
	if not check(not bytes.is_empty(), file + " is staged"):
		return null
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	# most children of one template (the defaults hold 32 and 4 MiB a template).
	var profile := FileAccess.open("user://gpu_children_smoke.lfxprofile", FileAccess.WRITE)
	profile.store_string("[limits]\nmaxActivePerTemplate = %d\nmemoryPerTemplateKiB = 262144\n" % most)
	profile.close()
	player.runtime_profile = "user://gpu_children_smoke.lfxprofile"
	var result: int = player._play_package(bytes)
	if not check(result == 0, "%s plays (result %d %s)" % [file, result, player.get_gpu_error()]):
		return null
	return player


func set_live_only(enabled: bool) -> void:
	var probe: Variant = ClassDB.instantiate("LiberaFxEffect")
	probe.call("_test_set_gpu_live_only", enabled)
	probe.free()


# 16 children fired at once, frames of 1/60 s by hand: every GPU system's particle state.
func stepped_state(batching: bool, file := "gpu-children.lfxp", frames := 90, live_only := true) -> Array:
	player_call_batching(batching)
	set_live_only(live_only)
	var player: Variant = make_player(file)
	var states := []
	if player == null:
		return states
	player.set_process_internal(false)
	check(player._advance(1.0 / 60.0) == 0, "first frame")
	for child in 16:
		check(player.send_signal("Child", Vector3(child % 8 * 2.0, 0, -(child / 8) * 2.0)) == 0, "Child %d fires" % child)
	player.call("_test_gpu_dispatch_counts")
	for frame in frames:
		if not check(player._advance(1.0 / 60.0) == 0, "frame %d: %s" % [frame, player.get_gpu_error()]):
			break
	var counts: Dictionary = player.call("_test_gpu_dispatch_counts")
	last_dispatches = int(counts.dispatches)
	last_groups = int(counts.groups)
	set_live_only(true)
	for index in 64:
		var read: Dictionary = player.call("_test_read_gpu_particles", index)
		if int(read.result) != 0:
			break
		states.append(read.state)
	player.queue_free()
	await process_frame
	return states


# Per case ("<package>=<children>"; 0 children: the package as it plays), once the population is steady (LIBERAFX_GPU_LIVE_WARMUP
# frames of 1/60 s): LIVE_ROUNDS rounds of every mode of LIBERAFX_GPU_LIVE_MODES in turn, every second round backwards.
# spawn = the shipped way (Spawn over its range), full = every slot. The line: ms per frame (median), thread groups of the
# simulation, the players' ms on the main thread.
func live_timings(cases: String) -> void:
	if not check(ClassDB.class_has_method("LiberaFxEffect", "_test_set_gpu_live_only"),
			"no timings: this GDExtension is built without LIBERAFX_GODOT_TEST_HOOKS"):
		return
	var modes := OS.get_environment("LIBERAFX_GPU_LIVE_MODES").split(",", false)
	if modes.is_empty():
		modes = PackedStringArray(["full", "spawn"])
	var warmup := maxi(int(OS.get_environment("LIBERAFX_GPU_LIVE_WARMUP")), WARMUP)
	var frames := int(OS.get_environment("LIBERAFX_GPU_LIVE_FRAMES")) # of a round
	if frames == 0:
		frames = LIVE_FRAMES
	for item in cases.split(";", false):
		var file: String = item.get_slice("=", 0)
		var count := int(item.get_slice("=", 1))
		var player: Variant = make_player(file, maxi(64, count))
		if player == null:
			return
		var children := 0
		while children < count:
			for burst in mini(8, count - children):
				check(player.send_signal("Child", Vector3(children % 8 * 2.0, 0, -(children / 8) * 2.0)) == 0, "Child %d fires" % children)
				children += 1
			await process_frame
		var settled := Time.get_ticks_msec() + warmup * 1000 / 60 # real time: the frames are as short as they can be
		while Time.get_ticks_msec() < settled:
			await process_frame
		for turn in LIVE_ROUNDS * modes.size():
			var round: int = turn / modes.size()
			var at: int = turn % modes.size()
			var mode: String = modes[at if round % 2 == 0 else modes.size() - 1 - at]
			set_live_only(mode != "full")
			for frame in 10:
				await process_frame
			player.call("_test_gpu_dispatch_counts")
			player.call("_test_span_times")
			var times := PackedInt64Array()
			var last := Time.get_ticks_usec()
			for frame in frames:
				await process_frame
				var now := Time.get_ticks_usec()
				times.append(now - last)
				last = now
			var counts: Dictionary = player.call("_test_gpu_dispatch_counts")
			var spans: Dictionary = player.call("_test_span_times")
			check(int(counts.groups) > 0, file + " simulates on the GPU")
			times.sort()
			print("GPU-LIVE|%s|%d|%s|%d|%.4f|%.1f|%.4f" % [file.get_file().get_basename(), count, mode, round,
				times[frames / 2] / 1000.0, float(counts.groups) / frames,
				(float(spans.process) + float(spans.queue) + float(spans.world) + float(spans.complete)) / frames])
		check(player.get_gpu_error().is_empty(), "%s: %s" % [file, player.get_gpu_error()])
		set_live_only(true)
		player.queue_free()
		await process_frame


func timings(batching: bool) -> void:
	var warmup := WARMUP if timed else 4
	var frames := 120 if timed else 4
	for file in ["gpu-children.lfxp", "gpu-children-sparse.lfxp"]:
		var player: Variant = make_player(file)
		if player == null:
			return
		var children := 0
		# Sparse: 60, not 64, children: 64 x 16,384 slots is over Godot's active GPU capacity (1,000,000 particles).
		for count in ([1, 4, 16, 60] if file.contains("sparse") else [1, 4, 16, 64]):
			while children < count:
				# At most 8 new instances a frame (the game's hits arrive over frames, too).
				for burst in mini(8, count - children):
					var fired: int = player.send_signal("Child", Vector3(children % 8 * 2.0, 0, -(children / 8) * 2.0))
					check(fired == 0, "Child %d fires (result %d)" % [children, fired])
					children += 1
				await process_frame
			for frame in warmup:
				await process_frame
			player.call("_test_gpu_dispatch_counts")
			var start := Time.get_ticks_usec()
			for frame in frames:
				await process_frame
			var ms := "%.3f ms per frame" % ((Time.get_ticks_usec() - start) / 1000.0 / frames) if timed else "not timed"
			var counts: Dictionary = player.call("_test_gpu_dispatch_counts")
			print("gpu_children_smoke: %s, %s, %d children, per frame %.1f compute lists, %.1f simulation dispatches, %.1f uploads; %s" %
				["batched" if batching else "unbatched", file, count, float(counts.lists) / frames, float(counts.dispatches) / frames, float(counts.uploads) / frames, ms])
			# Unbatched: one update dispatch per child and frame at least; batched: one per frame at least.
			var least: int = count * frames if not batching or count == 1 else frames
			check(int(counts.dispatches) >= least, "%d children simulate on the GPU (%d dispatches)" % [count, int(counts.dispatches)])
		player.queue_free()
		await process_frame
