extends SceneTree

# #290: the signals finished and failed, and when_finished. The same rows as Unreal's Libera.Runtime.FinishedEvent and Unity's
# LiberaGameApiVerification.Finished. RootGameIo.lfxp plays until it is stopped; StartSignalOver.lfxp sends one signal and is over.

const PackageScript := preload("res://liberafx_package.gd")

var failures := 0
var heard: Array[String] = []


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	await tells_its_end()
	await fails()
	await goes_without_a_word()
	await frees_in_a_handler()
	await plays_in_a_handler()
	await when_finished()
	if failures == 0:
		print("PASS: finished, failed and when_finished")
	quit(1 if failures > 0 else 0)


func tells_its_end() -> void:
	var effect := placed("RootGameIo")
	effect.play()
	await frames(5)
	told("an effect without an end tells nothing", [])
	effect.stop()
	told("not inside the call", [])
	await frames(2)
	effect.stop()
	await frames(2)
	told("stopped, once", ["finished 1 state 0"])

	heard.clear()
	effect.play()
	await frames(2)
	effect.restart()
	await frames(3)
	told("restart ends the play before it, and the new one goes on", ["finished 1 state 2"])
	effect.free()

	effect = placed("StartSignalOver")
	effect.play()
	await frames(5)
	told("it ran out: after its signal, once", ["signal", "finished 0 state 4"])
	effect.stop()
	await frames(2)
	told("it has told its end", ["signal", "finished 0 state 4"])
	effect.free()


func fails() -> void:
	var effect := placed("")
	check(effect.play() != 0, "nothing to play")
	told("a failed start, not inside the call", [])
	await frames(2)
	told("a failed start: first why", ["failed 1 it has no package, or an empty one", "finished 2 state 5"])
	effect.free()
	effect = placed("RootGameIo")
	effect.play()
	await frames(2)
	if effect.has_method("_test_break_clock"):
		effect.call("_test_break_clock")
		await frames(3)
		check(heard.size() == 2 and heard[0].begins_with("failed ") and heard[1] == "finished 2 state 5", "an error while it plays: %s" % [heard])
	effect.free()


func goes_without_a_word() -> void:
	for removed: bool in [false, true]:
		var effect := placed("RootGameIo")
		effect.play()
		await frames(2)
		if removed:
			root.remove_child(effect)
		else:
			effect.free()
		await frames(4)
		told("a node that goes tells nothing", [])
		if removed:
			effect.free()


# The handler frees its own node and the effect beside it, at once or at the end of the frame. The debug engine refuses free()
# on an object that emits, so at once the parents go, which take them along.
func frees_in_a_handler() -> void:
	for at_once: bool in [true, false]:
		var first := placed("StartSignalOver")
		var second := placed("StartSignalOver", false)
		var holders: Array[Node] = [Node.new(), Node.new()]
		for index in 2:
			root.add_child(holders[index])
			[first, second][index].reparent(holders[index])
		var go := func(_reason: int) -> void:
			for index in 2:
				if at_once:
					holders[index].free()
				else:
					[first, second][index].queue_free()
		first.finished.connect(go)
		first.play()
		second.play()
		await frames(6)
		told("freed in the handler", ["signal", "finished 0 state 4"])
		check(not is_instance_valid(first) and not is_instance_valid(second), "both nodes are gone")
		for holder: Variant in holders:
			if is_instance_valid(holder):
				holder.free()


func plays_in_a_handler() -> void:
	var effect := placed("StartSignalOver")
	var again := [0]
	effect.finished.connect(func(_reason: int) -> void:
		again[0] += 1
		if again[0] < 3:
			effect.play())
	effect.play()
	await frames(15)
	told("played again in the handler", ["signal", "finished 0 state 4", "signal", "finished 0 state 4", "signal", "finished 0 state 4"])
	effect.free()

	effect = placed("")
	effect.finished.connect(func(_reason: int) -> void: effect.play()) # it fails again each time
	effect.play()
	await frames(4)
	check(heard.size() >= 4 and heard.size() <= 10, "one end a frame, and the frames go on: %d" % heard.size())
	effect.free()


func when_finished() -> void:
	var effect := placed("StartSignalOver")
	check(effect.when_finished == LiberaFxEffect.WHEN_FINISHED_NOTHING, "nothing, unless it is chosen")
	effect.when_finished = LiberaFxEffect.WHEN_FINISHED_HIDE
	effect.play()
	await frames(5)
	check(not effect.visible, "hide hides the node")
	effect.play()
	check(effect.visible, "the next play shows it again")
	effect.free()

	effect = placed("RootGameIo")
	effect.when_finished = LiberaFxEffect.WHEN_FINISHED_FREE
	effect.play()
	await frames(2)
	effect.restart()
	await frames(4)
	check(is_instance_valid(effect) and effect.is_playing(), "a restart does not free it")
	effect.stop()
	await frames(3)
	check(not is_instance_valid(effect), "free, after stop too")


# An effect in the tree that writes what it says into heard.
func placed(name: String, listens := true) -> LiberaFxEffect:
	var effect := LiberaFxEffect.new()
	effect.autoplay = false
	if name != "":
		var package: Resource = PackageScript.new()
		package.package_bytes = FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
		effect.package = package
	root.add_child(effect)
	if listens:
		heard.clear()
		effect.signal_received.connect(func(_event: RefCounted) -> void: heard.append("signal"))
		effect.failed.connect(func(code: int, message: String) -> void: heard.append("failed %d %s" % [code, message]))
		effect.finished.connect(func(reason: int) -> void: heard.append("finished %d state %d" % [reason, effect.get_state()]))
	return effect


func told(when: String, expected: Array) -> void:
	check(heard == Array(expected, TYPE_STRING, "", null), "%s: %s, not %s" % [when, heard, expected])


func frames(count: int) -> void:
	for index in count:
		await process_frame


func check(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		push_error("FAIL: " + what)
