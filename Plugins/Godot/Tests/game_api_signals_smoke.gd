extends SceneTree

# #290 (docs/design/game-api.md §9.1), each row of its table: handlers bound to one Signal, and the Output Properties they read.
# SignalBindings.lfxp: Tests/SignalPropertyTests.cs says what it does. Unreal's Libera.Runtime.GameApi and Unity's
# LiberaGameApiVerification check the same.

const PackageScript := preload("res://liberafx_package.gd")
const STEP := 1.0 / 60.0
const INVALID_ARGUMENT := 1
const NODE_NOT_FOUND := 8

var failures := 0
var seen: Array = []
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
	reads_its_step()
	calls_in_order()
	await reads_every_type()
	stops_and_restarts()
	hears_instances()
	hears_particles()
	if failures == 0:
		print("PASS: Godot game API signals: bind_signal, its order, and the properties of an event")
	quit(1 if failures > 0 else 0)


func reads_its_step() -> void:
	var effect: Variant = effect_of()
	seen.clear()
	var age := func(event: RefCounted) -> void: seen.append(event.get_property("Age"))
	# Before the package plays any name is taken; the start warns about the one that it does not have.
	check(effect.bind_signal("One", age) == 0 and effect.bind_signal("Two", age) == 0 and effect.bind_signal("Nope", age) == 0, "bind before play")
	check(effect.bind_signal("One", Callable()) == INVALID_ARGUMENT, "no handler")
	if not play(effect):
		return
	step(effect)
	check(seen.size() == 2 and is_equal_approx(seen[0], 1.0 / 120) and is_equal_approx(seen[1], 2.0 / 120), "two steps in one frame, each with its own value: %s" % [seen])
	effect.free()


func calls_in_order() -> void:
	var effect: Variant = effect_of()
	var first := func(_event: RefCounted) -> void: order += "a"
	var late := func(_event: RefCounted) -> void: order += "c"
	var second := func(_event: RefCounted) -> void:
		order += "b"
		effect.unbind_signal("Pong", first)
		effect.bind_signal("Pong", late)
	effect.signal_received.connect(func(event: RefCounted) -> void:
		if event.name == "Pong":
			order += ".")
	if not play(effect):
		return
	check(effect.bind_signal("Pong", first) == 0 and effect.bind_signal("Pong", second) == 0 and effect.bind_signal("Pong", first) == 0, "two handlers, one of them bound twice")
	check(effect.bind_signal("pong", first) == NODE_NOT_FOUND, "a name that the effect does not have")
	order = ""
	check(effect.send_signal("Ping") == 0 and order == "", "no handler inside the game's call")
	step(effect)
	check(order == "ab.", "in the order of binding, then signal_received; each once: " + order)
	order = ""
	effect.send_signal("Ping")
	step(effect)
	check(order == "bc.", "what a handler binds and unbinds counts from the next event: " + order)
	check(effect.unbind_signal("Pong", first) == NODE_NOT_FOUND and effect.unbind_signal("Pong", late) == 0, "unbind")
	order = ""
	check(effect.restart() == 0 and effect.send_signal("Ping") == 0, "restart")
	effect.set_process_internal(false)
	step(effect)
	check(order == "b.", "a binding stays over restart: " + order)
	effect.free()


func reads_every_type() -> void:
	var effect: Variant = effect_of()
	var color := Color(0.25, 0.5, 0.75, 1)
	var place := Vector3(1, 2, 3)
	var frame := Transform3D(Basis(Vector3.UP, PI / 2).scaled(Vector3(1, 2, 3)), Vector3(4, 5, 6))
	var names := ["levelOut", "onOut", "tintOut", "placeOut", "frameOut", "Nope"]
	var late := ["not called"]
	var kept: Array = []
	seen.clear()
	if not play(effect):
		return
	effect.bind_signal("Pong", func(event: RefCounted) -> void:
		kept.append(event)
		for property: String in names:
			seen.append(event.get_property(property))
		await process_frame
		late[0] = event.get_property("levelOut"))
	check(effect.set_property("level", 2.5) == 0 and effect.set_property("on", true) == 0 and effect.set_property("tint", color) == 0
		and effect.set_property("place", place) == 0 and effect.set_property("frame", frame) == 0, "set each type")
	step(effect)
	effect.send_signal("Ping")
	step(effect)
	if check(seen.size() == names.size(), "the handler reads: %s" % [seen]):
		check(seen[0] == 2.5 and seen[1] == 1.0, "a Float and a Bool: %s" % [seen])
		check(seen[2] is Color and seen[2].is_equal_approx(color), "a Color: %s" % [seen[2]])
		check(seen[3] is Vector3 and seen[3].is_equal_approx(place), "a place: %s" % [seen[3]])
		check(seen[4] is Transform3D and seen[4].is_equal_approx(frame), "a Matrix: %s" % [seen[4]])
		check(seen[5] == null, "no such Output Property")
	await process_frame
	await process_frame
	check(late[0] == null, "nothing after an await: %s" % [late])
	var later: Array = []
	effect.signal_received.connect(func(event: RefCounted) -> void:
		if event.name == "Pong":
			later.append_array([kept[0].get_property("levelOut"), event.get_property("levelOut")]))
	effect.send_signal("Ping")
	step(effect)
	check(kept.size() == 2 and later == [null, 2.5], "an old event reads nothing in a later handler, and signal_received reads the new one: %s" % [later])
	effect.free()


