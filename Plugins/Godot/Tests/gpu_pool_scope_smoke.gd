extends SceneTree

# #278 (docs/design/gpu-children.md §8): the shared GPU particle pools. Many players of one package
# (gpu-children-small.lfxp: 256 particles a child; gpu-children.lfxp: 4,096) each start 1 / 4 / 16 children, every player
# advanced by hand at 1/60 s a frame:
# - unbatched: every system has buffers of its own and dispatches alone (_test_set_gpu_batching(false));
# - pooled: every batchable system lives in the pool of its program content, and one world scope a frame (what the shared
#   effect world opens, here _test_begin/_end_gpu_world_batch) steps each pool chunk once per kernel across the players.
# Per frame: compute lists, simulation dispatches, uploads, the shared pools' bytes and slots, and the wall-clock ms (only
# with run-godot-smokes.py --timings, LIBERAFX_SMOKE_TIMINGS=1). Correctness: 16 players x 4 children hold the same particle bytes both ways. Hold: a
# player made and freed every frame for 2 s creates no pool chunk after the first frame, and the emptied chunk goes after
# the 2 s hold.
const FRAMES := 60
const WARMUP := 130
const MODES := ["unbatched", "pooled"]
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
	probe = ClassDB.instantiate("LiberaFxEffect")
	var profile := FileAccess.open("user://gpu_pool_scope_smoke.lfxprofile", FileAccess.WRITE)
	profile.store_string("[limits]\nmaxActivePerTemplate = 64\nmemoryPerTemplateKiB = 262144\n")
	profile.close()
	await equality()
	await fixed_steps()
	await hold()
	if OS.get_environment("LIBERAFX_SMOKE_TIMINGS") == "1":
		for item in [["gpu-children.lfxp", 1], ["gpu-children.lfxp", 16], ["gpu-children-small.lfxp", 1],
				["gpu-children-small.lfxp", 16], ["gpu-children-small.lfxp", 100], ["gpu-children-small.lfxp", 500],
				["gpu-children-sparse.lfxp", 1]]:
			if OS.get_environment("LIBERAFX_POOL_SCOPE_FILE") not in ["", item[0]]:
				continue
			for mode in 2:
				await timings(item[0], item[1], mode)
	set_mode(1)
	probe.free()
	quit(1 if failures > 0 else 0)


func set_mode(mode: int) -> void:
	probe.call("_test_set_gpu_batching", mode != 0)


func make_players(file: String, count: int) -> Array:
	var bytes := FileAccess.get_file_as_bytes("res://" + file)
	var players := []
	if not check(not bytes.is_empty(), file + " is staged"):
		return players
	for index in count:
		var holder := Node3D.new() # the player is a Node; its owner sits at the holder
		holder.position = Vector3(index % 25 * 20.0, 0, -(index / 25) * 20.0)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		player.runtime_profile = "user://gpu_pool_scope_smoke.lfxprofile"
		if not check(player._play_package(bytes) == 0, "%s plays (player %d)" % [file, index]):
			break
		player.set_process_internal(false)
		players.append(player)
	return players


func frame(players: Array, mode: int, seconds := 1.0 / 60.0) -> bool:
	if mode == 1:
		probe.call("_test_begin_gpu_world_batch")
	var ok := true
	for player in players:
		if player._advance(seconds) != 0:
			ok = check(false, "advance: %s" % player.get_gpu_error()) and ok
	if mode == 1:
		ok = check(int(probe.call("_test_end_gpu_world_batch")) == 0, "world batch") and ok
	return ok


func fire(players: Array, from: int, to: int, mode: int) -> void:
	var child := from
	while child < to:
		for burst in mini(8, to - child):
			for player in players:
				var at: Vector3 = player.get_parent().position + Vector3(child % 8 * 2.0, 0, -(child / 8) * 2.0)
				check(player.send_signal("Child", at) == 0, "Child %d fires" % child)
			child += 1
		frame(players, mode)
		await process_frame


func free_players(players: Array, mode: int) -> void:
	if mode == 1:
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
	if mode == 1:
		pooled_memory = probe.call("_test_gpu_batch_memory")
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
var pooled_memory := {}


func equality() -> void:
	var states := []
	var dispatches := []
	for mode in 2:
		states.append(await stepped_state(mode))
		dispatches.append(last_dispatches)
	print("gpu_pool_scope_smoke: 16 effects x 4 children, 90 frames: %d simulation dispatches unbatched, %d pooled; shared pools %s" %
		[dispatches[0], dispatches[1], str(pooled_memory)])
	for mode in 2:
		check(states[mode].size() == 64, "%s: 64 systems read (%d)" % [MODES[mode], states[mode].size()])
	check(dispatches[1] < dispatches[0], "pooled takes fewer dispatches than unbatched")
	check(int(pooled_memory.get("used", 0)) >= 64 and int(pooled_memory.get("pools", 0)) * 16 <= int(pooled_memory.get("used", 0)),
		"the 64 children share pools across the players")
	for mode in [1]:
		if states[mode].size() == states[0].size():
			for index in states[0].size():
				if not check(states[mode][index] == states[0][index], "%s, system %d: the same particles as unbatched" % [MODES[mode], index]):
					break


