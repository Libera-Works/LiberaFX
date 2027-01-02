extends SceneTree

# #617: more effects than the descriptors of Direct3D 12 have room for, with a project setting of 16384 (descriptor_room_override.cfg) and
# without batches, so that each effect draws itself. LIBERA FX says once that effects are not drawn and names the project setting, and the
# game goes on. On Vulkan there is no such limit: nothing is said. Before the limit every effect is drawn, also without the message.
const SETTING := "rendering/rendering_device/d3d12/max_resource_descriptors"
const FEW := 20
const MANY := 1000
var failures := 0


class ErrorLog:
	extends Logger
	var lock := Mutex.new()
	var told := 0

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor_notify: bool,
			_error_type: int, _script_backtraces: Array[ScriptBacktrace]) -> void:
		if not (code + rationale).contains("LIBERA FX: some effects are not drawn"):
			return
		lock.lock()
		told += 1
		if not (code + rationale).contains(SETTING):
			told += 1000
		lock.unlock()


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> void:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var log := ErrorLog.new()
	OS.add_logger(log)
	var direct3d := RenderingServer.get_current_rendering_driver_name() == "d3d12"
	check(int(ProjectSettings.get_setting(SETTING, 0)) == 16384, "the small heap of override.cfg is in use")
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var bytes := FileAccess.get_file_as_bytes("res://ElementHits.lfxp")
	var players := []
	for target in [FEW, MANY]:
		while players.size() < target:
			var player: Variant = ClassDB.instantiate("LiberaFxEffect")
			root.add_child(player)
			check(player._play_package(bytes) == 0, "a player plays: " + str(player.get_gpu_error()))
			players.append(player)
		players[0]._test_set_draw_batching(false)
		for player in players:
			player.send_signal("HitFire", Vector3(randf() * 4.0 - 2.0, randf(), 0.0))
		for frame in 20:
			await process_frame
		var sets: Dictionary = players[0]._test_shader_cache()
		print("descriptor_room_smoke: %d effects, %s: %d uniform sets made, %d refused, told %d times" %
			[target, "Direct3D 12" if direct3d else "another driver", sets.uniform_sets, sets.uniform_sets_refused, log.told])
		if target == FEW or not direct3d:
			check(sets.uniform_sets_refused == 0 and log.told == 0, "%d effects have room" % target)
		else:
			check(sets.uniform_sets_refused > 0, "%d effects fill the heap, else this asks nothing" % target)
			check(log.told == 1, "the project setting is named once (%d)" % log.told)
	players[0]._test_set_draw_batching(true)
	OS.remove_logger(log)
	if failures == 0:
		print("DESCRIPTOR ROOM SMOKE PASS")
	quit(1 if failures > 0 else 0)
