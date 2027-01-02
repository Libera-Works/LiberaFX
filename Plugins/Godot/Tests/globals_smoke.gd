extends SceneTree

# #290 (docs/design/game-api.md §9.2): the globals of a running game. GlobalSignals.lfxp and its list: Tests/GlobalGameIoTests.cs,
# WriteEngineFixture. Unreal's Libera.Runtime.Globals and Unity's LiberaGlobalsVerification check the same.

const PackageScript := preload("res://liberafx_package.gd")
const STEP := 1.0 / 60.0
const INVALID_ARGUMENT := 1
const BUSY := 2
const NODE_NOT_FOUND := 8

var WIND := id(0x11)
var PLACE := id(0x12)
var TINT := id(0x13)
var FRAME := id(0x14)
var LEVEL := id(0x15)
var ON := id(0x16)
var TURN := id(0x17)
var LIGHTNING := id(0x21)
var HIT := id(0x22)
var BOOM := id(0x31)
var TICK := id(0x32)
var DONE := id(0x33)

var globals: Object
var list := PackedByteArray()
var failures := 0
var bound: Array = []
var order := ""


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	globals = Engine.get_singleton("LiberaFxGlobals")
	var text := FileAccess.get_file_as_string("res://GlobalSignals.lfxsettings")
	list = ClassDB.class_call_static("LiberaFxGlobals", "convert_list", text)
	only_when_used()
	check(globals.set_list(list) == 0 and globals.set_list(text.to_utf8_buffer()) == INVALID_ARGUMENT, "the list, and what is not one: a game reads no JSON")
	every_type()
	rotation_and_length()
	await handlers()
	await several_effects()
	await frames_without_effects()
	seeds()
	state_signals()
	# What was sent in a frame is for every effect that plays in it: the next part begins in another frame.
	await process_frame
	await process_frame
	threads()
	if failures == 0:
		print("PASS: Godot globals: one store of the game, its types, handlers, senders, threads and seeds")
	quit(1 if failures > 0 else 0)


func only_when_used() -> void:
	var other: Variant = effect_of("SignalBindings")
	step([other])
	check(not globals._has_store(), "a game without globals has no store")
	other.free()
	var effect: Variant = effect_of()
	check(globals._has_store(), "the first effect with a global makes it")
	effect.free()


func every_type() -> void:
	var color := Color(0.25, 0.5, 0.75, 1)
	var place := Vector3(1, 2, 3)
	var frame := Transform3D(Basis(Vector3.UP, PI / 2).scaled(Vector3(1, 2, 3)), Vector3(4, 5, 6))
	check(globals.get_property(LEVEL) == 0.5, "the list's initial value, without an effect")
	check(globals.set_property(LEVEL, 2.5) == 0 and globals.set_property(ON, true) == 0 and globals.set_property(TINT, color) == 0
		and globals.set_property(PLACE, place) == 0 and globals.set_property(FRAME, frame) == 0 and globals.set_property(WIND, Vector3(4, 5, 6)) == 0, "set each type before the effect starts")
	check(globals.set_property(WIND, 1.0) not in [0, NODE_NOT_FOUND], "another type")
	check(globals.set_property(id(0x77), 1.0) == NODE_NOT_FOUND and globals.get_property(id(0x77)) == null, "an id that the project does not have")
	check(globals.set_property("Wind", 1.0) == INVALID_ARGUMENT, "a name is not an id")
	var effect: Variant = effect_of()
	var seen: Array = []
	bind(BOOM, func(event: RefCounted) -> void:
		seen.append_array([event.name, event.global_id == BOOM, event.effect, Array(event.values)])
		for property: String in ["LevelNow", "OnNow", "TintNow", "PlaceNow", "FrameNow", "WindNow", "Nope"]:
			seen.append(event.get_property(property)))
	step([effect])
	check(globals.send_signal(HIT, 7.0) == 0 and seen.is_empty(), "no handler inside the game's call")
	step([effect])
	if check(seen.size() == 11, "one Boom: %s" % [seen]):
		check(seen.slice(0, 4) == ["Boom", true, effect, [7.0]], "the event: %s" % [seen])
		check(seen[4] == 2.5 and seen[5] == 1.0, "a Float and a Bool")
		check(seen[6] is Color and seen[6].is_equal_approx(color), "a Color: %s" % [seen[6]])
		check(seen[7] is Vector3 and seen[7].is_equal_approx(place), "a place: %s" % [seen[7]])
		check(seen[8] is Transform3D and seen[8].is_equal_approx(frame), "a Matrix: %s" % [seen[8]])
		check(seen[9] == Vector3(4, 5, 6) and seen[10] == null, "numbers, and no such Output Property: %s" % [seen])
	check(globals.get_property(ON) is bool and globals.get_property(ON) and globals.get_property(TINT).is_equal_approx(color) and globals.get_property(PLACE).is_equal_approx(place)
		and globals.get_property(FRAME).is_equal_approx(frame) and globals.get_property(WIND) == Vector3(4, 5, 6), "read them back")
	for each: String in [LEVEL, ON, TINT, PLACE, FRAME, WIND]:
		check(globals.clear_property(each) == 0, "clear")
	check(globals.get_property(LEVEL) == 0.5, "the initial value again")
	finish([effect])


