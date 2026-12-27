extends SceneTree

# #290 (docs/design/game-api.md §3 and the scenario of §4, the rows of stage A2): one LiberaFxEffect node, its states,
# play / play again / pause / resume / restart / finish / stop, Signals and properties by name, the event object, a hidden
# node, a package that cannot play and one that waits for a library. The same table as Unreal's Libera.Runtime.GameApi and
# Unity's LiberaGameApiVerification. Fixtures: RootGameIo.lfxp (Input Property "position", Input Signal "trigger" ->
# Output Signal "finished", Output Property "tint"), NestedReports.lfxp, finish-cpu-rockets.lfxp (CPU rockets and sparks) and
# gpu-point-set-library-soft.lfxbundle (one soft library slot). The library case plays GPU particles: not headless.

const Libraries := preload("res://liberafx_library_import.gd")
const PackageScript := preload("res://liberafx_package.gd")
const STEP := 1.0 / 60.0
const IDLE := 0
const LOADING := 1
const PLAYING := 2
const ENDING := 3
const FINISHED := 4
const FAILED := 5

var failures := 0
var signals: Array[RefCounted] = []


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	for name in ["STATE_IDLE", "STATE_LOADING", "STATE_PLAYING", "STATE_ENDING", "STATE_FINISHED", "STATE_FAILED"]:
		check(ClassDB.class_has_integer_constant("LiberaFxEffect", name), "the constant " + name)
	play_and_pause()
	names()
	names_by_number()
	places()
	many_events()
	forces_a_group()
	stops()
	finishes()
	fails()
	await autoplays()
	await waits_for_a_library()
	await another_package_while_it_waits()
	if failures == 0:
		print("PASS: Godot game API: states, play, pause, restart, finish, stop, names and events")
	quit(1 if failures > 0 else 0)


func play_and_pause() -> void:
	var effect: Variant = effect_of("RootGameIo")
	check(effect.get_state() == IDLE and not effect.is_playing() and effect.get_effect_time() == 0.0, "Idle before play")
	check(effect.stop() == 0 and effect.finish() == 0 and effect.get_state() == IDLE, "stop and finish of an idle effect do nothing")
	effect.paused = true
	check(not effect.paused, "an idle effect cannot be paused")
	check(effect.send_signal("trigger") != 0 and effect.get_property("position") == null, "an idle effect takes no Signal and has no values")
	check(play(effect) and effect.get_state() == PLAYING, "Playing")
	var generation: int = effect.get_playback_generation()
	step(effect, 3)
	var time: float = effect.get_effect_time()
	check(is_equal_approx(time, 3 * STEP), "the effect time in seconds: %f" % time)
	check(effect.play() == 0 and effect.get_playback_generation() == generation and effect.get_effect_time() == time,
		"play on a playing effect does nothing")
	effect.paused = true
	check(effect.paused and effect.is_playing() and effect.get_state() == PLAYING and not effect.is_processing_internal(), "paused is not a state")
	check(effect.play() == 0 and not effect.paused and effect.is_processing_internal() and effect.get_playback_generation() == generation
		and effect.get_effect_time() == time, "play goes on when paused")
	effect.set_process_internal(false)
	effect.visible = false
	step(effect, 1)
	check(effect.get_effect_time() > time and effect.is_playing(), "the simulation of a hidden node goes on")
	effect.visible = true
	check(effect.restart() == 0 and effect.get_state() == PLAYING and effect.get_effect_time() == 0.0
		and effect.get_playback_generation() != generation, "restart plays from 0")
	effect.free()


