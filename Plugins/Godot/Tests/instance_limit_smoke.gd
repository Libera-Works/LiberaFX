extends SceneTree

# #376: a fast weapon with more instances than its limit (InstanceLimit.lfxp, Tests/InstanceLimitFixtures.cs). The effect
# goes on, says once which Spawnable Group is at which limit, and spawns again when there is room. The limit comes from
# the player's max_active_per_template, then from a platform profile, whose value goes first.
# Last, more events wait than the host's queue holds (128): the frame's advance is refused until they are read, and the
# frame is not lost: every shot spawned, the effect plays on, and its time moved by the whole frame.
const LIMIT := 4
var failures := 0
var player: Variant
var container := ""


class WarningLog:
	extends Logger
	var lock := Mutex.new()
	var warnings: Array[String] = []

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor_notify: bool,
			_error_type: int, _script_backtraces: Array[ScriptBacktrace]) -> void:
		var text := code + " " + rationale
		if text.contains("Spawnable Group"):
			lock.lock()
			warnings.append(text)
			lock.unlock()


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var log := WarningLog.new()
	OS.add_logger(log)
	player = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	check(player.max_active_per_template == 0 and player.memory_budget_bytes_per_template == 0, "0 is the default: the runtime's own limits")
	player.max_active_per_template = 100000
	check(player.max_active_per_template == 4096, "the limit ends at 4096")
	player.memory_budget_bytes_per_template = 1
	check(player.memory_budget_bytes_per_template == 1024, "the memory limit starts at 1024 bytes")
	player.memory_budget_bytes_per_template = 0
	player.max_active_per_template = LIMIT
	var bytes := FileAccess.get_file_as_bytes("res://InstanceLimit.lfxp")
	container = uuid(FileAccess.get_file_as_bytes("res://InstanceLimit.container"))
	if bytes.is_empty() or player._play_package(bytes) != 0:
		push_error("FAIL: InstanceLimit.lfxp does not play")
		quit(1)
		return
	player.set_process_internal(false)

	frame(LIMIT)
	check(alive() == LIMIT and log.warnings.is_empty() and groups().is_empty(), "as many shots as the limit fit without a warning")
	for index in range(4):
		frame(2)
	check(alive() == LIMIT and groups().size() == 1 and groups()[0]["rejected"] == 8 and groups()[0]["limit"] == LIMIT
		and not groups()[0]["memory"] and groups()[0]["name"] == "Shot" and groups()[0]["id"] == container,
		"the eight shots over the limit are left out and counted: %d alive, %s" % [alive(), groups()])
	check(log.warnings.size() == 1 and log.warnings[0].contains("'Shot'") and log.warnings[0].contains("limit of %d live instances" % LIMIT)
		and log.warnings[0].contains("max_active_per_template") and log.warnings[0].contains("maxActivePerTemplate"),
		"one warning with the group, the limit and the setting: %s" % [log.warnings])
	var preview: Variant = load("res://liberafx_package_preview.gd").new()
	preview.initialize(player)
	var message := str(preview.statistics_message(7))
	check(message.contains(',"groups":[{"id":"%s","name":"Shot","rejected":8,"limit":%d,"memory":false}]' % [container, LIMIT])
		and JSON.parse_string(message) != null, "the preview's message carries the group: " + message)

	for index in range(30):
		frame(0)
	check(alive() == 0, "every shot ended after its quarter of a second")
	frame(2)
	check(alive() == 2 and groups()[0]["rejected"] == 8, "there is room again: both new shots live")
	frame(5)
	check(alive() == LIMIT and groups()[0]["rejected"] == 11 and log.warnings.size() == 1,
		"at the limit again the count goes on, without another warning")

	var profile := FileAccess.open("user://instance_limit_smoke.lfxprofile", FileAccess.WRITE)
	profile.store_string("[limits]\nmaxActivePerTemplate = 2\n")
	profile.close()
	player.runtime_profile = "user://instance_limit_smoke.lfxprofile"
	check(player._play_package(bytes) == 0, "the weapon plays again")
	frame(LIMIT)
	check(alive() == 2, "the platform profile's limit goes first")
	full_event_queue(bytes)
	shared_model()
	fluids()
	OS.remove_logger(log)
	player.queue_free()
	if failures == 0:
		print("PASS: instance limit")
	quit(0 if failures == 0 else 1)