# #375: a rotation and a length, set, read back and read from an event; a Signal with a length.
func rotation_and_length() -> void:
	const ROTATION := 7
	const LENGTH := 8
	var turn := Quaternion.from_euler(Vector3(0.35, 0.6, 0.26))
	var world := PackedFloat64Array([turn.x, turn.y, turn.z, turn.w])
	check(globals.set_property_spatial(TURN, ROTATION, world) == 0 and globals.set_property_spatial(LEVEL, LENGTH, PackedFloat64Array([2.5])) == 0, "set a rotation and a length")
	check(globals.set_property_spatial(TURN, 6, world) == INVALID_ARGUMENT and globals.set_property_spatial(TURN, 9, world) == INVALID_ARGUMENT, "no such kind")
	var effect: Variant = effect_of()
	var seen: Array = []
	bind(BOOM, func(event: RefCounted) -> void: seen.append_array([event.values[0], event.get_property("LevelNow"), event.get_property("TurnNow")]))
	step([effect])
	check(globals.send_signal_spatial(HIT, LENGTH, PackedFloat64Array([7.0])) == 0, "send a length")
	step([effect])
	var inside := numbers(globals.get_property(TURN))
	# The effect's Z points the other way: the turns about X and Y are the other way round there.
	check(inside.size() == 4 and signf(inside[0] * inside[2]) != signf(turn.x * turn.z), "in the effect's axes: %s" % [inside])
	check(same_turn(effect.convert_coordinates(inside, ROTATION, true), turn) and globals.get_property(LEVEL) == 2.5, "read them back: %s" % [inside])
	if check(seen.size() == 3, "one Boom: %s" % [seen]):
		check(seen[0] == 7.0 and seen[1] == 2.5 and same_turn(effect.convert_coordinates(numbers(seen[2]), ROTATION, true), turn), "from the event: %s" % [seen])
	check(globals.clear_property(TURN) == 0 and globals.clear_property(LEVEL) == 0, "clear them")
	finish([effect])


func numbers(value: Variant) -> PackedFloat64Array:
	return PackedFloat64Array([value.x, value.y, value.z, value.w]) if value is Vector4 else PackedFloat64Array(value)


func same_turn(values: PackedFloat64Array, turn: Quaternion) -> bool:
	return values.size() == 4 and absf(Quaternion(values[0], values[1], values[2], values[3]).dot(turn)) > 0.99999


func handlers() -> void:
	var ages: Array = []
	var tick := func(event: RefCounted) -> void: ages.append(event.get_property("Age"))
	check(globals.bind_signal(id(0x78), tick) == NODE_NOT_FOUND and globals.bind_signal(TICK, Callable()) == INVALID_ARGUMENT, "a wrong id, and no handler")
	bind(TICK, tick)
	bind(TICK, tick)
	var effect: Variant = effect_of()
	step([effect])
	check(ages.size() == 2 and is_equal_approx(ages[0], 1.0 / 120) and is_equal_approx(ages[1], 2.0 / 120), "two steps in one frame, each with its own value: %s" % [ages])

	var kept: Array = []
	var late := ["not called"]
	var first := func(_event: RefCounted) -> void: order += "a"
	var last := func(_event: RefCounted) -> void: order += "c"
	var second := func(event: RefCounted) -> void:
		order += "b"
		globals.unbind_signal(BOOM, first)
		bind(BOOM, last)
		event.effect.stop()
		kept.append_array([event, event.get_property("LevelNow")])
		await process_frame
		late[0] = event.get_property("LevelNow")
	var any := func(event: RefCounted) -> void:
		if event.global_id == BOOM:
			order += "."
	globals.signal_received.connect(any)
	bind(BOOM, first)
	bind(BOOM, second)
	order = ""
	globals.send_signal(HIT, 1.0)
	step([effect])
	check(order == "ab.", "in the order of binding, then signal_received: " + order)
	check(kept.size() == 2 and kept[1] == 0.5 and kept[0].get_property("LevelNow") == null, "readable after stop in the handler, not after the handler: %s" % [kept])
	await process_frame
	await process_frame
	check(late[0] == null, "nothing after an await: %s" % [late])
	order = ""
	check(effect.restart() == 0, "restart")
	effect.set_process_internal(false)
	globals.send_signal(HIT, 1.0)
	step([effect])
	check(order == "bc.", "bindings stay over a restart, and change from the next event: " + order)
	check(globals.unbind_signal(BOOM, last) == 0 and globals.unbind_signal(BOOM, last) == NODE_NOT_FOUND, "unbind")
	globals.signal_received.disconnect(any)
	finish([effect])


