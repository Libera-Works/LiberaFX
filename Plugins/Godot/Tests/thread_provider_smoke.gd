extends SceneTree

# #251 (docs/design/thread-provider.md): LIBERA FX runs on Godot's WorkerThreadPool (form A), with the number of threads
# from Project Settings > Libera Fx > Threads > Lanes. 120 CPU Particle effects of four sizes advance 120 frames in one
# shared effect world on 1, 2 and 8 threads: every particle of every effect must be equal bit for bit. Then 100
# Fountain effects (1000 particles each) play on one thread and on the automatic number of threads, and 1,000 small effects
# from their own _process: a few frames. run-godot-smokes.py --timings (LIBERAFX_SMOKE_TIMINGS=1) times them, steady state.
# Fixtures: the native ctest's batch folder (CpuFountain-100/512/1000/10000 .lfxp and .id) next to this script.
# Requires LIBERAFX_GODOT_TEST_HOOKS (_test_read_cpu_particles).

const NAMES := ["CpuFountain-100", "CpuFountain-512", "CpuFountain-1000", "CpuFountain-10000"]
const SETTING := "libera_fx/threads/lanes"
var timings := OS.get_environment("LIBERAFX_SMOKE_TIMINGS") == "1"
var packages := []
var systems := []


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	for name in NAMES:
		var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % name)
		var id := FileAccess.get_file_as_bytes("res://%s.id" % name)
		if not check(not bytes.is_empty() and id.size() == 16, name + " fixture exists"):
			return
		packages.append(bytes)
		var hex := id.hex_encode()
		systems.append("%s-%s-%s-%s-%s" % [hex.substr(0, 8), hex.substr(8, 4), hex.substr(12, 4), hex.substr(16, 4), hex.substr(20, 12)])
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 5, 30)
	camera.make_current()
	var mixed := []
	for i in 120:
		mixed.append(3 if i % 60 == 7 else 2 if i % 15 == 3 else 1 if i % 4 == 1 else 0)
	var reference := []
	for lanes in [1, 1, 2, 8]: # one thread twice: the comparison itself is deterministic
		var result: Dictionary = await play(mixed, lanes, 120, true)
		if result.is_empty():
			return
		print("thread_provider_smoke: 120 mixed effects x 120 frames on %d thread(s): world advance %.3f ms per frame, %d lanes used" %
			[lanes, result["advance_ms"], result["lanes"]])
		if reference.is_empty():
			reference = result["digests"]
			continue
		for i in mixed.size():
			if not check(result["digests"][i] == reference[i], "Effect %d on %d threads equals one thread" % [i, lanes]):
				return
	var fountains := []
	for i in 100:
		fountains.append(2)
	# Steady state (#256): 180 frames (the fountain's 3 s lifetime) fill the effects, the next 150 are timed.
	for lanes in [1, 0]:
		if timings:
			await play(fountains, lanes, 30, false)
		var timed: Dictionary = await play(fountains, lanes, 150 if timings else 4, false, 180 if timings else 0)
		if timed.is_empty():
			return
		if not timings:
			print("thread_provider_smoke: 100 Fountain effects play, not timed (%d lanes used)" % timed["lanes"])
			continue
		print("thread_provider_smoke: timing, 100 Fountain effects, %s: world advance %.3f ms per frame, advance_together call %.3f ms per frame" %
			["one thread" if lanes == 1 else "automatic threads", timed["advance_ms"], timed["process_ms"]])
	# #256: 1,000 small effects queued by their own _process into the shared world (the queue's duplicate check is a
	# stamp per player, not a search of the pending list). Time = Godot's process time per frame, steady state.
	var crowd := []
	for i in 1000:
		crowd.append(0)
	var queued: Dictionary = await play_queued(crowd, 180 if timings else 2, 150 if timings else 2)
	if queued.is_empty():
		return
	print("thread_provider_smoke: %s1000 small effects queued by _process, automatic threads: %s, %d effects advanced together" %
		["timing, " if timings else "", "process %.3f ms per frame" % queued["process_ms"] if timings else "not timed", queued["effects"]])
	print("thread_provider_smoke: passed")
	quit(0)


# Plays the effects in a new shared world (created with the current lane setting) for `frames` frames.
func play(kinds: Array, lanes: int, frames: int, digest: bool, warmup: int = 0) -> Dictionary:
	ProjectSettings.set_setting(SETTING, lanes)
	var old := root.get_node_or_null("__LiberaFxSharedWorld")
	if old:
		old.free()
	var players := []
	for i in kinds.size():
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		root.add_child(player)
		if not check(player._play_package(packages[kinds[i]]) == 0, "Play effect %d" % i):
			return {}
		# Stepped by this script with exact 1/60 s steps (the frame's own delta varies at the start of a run).
		player.set_process_internal(false)
		players.append(player)
	var advance := 0.0
	var process := 0.0
	var used := 0
	var others := players.slice(1)
	for frame in warmup + frames:
		var start := Time.get_ticks_usec()
		if not check(players[0]._advance_together(others, 1.0 / 60.0) == 0, "Advance together"):
			return {}
		if frame >= warmup:
			process += (Time.get_ticks_usec() - start) / 1000.0
			var stats: Dictionary = players[0].get_render_stats()
			advance += float(stats.get("simulation_world_advance_ms", 0.0))
			used = int(stats.get("simulation_workers", 0))
		await process_frame
	var digests := []
	if digest:
		for i in players.size():
			var values: PackedFloat64Array = players[i].call("_test_read_cpu_particles", systems[kinds[i]])
			if not check(not values.is_empty(), "Effect %d has particles to compare" % i):
				return {}
			digests.append(values.to_byte_array().hex_encode().md5_text() + ":" + str(values.size()))
	for player in players:
		player.queue_free()
	await process_frame
	return {"digests": digests, "advance_ms": advance / frames, "process_ms": process / frames, "lanes": used}


# Plays the effects with their own _process (each queues into the shared world) and averages the process time.
func play_queued(kinds: Array, warmup: int, frames: int) -> Dictionary:
	ProjectSettings.set_setting(SETTING, 0)
	var old := root.get_node_or_null("__LiberaFxSharedWorld")
	if old:
		old.free()
	var players := []
	for i in kinds.size():
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		root.add_child(player)
		if not check(player._play_package(packages[kinds[i]]) == 0, "Play queued effect %d" % i):
			return {}
		players.append(player)
	for frame in warmup:
		await process_frame
	var process := 0.0
	for frame in frames:
		await process_frame
		process += Performance.get_monitor(Performance.TIME_PROCESS) * 1000.0
	var stats: Dictionary = players[0].get_render_stats()
	var effects := int(stats.get("simulation_shared_frame_effects", 0))
	for player in players:
		player.queue_free()
	await process_frame
	return {"process_ms": process / frames, "effects": effects}


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
