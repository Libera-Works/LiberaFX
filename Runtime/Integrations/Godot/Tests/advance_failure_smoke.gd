extends SceneTree

# #290: a player whose advance fails in the shared world says so once and stops processing; its neighbour plays on.
# _test_break_clock moves one host's clock ahead, so each later advance of that host fails.
var failures := 0


class ErrorLog:
	extends Logger
	var lock := Mutex.new()
	var errors: Array[String] = []

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor_notify: bool,
			_error_type: int, _script_backtraces: Array[ScriptBacktrace]) -> void:
		lock.lock()
		errors.append(code + " " + rationale)
		lock.unlock()

	func count(text: String) -> int:
		lock.lock()
		var found := 0
		for error in errors:
			if error.contains(text):
				found += 1
		lock.unlock()
		return found


func _initialize() -> void:
	run.call_deferred()


func fail(message: String) -> void:
	push_error("FAIL: " + message)
	failures += 1


func frames(count: int) -> void:
	for i in range(count):
		await process_frame


func time_of(player: Node) -> float:
	return float(player.get_effect_time().get("effect_time", -1.0))


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var bytes := FileAccess.get_file_as_bytes("res://quality-lod.lfxp")
	if bytes.is_empty():
		push_error("FAIL: compiler fixture quality-lod.lfxp is missing")
		quit(1)
		return
	var log := ErrorLog.new()
	OS.add_logger(log)
	var players: Array[Node] = []
	for i in range(2):
		var owner := Node3D.new()
		root.add_child(owner)
		var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
		owner.add_child(player)
		if player.play_package(bytes) != 0:
			fail("quality-lod.lfxp does not play")
		players.append(player)
	await frames(5)
	if log.count("advance failed") != 0:
		fail("an advance failed before the test broke one: %s" % [log.errors])
	var broken: Variant = players[0]
	var healthy: Variant = players[1]
	if broken._test_break_clock() != 0:
		fail("the test could not move the clock")
	var before := time_of(healthy)
	await frames(10)
	var reported := log.count("advance failed")
	if reported != 1:
		fail("a failed shared advance is reported %d times, not once" % reported)
	if broken.is_processing():
		fail("a player whose advance failed goes on processing")
	if not healthy.is_processing() or time_of(healthy) <= before:
		fail("the neighbour of a failed player stops")
	OS.remove_logger(log)
	for player in players:
		player.get_parent().queue_free()
	await process_frame
	if failures == 0:
		print("advance_failure_smoke: a failed shared advance is reported once and stops its player only: PASS")
	quit(1 if failures > 0 else 0)