# #574: who shares a step is Core's answer (gpu_batch::StepOrder). Eight players with a fixed step of 60 Hz, two steps in each
# frame of 1/30 s: every round is one batch, though each system copies its particles before its last step and mixes them after it.
func fixed_steps() -> void:
	var states := []
	var dispatches := []
	for mode in 2:
		set_mode(mode)
		var players := make_players("fixed-step.lfxp", 8)
		probe.call("_test_gpu_dispatch_counts")
		for index in 30:
			if not frame(players, mode, 1.0 / 30.0):
				break
		dispatches.append(int(probe.call("_test_gpu_dispatch_counts").dispatches))
		var state := []
		for player in players:
			var read: Dictionary = player.call("_test_read_gpu_particles", 0)
			if check(int(read.result) == 0, "fixed steps, %s: the particles are read" % MODES[mode]):
				state.append(read.state)
		await free_players(players, mode)
		state.sort()
		states.append(state)
	print("gpu_pool_scope_smoke: 8 effects with fixed steps, 30 frames of 2 steps: %d simulation dispatches unbatched, %d pooled" % dispatches)
	check(dispatches[1] > 0 and dispatches[1] * 4 <= dispatches[0], "players with fixed steps share their steps")
	check(states[0].size() == 8 and states[0] == states[1], "fixed steps: the same particles as unbatched")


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
		var submit := 0
		for index in FRAMES:
			var before := Time.get_ticks_usec()
			frame(players, mode)
			submit += Time.get_ticks_usec() - before
			await process_frame
		var ms := (Time.get_ticks_usec() - start) / 1000.0 / FRAMES
		var counts: Dictionary = probe.call("_test_gpu_dispatch_counts")
		var memory: Dictionary = probe.call("_test_gpu_batch_memory")
		print("gpu_pool_scope_smoke: %s, %d effects x %d children, %s: per frame %.1f compute lists, %.1f simulation dispatches, %.1f uploads; shared GPU pools %d (%d chunks), slots %d allocated / %d used, %.3f MiB (%.3f MiB used); %.3f ms advancing; %.3f ms per frame" %
			[file, effects, count, MODES[mode], float(counts.lists) / FRAMES, float(counts.dispatches) / FRAMES, float(counts.uploads) / FRAMES,
			int(memory.pools), int(memory.chunks), int(memory.slots), int(memory.used), int(memory.bytes) / 1048576.0, int(memory.used_bytes) / 1048576.0, submit / 1000.0 / FRAMES, ms])
		check(int(counts.dispatches) >= FRAMES, "%d x %d children simulate on the GPU" % [effects, count])
	await free_players(players, mode)


# A game that spawns and destroys the same effect every frame keeps its pool chunk; once nothing plays it goes after the hold.
func hold() -> void:
	set_mode(1)
	var bytes := FileAccess.get_file_as_bytes("res://gpu-children-small.lfxp")
	var first := -1
	var frames := 0
	var start := Time.get_ticks_msec()
	while Time.get_ticks_msec() - start < 2200 or frames < 120:
		var players := make_players("gpu-children-small.lfxp", 1)
		if players.is_empty():
			return
		check(players[0].send_signal("Child", Vector3.ZERO) == 0, "Child fires")
		frame(players, 1)
		await free_players(players, 1)
		if frames == 0:
			first = int(probe.call("_test_gpu_batch_memory").allocations)
		frames += 1
	var memory: Dictionary = probe.call("_test_gpu_batch_memory")
	print("gpu_pool_scope_smoke: %d spawn/destroy frames: %d chunk allocations after the first frame, %d at the end; %d pools held" %
		[frames, first, int(memory.allocations), int(memory.pools)])
	check(first > 0, "the first frame creates a pool chunk")
	check(int(memory.allocations) == first, "no chunk is created again while the effect comes and goes")
	var idle := Time.get_ticks_msec()
	while Time.get_ticks_msec() - idle < 3500:
		probe.call("_test_trim_gpu_pools")
		await process_frame
	memory = probe.call("_test_gpu_batch_memory")
	check(int(memory.pools) == 0 and int(memory.bytes) == 0, "the empty pool is freed after the hold (%s)" % str(memory))