func names() -> void:
	var effect: Variant = effect_of("RootGameIo")
	effect.signal_received.connect(func(event: RefCounted) -> void: signals.append(event))
	if not play(effect):
		return
	check(effect.send_signal("trigger") == 0, "a Signal right after play is taken")
	step(effect, 1)
	var before: Variant = effect.get_property("position")
	check(before is Vector3 and effect.get_property("tint") is Color, "a property has its type: %s" % [before])
	check(effect.set_property("position", Vector3(1, 2, 3)) == 0, "set a property")
	step(effect, 1)
	check(effect.get_property("position") == Vector3(1, 2, 3), "read it back: %s" % [effect.get_property("position")])
	check(effect.set_property("position", PackedFloat64Array([4, 5, 6])) == 0, "set it with numbers")
	check(effect.clear_property("position") == 0, "clear it")
	step(effect, 1)
	check(effect.get_property("position") == before, "cleared: the package's value again")
	check(effect.set_property("no such", 1.0) != 0 and effect.set_property("position", 1.0) != 0 and effect.get_property("no such") == null
		and effect.clear_property("no such") != 0 and effect.send_signal("no such") != 0 and effect.is_playing(),
		"an unknown name or a wrong value is refused, and the effect goes on")
	signals.clear()
	check(effect.send_signal("trigger") == 0 and signals.is_empty(), "the answer to a Signal does not come inside the call")
	step(effect, 1)
	if check(signals.size() == 1, "it comes with the next step: %d" % signals.size()):
		var event: Variant = signals[0]
		check(event.get_class() == "LiberaFxGameIoEvent" and event.name == "finished" and event.kind_name == "output_signal"
			and event.values.is_empty() and event.instance_id == "0" and not event.is_color, "the event object")
	signals.clear()
	var answered := func(_event: RefCounted) -> void:
		check(effect.send_signal("trigger") == 0, "a handler may send a Signal")
	effect.signal_received.connect(answered)
	check(effect.send_signal("trigger") == 0, "a Signal whose handler always answers")
	step(effect, 1)
	check(signals.size() == 1, "what a handler sends is not answered in the same step: %d" % signals.size())
	step(effect, 1)
	check(signals.size() == 2, "but with the next one: %d" % signals.size())
	effect.free()


# #593: the number of a name does what its text does. The same rows as Unity's NamesByNumber and Unreal's TakesNames.
func names_by_number() -> void:
	var type: Object = ClassDB.instantiate("LiberaFxEffect")
	var place: int = type.name_id("position")
	var trigger: int = type.name_id("trigger")
	var finished: int = type.name_id("finished")
	var unknown: int = type.name_id("no such")
	check(place != 0 and place == type.name_id("position") and place != type.name_id("Position") and type.name_id("") == 0, "a name and its number")
	check(type.name_id("a") == hex_id("af63dc4c", "8601ec8c"), "the number is the one of the other engines: %d" % type.name_id("a"))
	type.free()
	var effect: Variant = effect_of("RootGameIo")
	check(effect.set_property_id(place, Vector3(1, 2, 3)) == 0 and effect.set_property_id(unknown, 1.0) != 0, "before play")
	check(effect.set_property_id(0, 1.0) == effect.set_property("", 1.0), "no name before play is an empty text")
	signals.clear()
	effect.signal_received.connect(func(event: RefCounted) -> void: signals.append(event))
	if not play(effect):
		return
	step(effect, 1)
	check(effect.get_property("position") == Vector3(1, 2, 3), "the value waited: %s" % [effect.get_property("position")])
	check(effect.set_property_id(place, Vector3(4, 5, 6)) == 0 and effect.get_property_id(place) == Vector3(4, 5, 6), "set and read by number")
	check(effect.set_property("position", Vector3(7, 8, 9)) == 0 and effect.clear_property_id(place) == 0
		and effect.get_property("position") != Vector3(7, 8, 9), "the text and the number are one property")
	for none: int in [0, unknown]:
		var text := "" if none == 0 else "no such"
		check(effect.set_property_id(none, 1.0) == effect.set_property(text, 1.0) and effect.set_property_id(none, 1.0) != 0
			and effect.clear_property_id(none) == effect.clear_property(text) and effect.send_signal_id(none) == effect.send_signal(text)
			and effect.send_signal_id(none) != 0 and effect.get_property_id(none) == null, "no such name: '%s'" % text)
	check(effect.set_property_spatial_id(place, 0, PackedFloat64Array([1, 2, 3])) == 0
		and effect.get_property("position") == effect.get_property_id(place), "with a kind")
	check(effect.send_signal_id(trigger) == 0, "send by number")
	step(effect, 1)
	check(signals.size() == 1 and signals[0].name_id == finished and signals[0].name == "finished", "the event has the name and its number")
	check(effect.stop_id(trigger) == 0 and effect.is_playing(), "stop with a Signal by number leaves the end to the effect")
	check(effect.stop_id(0) == 0 and not effect.is_playing(), "no name stops at once")
	effect.free()


func hex_id(high: String, low: String) -> int:
	return (high.hex_to_int() << 32) | low.hex_to_int()


