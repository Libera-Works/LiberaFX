extends SceneTree

# #265 draw batching (docs/design/draw-batching.md), timing: N players of one fountain template (1, 100 and 500 players;
# engine-fountain-sim-1 with about one live particle each, engine-fountain-sim-1k with about a thousand), stepped together
# at 1/60 s (advance_together: the shared world, its completion and the batch build), with draw batching on and off,
# alternating, three rounds. Wall-clock ms per frame (vsync off: the frame's CPU and GPU work, as the game sees it) and
# the advance_together call (simulation, completions, the batch build). The milliseconds count only from a run under the
# measure lock; outside it the smoke checks only that every case draws and batches as expected.
# #300: engine-fountain-scroll-1k, whose material scrolls with the local time, each player at its own speed; there off and
# on are the time in the material (a batch per age) and in the particles, with draw batching on in both.
const WARMUP := 60
const FRAMES := 120
const ROUNDS := 3
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func make_players(file: String, count: int) -> Array:
	var bytes := FileAccess.get_file_as_bytes("res://%s" % file)
	if not check(not bytes.is_empty(), "%s: fixture is missing" % file):
		return []
	var players: Array = []
	var side := int(ceil(sqrt(float(count))))
	for index in count:
		var holder := Node3D.new()
		# A grid in front of the camera, 1.5 units apart.
		holder.position = Vector3((index % side - side / 2.0) * 1.5, 0, -(index / side) * 1.5)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		if not check(player._play_package(bytes) == 0, "%s: plays" % file):
			return []
		player.set_process_internal(false) # after play_package: only advance_together steps
		if file.contains("scroll"):
			player.set_time_scale(0.75 + 0.5 * index / count)
		players.append(player)
	return players


func free_players(players: Array) -> void:
	for player in players:
		player.stop()
		player.get_parent().queue_free()
	await process_frame
	await process_frame


# Mean wall-clock ms per frame and ms in advance_together over FRAMES frames after WARMUP.
func measure(players: Array, batching: bool, scroll: bool) -> Dictionary:
	players[0]._test_set_draw_batching(batching or scroll)
	players[0]._test_set_time_per_particle(batching or not scroll)
	var others: Array = players.slice(1)
	for frame in WARMUP:
		players[0]._advance_together(others, 1.0 / 60.0)
		await process_frame
	var advance := 0
	var start := Time.get_ticks_usec()
	for frame in FRAMES:
		var before := Time.get_ticks_usec()
		players[0]._advance_together(others, 1.0 / 60.0)
		advance += Time.get_ticks_usec() - before
		await process_frame
	var frame_ms := (Time.get_ticks_usec() - start) / 1000.0 / FRAMES
	var state: Dictionary = players[0]._test_draw_batching()
	return {"frame": frame_ms, "advance": advance / 1000.0 / FRAMES, "batches": int(state.get("batches", 0)),
		"members": int(state.get("members", 0))}


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	if RenderingServer.get_rendering_device() == null:
		print("PASS: draw batching timing (Compatibility: nothing batches, nothing to time)")
		quit(0)
		return
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.look_at_from_position(Vector3(0, 20, 30), Vector3(0, 0, -15))
	camera.make_current()
	for file in ["engine-fountain-sim-1.lfxp", "engine-fountain-sim-1k.lfxp", "engine-fountain-scroll-1k.lfxp"]:
		var scroll: bool = file.contains("scroll")
		for count in [100, 200] if scroll else [1, 100, 500]:
			var players := make_players(file, count)
			if players.is_empty():
				quit(1)
				return
			var sums := {false: [0.0, 0.0], true: [0.0, 0.0]}
			var batched := {}
			# Two unmeasured runs first (off, then on): the players reach their steady particle count (fresh players
			# have fewer particles, which made the first measured run fast) and the batch path its first build.
			await measure(players, false, scroll)
			await measure(players, true, scroll)
			# Each round's frame ms change with batching (on vs off, %): whether the rounds straddle zero shows noise.
			var rounds := {false: 0.0, true: 0.0}
			var spread := PackedStringArray()
			for round in ROUNDS:
				# Alternating, the order swapped each round, so drift on the machine falls on both.
				for batching in ([false, true] if round % 2 == 0 else [true, false]):
					var result: Dictionary = await measure(players, batching, scroll)
					sums[batching][0] += result.frame
					sums[batching][1] += result.advance
					rounds[batching] = result.frame
					if batching:
						batched = result
				spread.append("%+.1f%%" % (100.0 * (rounds[true] - rounds[false]) / max(rounds[false], 0.000001)))
			var off: Array = sums[false]
			var on: Array = sums[true]
			print("draw_batching_timing: %s x %d: frame ms off %.3f on %.3f (rounds %s); advance_together ms off %.3f on %.3f; %d batches holding %d" %
				[file.get_basename(), count, off[0] / ROUNDS, on[0] / ROUNDS, " ".join(spread), off[1] / ROUNDS, on[1] / ROUNDS,
				int(batched.get("batches", 0)), int(batched.get("members", 0))])
			# About a thousand live particles each: every player draws, all in one batch. One live particle: a player
			# between particles draws nothing that frame, so only "one batch at most". A single player draws alone.
			if count == 1:
				check(int(batched.get("batches", 0)) == 0, "%s x 1: a player alone in its key draws itself (%s)" % [file, batched])
			elif file.contains("1k"):
				check(int(batched.get("members", 0)) == count, "%s x %d: every player in a batch (%s)" % [file, count, batched])
				check(int(batched.get("batches", 0)) == 1, "%s x %d: one batch (%s)" % [file, count, batched])
			else:
				check(int(batched.get("batches", 0)) <= 1, "%s x %d: one batch at most (%s)" % [file, count, batched])
			await free_players(players)
	players_reset()
	if failures == 0:
		print("PASS: draw batching timing")
	quit(0 if failures == 0 else 1)


func players_reset() -> void:
	var probe: Variant = ClassDB.instantiate("LiberaFxEffect")
	probe._test_set_draw_batching(true)
	probe._test_set_time_per_particle(true)
	probe.free()