func full_event_queue(bytes: PackedByteArray) -> void:
	const SHOTS := 200
	player.runtime_profile = ""
	player.max_active_per_template = 256
	player.memory_budget_bytes_per_template = 64 * 1024 * 1024
	check(player._play_package(bytes) == 0, "the weapon plays with room for every shot")
	frame(0)
	var before: float = player.get_effect_time()
	frame(SHOTS)
	check(player.is_playing() and alive() == SHOTS, "every shot spawned: %d of %d" % [alive(), SHOTS])
	check(absf(player.get_effect_time() - before - 1.0 / 60.0) < 1e-9, "the time moved by the whole frame")


# Fluids are counted by their memory and not by their number: twenty shots with two small ones each play. A shot with a large
# one holds 144 MiB, so the fourth does not fit into the 512 MiB of an effect: the effect stops and says why.
func fluids() -> void:
	if RenderingServer.get_rendering_device() == null:
		return
	player.name = "Weapon"
	check(player._play_package(FileAccess.get_file_as_bytes("res://ManyFluids.lfxp")) == 0, "the weapon with small fluids plays")
	frame(0)
	frame(20)
	frame(0)
	check(player.is_playing(), "forty small fluids play at once: " + player.get_gpu_error())
	player.stop()
	check(player._play_package(FileAccess.get_file_as_bytes("res://LargeFluid.lfxp")) == 0, "the weapon with a large fluid plays")
	frame(0)
	frame(3)
	check(player.is_playing(), "three large fluids fit: " + player.get_gpu_error())
	check(player.send_signal("fire") == 0, "the fourth shot is taken")
	var refused: bool = player._advance(1.0 / 60.0) != 0
	var why: String = player.get_gpu_error()
	print("OBS: the fourth: ", why)
	check(refused and why.contains("'Weapon' needs 144 MiB more") and why.contains("holds 432 MiB") and why.contains("may hold 512 MiB"),
		"the fourth does not fit, and the message names the effect, what it wanted and the limit: " + why)


# #394: a hundred shots show one model. It is there once, so it counts once against the 256 MiB of models that Godot gives an effect, and not at
# all when the last shot ended; two rounds.
func shared_model() -> void:
	const SHOTS := 100
	const MEMORY := 256 * 1024 * 1024
	check(player._play_package(FileAccess.get_file_as_bytes("res://SharedModel.lfxp")) == 0, "the weapon with a model plays")
	frame(0)
	check(player._test_procedural_bytes() == 0, "no shot, no memory")
	for round in range(2):
		frame(1)
		var one: int = player._test_procedural_bytes()
		check(one * SHOTS > MEMORY, "the shots would not fit with a model each: %d bytes a model" % one)
		for index in range(3):
			frame(33)
		check(player.is_playing() and player._test_read_model_vertices().size() == SHOTS, "every shot shows its model")
		check(player._test_procedural_bytes() == one, "the shared model counts once: %d" % player._test_procedural_bytes())
		for index in range(30):
			frame(0)
		check(player.is_playing() and player._test_procedural_bytes() == 0, "the count is zero again after round %d" % round)


func frame(shots: int) -> void:
	for shot in range(shots):
		check(player.send_signal("fire") == 0, "a shot over the limit is no error")
	check(player._advance(1.0 / 60.0) == 0, "the effect goes on")


func alive() -> int:
	var count := 0
	for instance_id in range(1, 257):
		if player.fire_instance_signal(container, instance_id, "report") == 0:
			count += 1
	return count


func groups() -> Array:
	return player.get_statistics().get("group_limits", [])


func uuid(bytes: PackedByteArray) -> String:
	var hex := bytes.hex_encode()
	return "%s-%s-%s-%s-%s" % [hex.substr(0, 8), hex.substr(8, 4), hex.substr(12, 4), hex.substr(16, 4), hex.substr(20, 12)]


func check(condition: bool, message: String) -> void:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