# A place comes back as it was set, whatever the effect's origin is: the owner's place, or that of set_effect_origin.
# Places.lfxp: "where" (World Position), "point" (Vector3, numbers) and "frame" (Matrix), each given back as "...Out";
# "relative" (where) and "owner" (the Owner Matrix) are relative to the origin.
func places() -> void:
	const KIND_POSITION := 0
	var owner_place := Transform3D(Basis.from_euler(Vector3(0.2, 2.2, 0.3)), Vector3(5, 2, -3))
	var place := Vector3(1.2, -3.4, 5.6)
	var frame := Transform3D(Basis.from_euler(Vector3(0.4, -0.7, 1.2)) * Basis.from_scale(Vector3(1, 2, 3)), Vector3(-0.7, 0.8, 0.9))
	for chosen: bool in [false, true]:
		var effect: Variant = effect_of("Places")
		effect.global_transform = owner_place
		var origin := Vector3(-10, 20, 4) if chosen else owner_place.origin
		if chosen:
			effect.set_effect_origin(origin)
		if not play(effect):
			return
		var when := ", origin %s: " % ("chosen" if chosen else "at the owner")
		check(effect.set_property("where", place) == 0 and effect.set_property("point", place) == 0 and effect.set_property("frame", frame) == 0,
			"set the places" + when)
		step(effect, 2)
		var values: PackedFloat64Array = effect.get_effect_origin()
		check(Vector3(values[0], values[1], values[2]).is_equal_approx(origin), "the effect's origin%s%s" % [when, values])
		for name: String in ["where", "whereOut", "point", "pointOut"]:
			check(near(effect.get_property(name), place), "%s%s%s" % [name, when, effect.get_property(name)])
		for name: String in ["frame", "frameOut"]:
			var read: Transform3D = effect.get_property(name)
			check(near(read.origin, frame.origin) and near(read.basis.x, frame.basis.x) and near(read.basis.y, frame.basis.y)
				and near(read.basis.z, frame.basis.z), "%s%s%s" % [name, when, read])
		var relative: Vector3 = effect.get_property("relative")
		values = effect.convert_coordinates(PackedFloat64Array([relative.x, relative.y, relative.z]), KIND_POSITION, true)
		check(near(Vector3(values[0], values[1], values[2]) + origin, place), "numbers relative to the origin, converted%s%s" % [when, values])
		var own: Transform3D = effect.get_property("owner")
		check(near(own.origin + origin, owner_place.origin), "the Owner Matrix%s%s" % [when, own])
		effect.free()


func near(a: Vector3, b: Vector3) -> bool:
	return a.distance_to(b) < 1e-4


# #376: a host with 128 waiting events asks the game to read them before it advances.
func many_events() -> void:
	const COUNT := 200
	var effect: Variant = effect_of("RootGameIo")
	signals.clear()
	effect.signal_received.connect(func(event: RefCounted) -> void: signals.append(event))
	if not play(effect):
		return
	for index in COUNT:
		check(effect.send_signal("trigger") == 0, "Signal %d of one frame" % index)
	var time: float = effect.get_effect_time()
	step(effect, 1)
	check(signals.size() == COUNT and effect.is_playing() and is_equal_approx(effect.get_effect_time(), time + STEP),
		"all %d answers arrive with one step, and the effect goes on: %d" % [COUNT, signals.size()])
	step(effect, 1)
	check(signals.size() == COUNT and effect.is_playing(), "none arrives twice")
	effect.free()


# Two outer instances, each with one inside it, report on Ping. The handler of the first report forces the other outer
# instance: its report and that of the instance inside it are taken back, whatever their order.
func forces_a_group() -> void:
	var effect: Variant = effect_of("NestedReports")
	var bytes := FileAccess.get_file_as_bytes("res://NestedReports.container")
	var hex := bytes.hex_encode()
	var outer := "%s-%s-%s-%s-%s" % [hex.substr(0, 8), hex.substr(8, 4), hex.substr(12, 4), hex.substr(16, 4), hex.substr(20, 12)]
	var values: Array[int] = []
	effect.signal_received.connect(func(event: RefCounted) -> void:
		values.append(int(event.values[0]))
		if values.size() == 1:
			check(effect.force_terminate_child(outer, 3 - values[0]) == 0, "a handler forces the outer instance %d" % (3 - values[0])))
	if not play(effect):
		return
	check(effect.set_property("Life", 10.0) == 0, "how long the instances live")
	step(effect, 1)
	check(effect.send_signal("Go", 1.0) == 0 and effect.send_signal("Go", 2.0) == 0, "two outer instances")
	step(effect, 2)
	check(values.is_empty() and effect.send_signal("Ping") == 0, "all four report")
	step(effect, 1)
	check(values.size() == 2 and values[0] == values[1], "only the reports of the first outer instance and its inner one arrive: %s" % [values])
	step(effect, 1)
	check(values.size() == 2 and effect.is_playing(), "the effect goes on")
	effect.free()