func several_effects() -> void:
	var one: Variant = effect_of()
	var two: Variant = effect_of()
	var senders: Array = []
	var struck: Array = []
	bind(BOOM, func(event: RefCounted) -> void: senders.append(event.effect))
	for effect: Variant in [one, two]:
		effect.bind_signal("Struck", func(event: RefCounted) -> void: struck.append(event.effect == effect and event.global_id == ""))
	step([one, two])
	globals.send_signal(HIT, 1.0)
	globals.send_signal(LIGHTNING)
	step([one, two])
	check(senders == [one, two], "both hear it once, and each is the sender of its answer: %s" % [senders])
	check(struck == [true, true], "an effect's own event names its effect and no global: %s" % [struck])
	var done: Array = []
	bind(DONE, func(event: RefCounted) -> void: done.append(event.effect))
	var ends := [two]
	senders.clear()
	bind(BOOM, func(_event: RefCounted) -> void:
		if ends:
			ends.pop_back().free())
	globals.send_signal(HIT, 2.0)
	step([one, two])
	check(senders == [one], "the Signals of an effect that a handler frees go with it (#574): %s" % [senders])
	check(one.finish() == 0, "finish")
	for index in 3: # it finishes in one of them
		one._advance(STEP)
	check(done == [one], "what the end of an effect sends: %s" % [done])
	finish([one])


# What the game sends while no effect plays is not kept for one that starts later.
func frames_without_effects() -> void:
	var booms: Array = []
	bind(BOOM, func(event: RefCounted) -> void: booms.append(event.values[0]))
	globals.set_property(LEVEL, 9.0)
	globals.send_signal(HIT, 1.0)
	await process_frame
	await process_frame
	var effect: Variant = effect_of()
	globals.send_signal(HIT, 2.0)
	step([effect])
	step([effect])
	check(booms == [2.0], "only what was sent since it plays: %s" % [booms])
	check(effect.get_property("LevelNow") == 9.0, "but the value that holds")
	# Nor for a paused one.
	effect.paused = true
	globals.send_signal(HIT, 3.0)
	await process_frame
	await process_frame
	effect.paused = false
	effect.set_process_internal(false) # the test gives the time
	globals.send_signal(HIT, 4.0)
	step([effect])
	step([effect])
	check(booms == [2.0, 4.0], "what was sent in a pause is not heard after it: %s" % [booms])
	globals.clear_property(LEVEL)
	finish([effect])


