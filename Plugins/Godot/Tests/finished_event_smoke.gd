extends SceneTree

# #290: what the playback table (playback_table_smoke) cannot say of finished and failed, because it needs a node: the text of an error,
# a node that goes, handlers that free nodes, and when_finished. RootGameIo.lfxp plays until it is stopped; StartSignalOver.lfxp sends one
# signal and is over.

const PackageScript := preload("res://liberafx_package.gd")

var failures := 0
var heard: Array[String] = []


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	await fails()
	await goes_without_a_word()
	await frees_in_a_handler()
	await plays_in_a_handler()
	await when_finished()
	if failures == 0:
		print("PASS: finished, failed and when_finished")
	quit(1 if failures > 0 else 0)


func fails() -> void:
	var effect := placed("")
	effect.play()
	await frames(2)
	told("a failed start: first why", ["failed 7 The effect has no package, or an empty one.", "finished 2 state 5"])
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


# It fails again each time.
func plays_in_a_handler() -> void:
	var effect := placed("")
	effect.finished.connect(func(_reason: int) -> void: effect.play())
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