func stops() -> void:
	var effect: Variant = effect_of("RootGameIo")
	signals.clear()
	effect.signal_received.connect(func(event: RefCounted) -> void: signals.append(event))
	check(play(effect) and effect.stop() == 0 and effect.get_state() == IDLE and not effect.is_playing(), "stop: Idle at once")
	check(effect.stop() == 0, "stop again")
	check(play(effect) and effect.stop("no such") == 0 and effect.get_state() == IDLE, "stop with a Signal nobody listens to is a stop")
	if play(effect):
		check(effect.stop("trigger") == 0 and effect.is_playing(), "stop with a Signal leaves the end to the effect")
		step(effect, 1)
		check(signals.size() == 1, "the effect heard it")
		check(effect.stop() == 0, "game tags count from the next play")
	effect.game_tags = PackedStringArray(["GameApi"])
	if play(effect):
		signals.clear()
		check(found() == [effect], "a playing effect is found by its game tag")
		check(effect.send_signal("trigger") == 0 and effect.finish(0.0) == 0, "a Signal and the end in one frame")
		step(effect, 1)
		check(effect.get_state() == FINISHED and signals.size() == 1, "its answer still arrives, with the step that ends the effect: %d" % signals.size())
		check(effect.stop("trigger") == 0 and effect.get_state() == FINISHED and effect.get_property("tint") is Color
			and not effect.get_statistics().is_empty(), "stop with a Signal leaves a finished effect as it is")
		check(found().is_empty(), "a finished effect is not found by its game tag")
		check(effect.stop() == 0 and effect.get_state() == IDLE and effect.get_statistics().is_empty(), "stop lets go of the finished effect")
	effect.free()


func found() -> Array:
	return ClassDB.class_call_static("LiberaGameTags", "find", PackedStringArray(["GameApi"]))


func finishes() -> void:
	var effect: Variant = effect_of("finish-cpu-rockets")
	if not play(effect):
		return
	step(effect, 6)
	check(int(effect.get_statistics().get("cpu_particles", 0)) > 0, "particles are alive")
	check(effect.finish() == 0 and effect.get_state() == ENDING and effect.is_playing(), "finish: Ending while particles live")
	var frames := 0
	while effect.is_playing() and frames < 600:
		step(effect, 1)
		frames += 1
	check(frames > 1 and effect.get_state() == FINISHED and not effect.is_processing_internal(), "Finished after %d frames" % frames)
	check(effect.get_effect_time() > 6 * STEP and not effect.get_statistics().is_empty(), "the last time and statistics can be read")
	check(effect.finish() == 0 and effect.get_state() == FINISHED, "finish again does nothing")
	check(play(effect) and effect.get_effect_time() == 0.0, "a finished effect plays from 0")
	step(effect, 6)
	check(effect.finish(0.0) == 0, "finish now")
	step(effect, 1)
	check(effect.get_state() == FINISHED, "Finished with the next step")
	effect.free()


func fails() -> void:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.autoplay = false
	root.add_child(effect)
	check(effect.play() != 0 and effect.get_state() == FAILED and not str(effect.get_gpu_error()).is_empty(), "without a package: Failed")
	effect.package = package_of(PackedByteArray([0, 0]))
	check(effect.play() != 0 and effect.get_state() == FAILED, "a broken package: Failed")
	effect.package = package_of(FileAccess.get_file_as_bytes("res://RootGameIo.lfxp"))
	check(play(effect) and effect.get_state() == PLAYING, "another package plays")
	effect.free()


func autoplays() -> void:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.package = package_of(FileAccess.get_file_as_bytes("res://RootGameIo.lfxp"))
	root.add_child(effect)
	check(effect.is_playing(), "autoplay starts when the node is ready")
	await process_frame
	await process_frame
	check(effect.get_effect_time() > 0.0, "the engine advances it")
	effect.free()