# #352 (docs/design/sound.md §2): the State Signal. The rules are Core's (StateSignalTests.cpp); here: what Godot adds.
func state_signals() -> void:
	var effect: Variant = effect_of()
	step([effect])
	var play: int = effect.get_effect_id()
	check(play != 0 and globals.find_effect(play) == effect, "it has an ID before somebody listens")
	var other: Variant = effect_of() # its frames deliver when the first one cannot advance
	var heard := [""]
	var ids: Array = [play]
	var hear := func(effect_id: int, instance_number: int, type: int, reason: int) -> void:
		if effect_id == ids[0]:
			heard[0] += ["gone", "hidden", "shown", "paused", "resumed"][type] + ["", " ended", " stopped", " owner", " failed", " off"][reason] + "; "
			check(instance_number == 0, "of the effect")
	globals.state_signal.connect(hear)
	bind(BOOM, func(event: RefCounted) -> void:
		if event.effect_id == ids[0]:
			heard[0] += "Boom; ")
	effect.bind_signal("Struck", func(event: RefCounted) -> void:
		check(event.effect_id == ids[0] and event.instance_number == 0, "an own Signal has the ID")
		heard[0] += "Struck; ")
	var expect := func(what: String, text: String, nodes: Array) -> void:
		heard[0] = ""
		step(nodes)
		step([other])
		check(heard[0] == text, "%s: %s" % [what, heard[0]])
	expect.call("nothing happened", "", [effect])
	root.remove_child(effect)
	var above := Node3D.new()
	root.add_child(above)
	above.add_child(effect)
	above.visible = false
	globals.send_signal(HIT, 1.0)
	globals.send_signal(LIGHTNING)
	expect.call("a node above it is hidden: before its Signals", "hidden; Struck; Boom; ", [effect])
	above.visible = true
	expect.call("and shown", "shown; ", [effect])
	effect.set_paused(true)
	expect.call("paused", "paused; ", [])
	effect.set_paused(false)
	effect.set_process_internal(false)
	expect.call("resumed", "resumed; ", [effect])
	effect.set_paused(true)
	effect.set_paused(false)
	effect.set_process_internal(false)
	expect.call("there and back in one frame", "", [effect])
	effect.stop()
	check(effect.get_effect_id() == 0 and globals.find_effect(play) == null, "no ID and no effect after stop")
	expect.call("stopped", "gone stopped; ", [])
	check(effect.play() == 0 and effect.get_effect_id() > play, "a new ID")
	effect.set_process_internal(false)
	ids[0] = effect.get_effect_id()
	expect.call("a new play says nothing", "", [effect])
	effect.finish()
	heard[0] = ""
	for index in 3:
		if effect.get_effect_id() != 0:
			step([effect])
	step([other])
	check(heard[0] == "gone ended; ", "ended by itself: " + heard[0])
	check(effect.play() == 0, "again")
	effect.set_process_internal(false)
	ids[0] = effect.get_effect_id()
	expect.call("plays", "", [effect])
	above.free()
	expect.call("its node is freed", "gone owner; ", [])
	globals.state_signal.disconnect(hear)
	finish([other])


func threads() -> void:
	const COUNT := 200
	var booms := [0]
	var failed := [0]
	bind(BOOM, func(_event: RefCounted) -> void: booms[0] += 1)
	var effect: Variant = effect_of()
	var thread := Thread.new()
	thread.start(func() -> void:
		for index in COUNT:
			if globals.set_property(LEVEL, float(index)) != 0 or globals.send_signal(HIT, float(index)) != 0:
				failed[0] += 1)
	while thread.is_alive():
		step([effect])
	thread.wait_to_finish()
	step([effect])
	step([effect])
	check(failed[0] == 0 and booms[0] == COUNT and globals.get_property(LEVEL) == COUNT - 1.0, "calls from another thread while effects advance: %s heard, %s failed" % [booms, failed])
	finish([effect])


func bind(signal_id: String, handler: Callable) -> void:
	check(globals.bind_signal(signal_id, handler) == 0, "bind")
	bound.append([signal_id, handler])


# The next part starts without handlers and effects.
func finish(effects: Array) -> void:
	for each: Array in bound:
		globals.unbind_signal(each[0], each[1])
	bound.clear()
	for effect: Variant in effects:
		effect.free()


