extends SceneTree

# #278 (docs/design/gpu-children.md §8.3): the GPU children pool scope, measured before stage 2 is built. Many players of
# one package (gpu-children-small.lfxp: 256 particles a child; gpu-children.lfxp: 4,096) each start 1 / 4 / 16 children,
# every player advanced by hand at 1/60 s a frame:
# - unbatched: every system on its own dispatches (_test_set_gpu_batching(false));
# - A: one pool per player and template (#274 stage 1);
# - B (prototype): one pool per template across the players, one world scope a frame (_test_begin/_end_gpu_world_batch).
# Per frame: compute lists, simulation dispatches, uploads, the pools' bytes and slots, and the wall-clock ms (only from a
# run under the measure lock). Correctness: 16 players x 4 children hold the same particle bytes in all three.
const FRAMES := 60
const WARMUP := 130
const MODES := ["unbatched", "A within effect", "B across effects"]
var failures := 0
var probe: Variant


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
	probe = ClassDB.instantiate("LiberaEffectPlayer")
	var profile := FileAccess.open("user://gpu_pool_scope_smoke.lfxprofile", FileAccess.WRITE)
	profile.store_string("[limits]\nmaxActivePerTemplate = 64\nmemoryPerTemplateKiB = 262144\n")
	profile.close()
	await equality()
	if OS.get_environment("LIBERAFX_POOL_SCOPE_TIMINGS") != "0":
		for item in [["gpu-children.lfxp", 1], ["gpu-children.lfxp", 16], ["gpu-children-small.lfxp", 1],
				["gpu-children-small.lfxp", 16], ["gpu-children-small.lfxp", 100], ["gpu-children-small.lfxp", 500]]:
			for mode in 3:
				await timings(item[0], item[1], mode)
	set_mode(1)
	probe.free()
	quit(1 if failures > 0 else 0)


func set_mode(mode: int) -> void:
	probe.call("_test_set_gpu_batching", mode != 0)
	probe.call("_test_set_gpu_batch_across", mode == 2)


func make_players(file: String, count: int) -> Array:
	var bytes := FileAccess.get_file_as_bytes("res://" + file)
	var players := []
	if not check(not bytes.is_empty(), file + " is staged"):
		return players
	for index in count:
		var holder := Node3D.new() # the player is a Node; its owner sits at the holder
		holder.position = Vector3(index % 25 * 20.0, 0, -(index / 25) * 20.0)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
		holder.add_child(player)
		player.runtime_profile = "user://gpu_pool_scope_smoke.lfxprofile"
		if not check(player.play_package(bytes) == 0, "%s plays (player %d)" % [file, index]):
			break
		player.set_process(false)
		players.append(player)
	return players


func frame(players: Array, mode: int) -> bool:
	if mode == 2:
		probe.call("_test_begin_gpu_world_batch")
	var ok := true
	for player in players:
		if player.advance(1.0 / 60.0) != 0:
			ok = check(false, "advance: %s" % player.get_gpu_error()) and ok
	if mode == 2:
		ok = check(int(probe.call("_test_end_gpu_world_batch")) == 0, "world batch") and ok
	return ok


func fire(players: Array, from: int, to: int, mode: int) -> void:
	var child := from
	while child < to:
		for burst in mini(8, to - child):
			for player in players:
				var at: Vector3 = player.get_parent().position + Vector3(child % 8 * 2.0, 0, -(child / 8) * 2.0)
				check(player.fire_game_signal_at("Child", at) == 0, "Child %d fires" % child)
			child += 1
		frame(players, mode)
		await process_frame


func free_players(players: Array, mode: int) -> void:
	if mode == 2:
		probe.call("_test_release_gpu_world_batch") # before the players whose queue it runs on
	for player in players:
		player.get_parent().queue_free()
	await process_frame


# 16 players x 4 children, 90 frames: every GPU system's particle state, sorted (the systems differ by position).
func stepped_state(mode: int) -> Array:
	set_mode(mode)
	var players := make_players("gpu-children.lfxp", 16)
	var states := []
	frame(players, mode)
	await fire(players, 0, 4, mode)
	probe.call("_test_gpu_dispatch_counts")
	for index in 90:
		if not frame(players, mode):
			break
	last_dispatches = int(probe.call("_test_gpu_dispatch_counts").dispatches)
	for player in players:
		for index in 64:
			var read: Dictionary = player.call("_test_read_gpu_particles", index)
			if int(read.result) != 0:
				break
			states.append(read.state)
	await free_players(players, mode)
	states.sort()
	return states


var last_dispatches := 0


func equality() -> void:
	var states := []
	var dispatches := []
	for mode in 3:
		states.append(await stepped_state(mode))
		dispatches.append(last_dispatches)
	print("gpu_pool_scope_smoke: 16 effects x 4 children, 90 frames: %d simulation dispatches unbatched, %d A within effect, %d B across effects" % dispatches)
	for mode in 3:
		check(states[mode].size() == 64, "%s: 64 systems read (%d)" % [MODES[mode], states[mode].size()])
	check(dispatches[1] < dispatches[0] and dispatches[2] < dispatches[1], "B takes fewer dispatches than A, A fewer than unbatched")
	for mode in [1, 2]:
		if states[mode].size() == states[0].size():
			for index in states[0].size():
				if not check(states[mode][index] == states[0][index], "%s, system %d: the same particles as unbatched" % [MODES[mode], index]):
					break


func timings(file: String, effects: int, mode: int) -> void:
	set_mode(mode)
	var players := make_players(file, effects)
	if players.size() != effects:
		await free_players(players, mode)
		return
	frame(players, mode)
	var children := 0
	for count in [1, 4, 16]:
		await fire(players, children, count, mode)
		children = count
		for index in WARMUP:
			frame(players, mode)
			await process_frame
		probe.call("_test_gpu_dispatch_counts")
		var start := Time.get_ticks_usec()
		for index in FRAMES:
			frame(players, mode)
			await process_frame
		var ms := (Time.get_ticks_usec() - start) / 1000.0 / FRAMES
		var counts: Dictionary = probe.call("_test_gpu_dispatch_counts")
		var bytes := 0
		var pools := 0
		var slots := 0
		var used := 0
		var memories := [probe.call("_test_gpu_batch_memory", true)] if mode == 2 else players.map(func(player): return player.call("_test_gpu_batch_memory", false))
		for memory in memories:
			bytes += int(memory.get("bytes", 0))
			pools += int(memory.get("pools", 0))
			slots += int(memory.get("slots", 0))
			used += int(memory.get("used", 0))
		print("gpu_pool_scope_smoke: %s, %d effects x %d children, %s: per frame %.1f compute lists, %.1f simulation dispatches, %.1f uploads; pools %d, slots %d allocated / %d stepped, %.3f MiB pool storage; %.3f ms per frame" %
			[file, effects, count, MODES[mode], float(counts.lists) / FRAMES, float(counts.dispatches) / FRAMES, float(counts.uploads) / FRAMES,
			pools, slots, used, bytes / 1048576.0, ms])
		check(int(counts.dispatches) >= FRAMES, "%d x %d children simulate on the GPU" % [effects, count])
	await free_players(players, mode)