func waits_for_a_library() -> void:
	var extracted := Libraries.extract_bundle("res://effects/api.lfxbundle", FileAccess.get_file_as_bytes(
		"res://gpu-point-set-library-soft.lfxbundle"), "res://libera_api_" + str(Time.get_ticks_usec()))
	if not check(not extracted.is_empty(), "the bundle holds a library"):
		return
	var bytes: PackedByteArray = extracted["package"]
	var package := package_of(bytes)
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.autoplay = false
	effect.package = package
	root.add_child(effect)
	check(effect.play() == 0 and effect.get_state() == LOADING and not effect.is_playing(), "Loading while the library is not bound")
	check(str(effect.get_gpu_error()).contains("Shapes"), "it says which one: " + effect.get_gpu_error())
	check(effect.send_signal("any") != 0, "a Signal while loading is not kept")
	check(effect.stop() == 0 and effect.get_state() == IDLE, "stop cancels the wait")
	check(effect.play() == 0 and effect.finish() == 0 and effect.get_state() == IDLE, "finish cancels it too")
	check(effect.play() == 0, "wait again")
	effect.paused = true
	await process_frame
	await process_frame
	check(effect.get_state() == LOADING, "still Loading")
	package.soft_libraries = Libraries.bind("api.lfxbundle", bytes, {}, extracted["libraries"])
	await process_frame
	await process_frame
	check(effect.get_state() == PLAYING, "it starts once the library is bound: state %d, %s" % [effect.get_state(), effect.get_gpu_error()])
	check(effect.paused and effect.get_effect_time() == 0.0, "paused while it was loading: it starts paused")
	effect.free()


# #416: another effect that takes the place of a waiting one plays with a seed of its own Use Seed, not with the one play()
# chose for the first. The seeds of game seed 5 are those of globals_smoke.gd.
func another_package_while_it_waits() -> void:
	const SHARED := 0x28000 # the header flags of Use Seed: Shared (LbSpawnablePackage.h)
	const FIRST := 0xe6b4526e
	var random: Object = Engine.get_singleton("LiberaFxRandom")
	var soft := Libraries.extract_bundle("res://effects/api.lfxbundle", FileAccess.get_file_as_bytes(
		"res://gpu-point-set-library-soft.lfxbundle"), "res://libera_api_" + str(Time.get_ticks_usec()))["package"] as PackedByteArray
	var flagged := func(bytes: PackedByteArray, flags: int) -> Resource:
		bytes.encode_u32(20, bytes.decode_u32(20) | flags)
		return package_of(bytes)
	for waits_shared: bool in [true, false]:
		random.set_game_seed(5)
		var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
		effect.autoplay = false
		effect.package = flagged.call(soft.duplicate(), SHARED if waits_shared else 0)
		root.add_child(effect)
		check(effect.play() == 0 and effect.get_state() == LOADING, "it waits")
		effect.package = effect.package
		await process_frame
		await process_frame
		check(effect.get_instance_seed() == (FIRST if waits_shared else 0) and random.get_state()[1] == (1 if waits_shared else 0),
			"the same package keeps its seed: %x, %s" % [effect.get_instance_seed(), random.get_state()])
		effect.package = flagged.call(FileAccess.get_file_as_bytes("res://RootGameIo.lfxp"), 0 if waits_shared else SHARED)
		await process_frame
		await process_frame
		check(effect.get_state() == PLAYING, "the other effect starts: state %d, %s" % [effect.get_state(), effect.get_gpu_error()])
		check(effect.get_instance_seed() == (0 if waits_shared else FIRST), "it has its own seed: %x" % effect.get_instance_seed())
		effect.free()


func effect_of(name: String) -> Variant:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.autoplay = false
	effect.package = package_of(FileAccess.get_file_as_bytes("res://%s.lfxp" % name))
	root.add_child(effect)
	return effect


func package_of(bytes: PackedByteArray) -> Resource:
	var package: Resource = PackageScript.new()
	package.package_bytes = bytes
	return package


# The test gives the time.
func play(effect: Variant) -> bool:
	var result: int = effect.play()
	effect.set_process_internal(false)
	return check(result == 0 and effect.is_playing(), "play: %d %s" % [result, effect.get_gpu_error()])


func step(effect: Variant, count: int) -> void:
	for index in count:
		check(effect._advance(STEP) == 0, "a step: " + effect.get_gpu_error())


func check(condition: bool, message: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
	return condition