# #416 (docs/design/game-seed.md §4): who takes a seed of the game, and which. The numbers are the same in every engine.
func seeds() -> void:
	const SHARED := 0x28000 # the header flags that say where the seed comes from (LbSpawnablePackage.h)
	const TRULY_RANDOM := 0x10000
	var random: Object = Engine.get_singleton("LiberaFxRandom")
	var effects: Array = []
	var play := func(flags: int) -> Variant:
		effects.append(effect_of("SignalBindings", flags))
		return effects.back()
	check(play.call(SHARED).get_instance_seed() == 0x916461b9, "a game that sets no seed starts from a fixed one: %s" % [random.get_state()])
	check(random.set_game_seed(-1) == INVALID_ARGUMENT and random.set_game_seed(5) == 0, "set the seed")
	var fire: Variant = play.call(SHARED)
	check(fire.get_instance_seed() == 0xe6b4526e, "the first: %x" % fire.get_instance_seed())
	check(play.call(0).get_instance_seed() == 0, "Use Seed takes none")
	check(play.call(TRULY_RANDOM).get_instance_seed() != play.call(TRULY_RANDOM).get_instance_seed(), "Truly Random takes none")
	check(fire.play() == 0 and fire.get_instance_seed() == 0xe6b4526e, "one that plays already keeps its seed")
	var placed: Variant = play.call(SHARED)
	check(placed.get_instance_seed() == 0xb8b7745a, "the second: %x" % placed.get_instance_seed())
	placed.seed = 77
	check(placed.override_seed and placed.restart() == 0 and placed.get_instance_seed() == 77, "override_seed: %d" % placed.get_instance_seed())
	check(saves_seed(placed), "the seed is saved with the override")
	placed.clear_seed()
	check(not saves_seed(placed), "and not without it")
	check(placed.restart() == 0 and placed.get_instance_seed() == 0xa7c8ec6f, "it took none, and without it the next one: %x" % placed.get_instance_seed())
	var state: PackedInt64Array = random.get_state()
	check(state == PackedInt64Array([5, 3, 0]), "the state: %s" % [state])
	state[1] = 1
	check(random.set_state(state) == 0 and play.call(SHARED).get_instance_seed() == 0xb8b7745a, "go on from a state")
	random.repeat_everything = true
	random.set_game_seed(5)
	check(play.call(TRULY_RANDOM).get_instance_seed() == 0x1912aa83 and play.call(SHARED).get_instance_seed() == 0xe6b4526e, "Truly Random repeats and still takes none")
	# An effect with a seed of its own and a particle system set to Truly Random: one number for the play, none with a typed seed.
	random.set_game_seed(5)
	var mixed: Variant = effect_of("TrulyRandomSystem")
	effects.append(mixed)
	check(mixed.get_instance_seed() == 0 and random.get_state() == PackedInt64Array([5, 0, 1]), "a truly random system: %d, %s" % [mixed.get_instance_seed(), random.get_state()])
	mixed.seed = 77
	check(mixed.restart() == 0 and mixed.get_instance_seed() == 77 and random.get_state() == PackedInt64Array([5, 0, 1]), "override_seed stands in for it: %s" % [random.get_state()])
	random.repeat_everything = false
	# An effect with a seed of its own in which a Random node is Shared: one number for the play, none with a typed seed.
	random.set_game_seed(5)
	var part: Variant = play.call(0x20000)
	check(part.get_instance_seed() == 0 and random.get_state()[1] == 1, "a shared part takes one: %d, %s" % [part.get_instance_seed(), random.get_state()])
	part.seed = 77
	check(part.restart() == 0 and random.get_state()[1] == 1, "and none with a typed seed: %s" % [random.get_state()])
	# A generator of the game stands in for the shared source, which goes on where it was.
	random.set_game_seed(5)
	var source := { asked = 0, inner = 0, given = 1234 }
	random.set_source(func() -> Variant:
		source.asked += 1
		if source.asked == 2:
			source.inner = fire.restart()
		return source.given)
	check(play.call(SHARED).get_instance_seed() == 1234 and play.call(0).get_instance_seed() == 0, "the generator of the game")
	check(source.asked == 1 and random.get_state()[1] == 0, "it is asked once and the shared source stands still: %s, %s" % [source, random.get_state()])
	check(play.call(SHARED).get_instance_seed() == 1234 and source.inner == BUSY and source.asked == 2, "a play inside it is refused: %s" % source)
	source.given = -1
	check(play.call(SHARED).get_instance_seed() == 0xe6b4526e, "no seed: the shared source gives it")
	source.given = "no number"
	check(play.call(SHARED).get_instance_seed() == 0xb8b7745a, "nor is a text one")
	random.clear_source()
	check(play.call(SHARED).get_instance_seed() == 0xa7c8ec6f and source.asked == 4, "back to the shared source: %s" % source)
	finish(effects)


func saves_seed(effect: Object) -> bool:
	for property: Dictionary in effect.get_property_list():
		if property.name == "seed":
			return (property.usage & PROPERTY_USAGE_STORAGE) != 0
	return false


# The test gives the time.
func effect_of(package_name := "GlobalSignals", header_flags := 0) -> Variant:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	var package: Resource = PackageScript.new()
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % package_name)
	bytes.encode_u32(20, bytes.decode_u32(20) | header_flags)
	package.package_bytes = bytes
	effect.autoplay = false
	effect.package = package
	root.add_child(effect)
	var result: int = effect.play()
	effect.set_process_internal(false)
	check(result == 0 and effect.is_playing(), "play: %d %s" % [result, effect.get_gpu_error()])
	return effect


func step(effects: Array) -> void:
	if not effects.is_empty():
		check(effects[0]._advance_together(effects.slice(1), STEP) == 0, "a step: " + effects[0].get_gpu_error())


func check(condition: bool, message: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
	return condition


static func id(first: int) -> String:
	return "%02xb2c3d4-e5f6-4789-8abc-def012345678" % first
