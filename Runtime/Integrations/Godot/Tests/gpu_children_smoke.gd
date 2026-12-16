extends SceneTree

# #274 (docs/design/gpu-children.md): many instances of one Spawnable template that holds a GPU Particle.
# gpu-children.lfxp of CommentImageSmokeTests --draw-order-fixtures <dir> (DrawOrderTests.GpuChildren.cs) starts one
# more instance of "Child" at the position of every firing of the valued signal "Child" (gpu-children-sparse.lfxp: 16,384
# particles a child, about 100 alive). With 1, 4, 16 and 64 children (sparse: 60):
# the compute lists, simulation dispatches and uploads per frame (test hooks) and the wall-clock ms per frame (steady
# state after the 2 s particle life), each with the systems of one template batched (one pool, one dispatch per kernel) and
# unbatched (_test_set_gpu_batching(false)). The milliseconds count only from a run under the measure lock.
# Correctness: 16 children stepped by hand at 1/60 s for 90 frames hold the same particle bytes batched and unbatched, and
# the batched run takes fewer simulation dispatches.
const FRAMES := 120
const WARMUP := 150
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
	var batched_state: Array = await stepped_state(true)
	var batched_dispatches: int = last_dispatches
	var single_state: Array = await stepped_state(false)
	var single_dispatches: int = last_dispatches
	print("gpu_children_smoke: 16 children, 90 frames: %d simulation dispatches unbatched, %d batched" % [single_dispatches, batched_dispatches])
	if check(batched_state.size() == single_state.size() and batched_state.size() >= 16, "16 GPU systems read back (%d, %d)" % [batched_state.size(), single_state.size()]):
		for index in batched_state.size():
			check(batched_state[index] == single_state[index], "system %d: batched particles equal unbatched" % index)
	check(batched_dispatches < single_dispatches, "batching takes fewer dispatches")
	for batching in [false, true]:
		player_call_batching(batching)
		await timings(batching)
	player_call_batching(true)
	quit(1 if failures > 0 else 0)


var last_dispatches := 0


func player_call_batching(enabled: bool) -> void:
	var probe: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	probe.call("_test_set_gpu_batching", enabled)
	probe.free()


func make_player(file: String) -> Variant:
	var bytes := FileAccess.get_file_as_bytes("res://" + file)
	if not check(not bytes.is_empty(), file + " is staged"):
		return null
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	# 64 children of one template (the defaults hold 32 and 4 MiB a template).
	var profile := FileAccess.open("user://gpu_children_smoke.lfxprofile", FileAccess.WRITE)
	profile.store_string("[limits]\nmaxActivePerTemplate = 64\nmemoryPerTemplateKiB = 262144\n")
	profile.close()
	player.runtime_profile = "user://gpu_children_smoke.lfxprofile"
	if not check(player.play_package(bytes) == 0, file + " plays"):
		return null
	return player


# 16 children fired at once, 90 frames of 1/60 s by hand: every GPU system's particle state.
func stepped_state(batching: bool) -> Array:
	player_call_batching(batching)
	var player: Variant = make_player("gpu-children.lfxp")
	var states := []
	if player == null:
		return states
	player.set_process(false)
	check(player.advance(1.0 / 60.0) == 0, "first frame")
	for child in 16:
		check(player.fire_game_signal_at("Child", Vector3(child % 8 * 2.0, 0, -(child / 8) * 2.0)) == 0, "Child %d fires" % child)
	player.call("_test_gpu_dispatch_counts")
	for frame in 90:
		if not check(player.advance(1.0 / 60.0) == 0, "frame %d: %s" % [frame, player.get_gpu_error()]):
			break
	last_dispatches = int(player.call("_test_gpu_dispatch_counts").dispatches)
	for index in 64:
		var read: Dictionary = player.call("_test_read_gpu_particles", index)
		if int(read.result) != 0:
			break
		states.append(read.state)
	player.queue_free()
	await process_frame
	return states


func timings(batching: bool) -> void:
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
					var fired: int = player.fire_game_signal_at("Child", Vector3(children % 8 * 2.0, 0, -(children / 8) * 2.0))
					check(fired == 0, "Child %d fires (result %d)" % [children, fired])
					children += 1
				await process_frame
			for frame in WARMUP:
				await process_frame
			player.call("_test_gpu_dispatch_counts")
			var start := Time.get_ticks_usec()
			for frame in FRAMES:
				await process_frame
			var ms := (Time.get_ticks_usec() - start) / 1000.0 / FRAMES
			var counts: Dictionary = player.call("_test_gpu_dispatch_counts")
			print("gpu_children_smoke: %s, %s, %d children, per frame %.1f compute lists, %.1f simulation dispatches, %.1f uploads; %.3f ms per frame" %
				["batched" if batching else "unbatched", file, count, float(counts.lists) / FRAMES, float(counts.dispatches) / FRAMES, float(counts.uploads) / FRAMES, ms])
			# Unbatched: one update dispatch per child and frame at least; batched: one per frame at least.
			var least: int = count * FRAMES if not batching or count == 1 else FRAMES
			check(int(counts.dispatches) >= least, "%d children simulate on the GPU (%d dispatches)" % [count, int(counts.dispatches)])
		player.queue_free()
		await process_frame
