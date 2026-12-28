extends SceneTree

# #290 (docs/design/game-api.md §2.6): what a handler of the effect's events may do: free the effect, restart it, force an
# instance; when the events come (with a completed advance, never inside the game's own call); a call from another thread.
# Fixtures: StartSignal.lfxp (On Start -> Output Signal "born"), StartSignalOver.lfxp (the same, over with it),
# ManyStartSignals.lfxp (150 of them), RootGameIo.lfxp (Input Signal "trigger" -> Output Signal "finished", Output Property "tint"), ScriptAction.lfxp ("trigger" -> "action.sample"), NestedReports.lfxp.

const PackageScript := preload("res://liberafx_package.gd")
const STEP := 1.0 / 60.0
const INVALID_ARGUMENT := 1
const BUSY := 5

var failures := 0
var heard: Array[String] = []


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	await start_signals()
	restarts_while_the_queue_is_full()
	restarts_after_a_force()
	await restarts_in_an_action()
	signals_in_an_action()
	await frees("signal_received", "RootGameIo")
	await frees("signal_received", "RootGameIo", 200)
	await frees("property_changed", "RootGameIo")
	await frees("action", "ScriptAction")
	await frees("action", "ScriptAction", 200)
	other_threads()
	if failures == 0:
		print("PASS: Godot game API handlers: free, restart and force in a handler, when events come, other threads")
	quit(1 if failures > 0 else 0)


# What the effect sends at time 0 does not arrive inside play, restart or autoplay.
func start_signals() -> void:
	var effect: Variant = effect_of("StartSignal")
	effect.signal_received.connect(func(event: RefCounted) -> void: heard.append(event.name))
	heard.clear()
	check(play(effect) and heard.is_empty(), "no handler runs inside play")
	step(effect)
	check(heard == ["born"], "the Signal of time 0 comes with the first advance: %s" % [heard])
	step(effect)
	check(heard == ["born"], "once")
	heard.clear()
	check(effect.restart() == 0 and heard.is_empty() and effect.stop() == 0 and play(effect), "restart, stop, play")
	step(effect)
	check(heard == ["born"], "the Signals of a stopped play are gone: %s" % [heard])
	effect.free()

	effect = effect_of("StartSignal")
	heard.clear()
	effect.signal_received.connect(func(event: RefCounted) -> void:
		heard.append(event.name)
		check(effect.restart() == 0, "a handler restarts on the Signal of time 0")
		effect.set_process_internal(false))
	check(play(effect), "play for the restarting handler")
	for count in [1, 2, 3]:
		step(effect)
		check(heard.size() == count and effect.is_playing(), "one restart for each advance, no recursion: %d" % heard.size())
	effect.free()

	over_at_once()
	await pauses_queued()

	effect = effect_of("ManyStartSignals")
	heard.clear()
	effect.signal_received.connect(func(event: RefCounted) -> void: heard.append(event.name))
	check(play(effect) and heard.is_empty(), "no handler runs inside play, also with a full queue")
	step(effect)
	check(heard.size() == 150 and is_equal_approx(effect.get_effect_time(), STEP), "all come with the first advance: %d" % heard.size())
	effect.free()

	effect = ClassDB.instantiate("LiberaFxEffect")
	effect.package = package_of("StartSignal")
	heard.clear()
	effect.signal_received.connect(func(event: RefCounted) -> void: heard.append(event.name))
	root.add_child(effect)
	check(effect.is_playing() and heard.is_empty(), "no handler runs inside autoplay")
	await process_frame
	await process_frame
	check(heard == ["born"], "it comes with the engine's first frame: %s" % [heard])
	effect.free()