func stops_and_restarts() -> void:
	var effect: Variant = effect_of()
	var reads := func(event: RefCounted) -> void: seen.append(event.get_property("levelOut"))
	var stops := func(event: RefCounted) -> void:
		effect.stop()
		seen.append(event.get_property("levelOut"))
	seen.clear()
	if not play(effect):
		return
	effect.set_property("level", 4.0)
	step(effect)
	effect.bind_signal("Pong", stops)
	effect.bind_signal("Pong", reads)
	effect.send_signal("Ping")
	effect.send_signal("Ping")
	effect._advance(STEP)
	check(seen == [4.0, 4.0] and not effect.is_playing(), "after stop the event still has its values, and the Signal that waited is dropped: %s" % [seen])

	# Restart in the handler: the event is of the play before, and its values are still there until the handler returns (#574).
	effect.unbind_signal("Pong", stops)
	effect.unbind_signal("Pong", reads)
	seen.clear()
	effect.bind_signal("Pong", func(event: RefCounted) -> void:
		seen.append(effect.restart())
		seen.append(event.get_property("levelOut")))
	if not play(effect):
		return
	effect.send_signal("Ping")
	effect._advance(STEP)
	effect.set_process_internal(false)
	check(seen == [0, 4.0] and effect.is_playing(), "after restart the event still has its values: %s" % [seen])
	step(effect)
	effect.free()


func hears_instances() -> void:
	var holder := Node3D.new()
	root.add_child(holder)
	var effect: Variant = effect_of(holder)
	seen.clear()
	if not play(effect):
		return
	check(effect.bind_signal("Report", func(event: RefCounted) -> void:
		if event.instance_id != "0":
			seen.append(event.get_property("Heat"))) == 0, "the Signal of a Spawnable Group")
	effect.send_signal("Go", 7.0)
	effect.send_signal("Go", 8.0)
	step(effect)
	step(effect)
	effect.send_signal("Ask")
	var property := ["not called"]
	effect.property_changed.connect(func(event: RefCounted) -> void: property[0] = event.get_property("Age"))
	step(effect)
	check(seen == [7.0, 8.0], "each instance's Signal reads its own value: %s" % [seen])
	check(property[0] == null, "the event of a property brings no others: %s" % [property])

	# The effect goes in a handler: no crash, and the handlers after it are not called.
	var others := [0]
	var kept := [null]
	effect.bind_signal("Pong", func(event: RefCounted) -> void:
		kept[0] = event
		holder.free())
	effect.bind_signal("Pong", func(_event: RefCounted) -> void: others[0] += 1)
	effect.send_signal("Ping")
	effect._advance(STEP)
	check(not is_instance_valid(effect) and others[0] == 0 and kept[0].get_property("levelOut") == null, "freeing the effect in a handler ends its events: %s" % [others])


# #402, ParticleSignals.lfxp (Tests/ParticleSignalTests.cs): three particles send in one step, each from its own place.
func hears_particles() -> void:
	var effect: Variant = effect_of(root, "ParticleSignals")
	var heard: Array = []
	effect.bind_signal("Hit", func(event: RefCounted) -> void: heard.append([event.values[0], event.position]))
	if not play(effect):
		return
	for frame in 3:
		step(effect)
	heard.sort_custom(func(a: Array, b: Array) -> bool: return a[0] < b[0])
	check(heard.size() == 3, "three Signals of particles: %s" % [heard])
	for index in heard.size():
		check(is_equal_approx(heard[index][0], 2.0 * (index + 1)) and is_equal_approx(heard[index][1].distance_to(heard[0][1]), float(index)),
				"each has the value and the place of its particle: %s" % [heard])
	effect.free()


func effect_of(parent: Node = root, file := "SignalBindings") -> Variant:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	var package: Resource = PackageScript.new()
	package.package_bytes = FileAccess.get_file_as_bytes("res://%s.lfxp" % file)
	effect.autoplay = false
	effect.package = package
	parent.add_child(effect)
	return effect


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
