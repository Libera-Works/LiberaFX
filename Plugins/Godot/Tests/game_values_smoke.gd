extends SceneTree

# #290 (docs/design/game-api.md §11): set_property before play, and how long its value stays. The same rows as Unreal's
# Libera.Runtime.GameValues and Unity's LiberaGameApiVerification.GameValues. InitialValues.lfxp: Heard is what the effect reads of
# Rate (0.25). BornWith.lfxp: three particles of a burst at time 0 send the Power (4) that they were born with.

const PackageScript := preload("res://liberafx_package.gd")
const STEP := 1.0 / 60.0

var failures := 0


class Warnings:
	extends Logger
	var lock := Mutex.new()
	var texts: Array[String] = []

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor_notify: bool,
			_error_type: int, _script_backtraces: Array[ScriptBacktrace]) -> void:
		lock.lock()
		texts.append(code + " " + rationale)
		lock.unlock()

	func count(parts: Array) -> int:
		lock.lock()
		var found := texts.filter(func(text: String) -> bool: return parts.all(func(part: String) -> bool: return text.contains(part))).size()
		lock.unlock()
		return found


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	at_birth()
	stays()
	refuses()
	if failures == 0:
		print("PASS: set_property before play, and until clear_property")
	quit(1 if failures > 0 else 0)


func at_birth() -> void:
	var effect := effect_of("BornWith")
	var born: Array[float] = []
	effect.signal_received.connect(func(event: RefCounted) -> void: born.append(event.values[0]))
	check(effect.set_property("Power", 8.0) == 0, "before play")
	play(effect)
	check(born.size() >= 3 and born.all(func(value: float) -> bool: return value == 8.0), "a burst at time 0 has the value: %s" % [born])
	effect.finish(0.0)
	for index in 3:
		if effect.get_state() != LiberaFxEffect.STATE_FINISHED:
			effect._advance(STEP)
	check(effect.get_state() == LiberaFxEffect.STATE_FINISHED, "finish(0) ends it")
	check(effect.set_property("Power", 16.0) == 0, "between finish and play")
	born.clear()
	play(effect)
	check(born.size() >= 3 and born.all(func(value: float) -> bool: return value == 16.0), "the next play has it at time 0: %s" % [born])
	effect.free()


func stays() -> void:
	var effect := effect_of("InitialValues")
	check(effect.set_initial_property("Rate", 0.75) == 0 and effect.set_property("Rate", 2.0) == 0, "both before play")
	play(effect)
	reads(effect, 2.0, "the game's value goes before the start value")
	check(effect.set_property("Rate", 3.0) == 0 and effect.restart() == 0, "set while it plays, and restart")
	effect._advance(STEP)
	reads(effect, 3.0, "it stays over restart")
	effect.stop()
	play(effect)
	reads(effect, 3.0, "it stays over stop and play")
	effect.stop()
	check(effect.clear_property("Rate") == 0, "clear while nothing plays")
	play(effect)
	reads(effect, 0.75, "cleared: the start value again")
	check(effect.set_property("Rate", 5.0) == 0 and effect.set_property("Lit", false) == 0 and effect.clear_properties() == 0, "clear all")
	effect._advance(STEP)
	reads(effect, 0.75, "all of them are cleared")
	check(effect.get_property("Lit") == 1.0, "Lit too: %s" % [effect.get_property("Lit")])

	# The plugin reuses the native effect of a stopped node; another node must not meet its values.
	check(effect.set_property("Rate", 9.0) == 0 and effect.set_property("Target", Vector3(1, 2, 3)) == 0, "a value, then stop")
	effect.stop()
	var other := effect_of("InitialValues")
	play(other)
	reads(other, 0.25, "a new node starts with the package's value")
	other.free()
	effect.free()


func refuses() -> void:
	var log := Warnings.new()
	OS.add_logger(log)
	var effect := effect_of("InitialValues")
	check(effect.set_property("rate", 1.0) == 8 and effect.set_property("Heard", 1.0) == 8 and effect.clear_property("rate") == 8, "before play too, a wrong name is refused")
	check(effect.set_property("Rate", Vector3.ONE) == 11 and log.count(["Rate", "float", "Vector3"]) == 1, "and a wrong type, with the types: %s" % [log.texts])
	var where := Vector3(3, -4, 5)
	check(effect.set_property("Target", where) == 0, "a place in the world before play")
	play(effect)
	check(effect.get_property("Target").is_equal_approx(where), "it is that place: %s" % [effect.get_property("Target")])
	var package: Resource = effect.package
	effect.free()

	# Without a package nobody knows the names yet. Each warning comes once, also over restart.
	effect = effect_of("")
	check(effect.set_property("Rate", 2.0) == 0 and effect.set_property("Size", 1.0) == 0 and effect.set_property("Nobody", 1.0) == 0, "taken without a package")
	effect.package = package
	play(effect)
	reads(effect, 2.0, "what fits is given")
	effect.restart()
	check(log.count(["Nobody"]) == 1 and log.count(["Size", "Vector2", "float"]) == 1, "each of the others is told once: %s" % [log.texts])
	OS.remove_logger(log)
	effect.free()


func effect_of(name: String) -> LiberaFxEffect:
	var effect := LiberaFxEffect.new()
	effect.autoplay = false
	if name != "":
		var package: Resource = PackageScript.new()
		package.package_bytes = FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
		effect.package = package
	root.add_child(effect)
	return effect


func play(effect: LiberaFxEffect) -> void:
	check(effect.play() == 0, "play: " + effect.get_gpu_error())
	effect.set_process_internal(false)
	effect._advance(STEP)


func reads(effect: LiberaFxEffect, value: float, what: String) -> void:
	check(effect.get_property("Heard") == value, "%s: %s" % [what, effect.get_property("Heard")])


func check(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		push_error("FAIL: " + what)