# An effect that sends at time 0 and has nothing else to do. An idle effect lasts one step (root-as-spawnable.md): Playing until
# the next frame, which gives out the Signal and ends it. Ended by the game before that frame, it is Ending until then.
func over_at_once() -> void:
	for way: Array in [[false, false], [true, false], [false, true], [true, true]]:
		var together: bool = way[0]
		var finish: bool = way[1]
		var effect: Variant = effect_of("StartSignalOver")
		var states: Array[int] = []
		effect.signal_received.connect(func(event: RefCounted) -> void:
			check(event.name == "born", "the Signal: " + event.name)
			states.append(effect.get_state()))
		var ending: int = ClassDB.class_get_integer_constant("LiberaFxEffect", "STATE_ENDING")
		var finished: int = ClassDB.class_get_integer_constant("LiberaFxEffect", "STATE_FINISHED")
		var before: int = ending if finish else ClassDB.class_get_integer_constant("LiberaFxEffect", "STATE_PLAYING")
		check(play(effect) and (not finish or effect.finish(0.0) == 0), "play, and the end before the first frame: %s" % finish)
		check(states.is_empty() and effect.get_state() == before, "before the first frame: %d" % effect.get_state())
		check(effect.play() == 0 and effect.get_state() == before, "play again does nothing")
		effect.set_process_internal(false)
		if together:
			check(effect._advance_together([], STEP) == 0, "a shared advance")
		else:
			step(effect)
		check(states == [ending] and effect.get_state() == finished and not effect.is_playing(),
			"the Signal once, still Ending, then Finished (shared: %s): %s, %d" % [together, states, effect.get_state()])
		check(effect.finish(0.0) == 0 and effect.get_state() == finished, "finish of a finished effect does nothing")
		effect.free()


# Another node pauses the effect after its own step queued a frame for the shared world: that frame is dropped.
func pauses_queued() -> void:
	for pause: bool in [false, true]:
		var effect: Variant = effect_of("RootGameIo")
		if not play(effect):
			return
		step(effect)
		var time: float = effect.get_effect_time()
		await process_frame
		effect.notification(Node.NOTIFICATION_INTERNAL_PROCESS)
		check(effect.get_effect_time() == time, "the frame waits in the queue")
		effect.paused = pause
		await process_frame
		await process_frame
		check((effect.get_effect_time() == time) == pause, "paused %s: from %f to %f" % [pause, time, effect.get_effect_time()])
		effect.free()


# #376: more waiting events than a host advances with, so the handler runs before the advance.
func restarts_while_the_queue_is_full() -> void:
	var effect: Variant = effect_of("RootGameIo")
	heard.clear()
	effect.signal_received.connect(func(event: RefCounted) -> void:
		heard.append(event.name)
		if heard.size() == 1:
			check(effect.restart() == 0, "a handler restarts a full effect")
			effect.set_process_internal(false))
	if not play(effect):
		return
	for index in 200:
		check(effect.send_signal("trigger") == 0, "Signal %d" % index)
	step(effect)
	check(heard.size() == 1 and effect.is_playing() and effect.get_effect_time() == 0.0,
		"the new play goes on, the old one's Signals are gone: %d" % heard.size())
	check(effect.send_signal("trigger") == 0, "a Signal to the new play")
	step(effect)
	check(heard.size() == 2 and effect.is_playing(), "it answers: %d" % heard.size())
	effect.free()


# Instance ids start again with a new play: what was forced in the old one says nothing about the new one.
func restarts_after_a_force() -> void:
	var effect: Variant = effect_of("NestedReports")
	var hex := FileAccess.get_file_as_bytes("res://NestedReports.container").hex_encode()
	var outer := "%s-%s-%s-%s-%s" % [hex.substr(0, 8), hex.substr(8, 4), hex.substr(12, 4), hex.substr(16, 4), hex.substr(20, 12)]
	var inside := [false]
	heard.clear()
	effect.signal_received.connect(func(event: RefCounted) -> void:
		heard.append(event.name)
		if inside[0]:
			return
		inside[0] = true
		check(effect.force_terminate_child(outer, 1) == 0 and effect.restart() == 0, "force an instance, then restart")
		effect.set_process_internal(false)
		reports(effect, 1))
	if not play(effect):
		return
	reports(effect, 2)
	check(heard.size() == 3, "one report of the old play, both of the new one: %d" % heard.size())
	effect.free()


func reports(effect: Variant, instances: int) -> void:
	check(effect.set_property("Life", 10.0) == 0, "how long the instances live")
	step(effect)
	for index in instances:
		check(effect.send_signal("Go", index + 1.0) == 0, "an outer instance")
	step(effect)
	step(effect)
	check(effect.send_signal("Ping") == 0, "all report")
	step(effect)


# #574: the effect has given out its event when the action runs, so it takes a Signal there as anywhere.
func signals_in_an_action() -> void:
	var effect: Variant = effect_of("ScriptAction")
	var runs := [0]
	check(effect.bind_script_action("action.sample", func(_event: RefCounted) -> void:
		runs[0] += 1
		if runs[0] == 1:
			check(effect.send_signal("trigger") == 0, "a Signal inside an action")), "bind an action")
	if not play(effect):
		return
	check(effect.send_signal("trigger") == 0, "run the action")
	step(effect)
	check(runs[0] == 1, "once in this step: %d" % runs[0])
	step(effect)
	check(runs[0] == 2, "the Signal of the action runs it in the next one: %d" % runs[0])
	effect.free()


