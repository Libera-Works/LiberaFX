extends SceneTree

# #257 (docs/site/emit-without-new-effects.md): launchers that wait for signals cost close to nothing. N players of
# ElementHits.lfxp (batch fixtures; End automatically when idle off) play with nothing alive; the wall-clock time of a frame
# (headless, so mostly the scene's processing) is measured with 0, 100 and 1000 of them (ms per frame, steady state after a warm-up). Checks: every
# launcher is still playing after the measured frames and takes a hit afterwards. The test hooks split each frame
# into the players' frame inputs, their queueing, the shared world's advance and the work after it.
const FRAMES := 120
const WARMUP := 30
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func process_ms(frames: int) -> float:
	for frame in WARMUP:
		await process_frame
	var start := Time.get_ticks_usec()
	for frame in frames:
		await process_frame
	return (Time.get_ticks_usec() - start) / 1000.0 / frames


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var bytes := FileAccess.get_file_as_bytes("res://ElementHits.lfxp")
	if not check(not bytes.is_empty(), "ElementHits.lfxp is staged"):
		quit(1)
		return
	var baseline := await process_ms(FRAMES)
	var players := []
	for count in [100, 1000]:
		while players.size() < count:
			var player: Variant = ClassDB.instantiate("LiberaFxEffect")
			root.add_child(player)
			if not check(player._play_package(bytes) == 0, "launcher %d plays" % players.size()):
				quit(1)
				return
			players.append(player)
		players[0].call("_test_span_times")
		var ms := await process_ms(FRAMES)
		var spans: Dictionary = players[0].call("_test_span_times")
		var frames := maxf(1.0, float(spans.get("frames", 0)))
		print("emit_idle_smoke: %d launchers, ms per frame: inputs %.3f, queue %.3f, world advance %.3f, after the advance %.3f (renderer hand-off %.3f)" %
			[count, float(spans.process) / frames, float(spans.queue) / frames, float(spans.world) / frames,
			float(spans.complete) / frames, float(spans.render) / frames])
		print("emit_idle_smoke: %d waiting launchers, nothing alive: %.3f ms per frame (%.3f without launchers, %.2f us per launcher)" %
			[count, ms, baseline, (ms - baseline) * 1000.0 / count])
	var playing := 0
	for player in players:
		if player.is_playing():
			playing += 1
	check(playing == players.size(), "every launcher still waits (%d of %d playing)" % [playing, players.size()])
	check(players[0].send_signal("HitFire", Vector3(1, 0, 0)) == 0, "a waiting launcher takes a hit")
	for frame in 3:
		await process_frame
	# Without a RenderingDevice (headless) sprites cannot be drawn: the hit then ends its launcher as Failed, and only that one.
	if RenderingServer.get_rendering_device() == null:
		var failed: int = ClassDB.class_get_integer_constant("LiberaFxEffect", "STATE_FAILED")
		check(players[0].get_state() == failed and players[1].is_playing(), "a hit that cannot be drawn: Failed, the others wait on")
	else:
		var stats: Dictionary = players[0].get_render_stats()
		check(int(stats.get("cpu_particles", 0)) > 0, "the hit plays")
	quit(1 if failures > 0 else 0)