# #574: a restart inside a script action makes its start step in the call, as everywhere, and the next frame advances it.
func restarts_in_an_action() -> void:
	for engine: bool in [false, true]:
		var effect: Variant = effect_of("ScriptAction")
		check(effect.bind_script_action("action.sample", func(_event: RefCounted) -> void:
			check(effect.restart() == 0, "an action restarts")), "bind an action")
		if not play(effect):
			return
		check(effect.send_signal("trigger") == 0, "run the action")
		step(effect)
		effect.set_process_internal(false)
		check(advances(effect) == 1 and effect.is_playing() and effect.get_effect_time() == 0.0, "the start step: %d" % advances(effect))
		if engine:
			await process_frame
			effect.set_process_internal(true)
			await process_frame
			effect.set_process_internal(false)
		else:
			check(effect._advance_together([], STEP) == 0, "a shared advance")
		check(advances(effect) == 2, "the start step, then the frame (engine: %s): %d" % [engine, advances(effect)])
		effect.free()


# In engine frames. The debug engine refuses free() on an object that emits, so there its parent goes, which takes it along.
# More than 128 Signals: they are given out before the host can advance at all (#376).
func frees(kind: String, package_name: String, count := 3) -> void:
	var holder := Node3D.new()
	root.add_child(holder)
	var effect: Variant = effect_of(package_name, holder)
	var calls: Array[int] = []
	if kind == "action":
		check(effect.bind_script_action("action.sample", func(_event: RefCounted) -> void:
			calls.append(1)
			effect.free(), "reply"), "bind an action that frees")
	else:
		effect.connect(kind, func(_event: RefCounted) -> void:
			calls.append(1)
			holder.free())
	check(effect.play() == 0, "play for " + kind)
	for index in count:
		check(effect.send_signal("trigger") == 0, "a Signal for " + kind)
	for frame in 3:
		await process_frame
	check(calls.size() == 1 and not is_instance_valid(effect), "a handler of %s frees the effect, %d Signals: %d calls" % [kind, count, calls.size()])
	if is_instance_valid(holder):
		holder.free()


func other_threads() -> void:
	var effect: Variant = effect_of("RootGameIo")
	if not play(effect):
		return
	step(effect)
	var generation: int = effect.get_playback_generation()
	var time: float = effect.get_effect_time()
	var thread := Thread.new()
	thread.start(func() -> Array:
		return [effect.play(), effect.restart(), effect.stop(), effect.finish(), effect.send_signal("trigger"),
			effect.set_property("position", Vector3.ONE), effect.clear_property("position"), effect.set_time_scale(2.0),
			effect.prewarm(), effect._advance(STEP)])
	var results: Array = thread.wait_to_finish()
	check(results.all(func(result: int) -> bool: return result == BUSY), "every call from another thread is Busy: %s" % [results])
	check(effect.is_playing() and effect.get_playback_generation() == generation and effect.get_effect_time() == time
		and effect.time_scale == 1.0, "and does nothing")
	effect.free()
	effect = ClassDB.instantiate("LiberaFxEffect")
	effect.package = package_of("RootGameIo")
	check(effect.play() == INVALID_ARGUMENT, "outside the tree is another answer")
	effect.free()


func advances(effect: Variant) -> int:
	return int(effect.get_statistics().get("advance_count", 0))


func effect_of(package_name: String, parent: Node = root) -> Variant:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.autoplay = false
	effect.package = package_of(package_name)
	parent.add_child(effect)
	return effect


func package_of(package_name: String) -> Resource:
	var package: Resource = PackageScript.new()
	package.package_bytes = FileAccess.get_file_as_bytes("res://%s.lfxp" % package_name)
	return package


# The test gives the time.
func play(effect: Variant) -> bool:
	var result: int = effect.play()
	effect.set_process_internal(false)
	return check(result == 0 and effect.is_playing(), "play: %d %s" % [result, effect.get_gpu_error()])


func step(effect: Variant) -> void:
	check(effect._advance(STEP) == 0, "a step: " + effect.get_gpu_error())


func check(condition: bool, message: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
	return condition
