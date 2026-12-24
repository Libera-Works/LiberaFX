extends SceneTree

# #424: what a LiberaFxEffect node gives the effect's Input Properties to start with: the ports with the package's Initial values,
# "properties/<name>" as the Inspector shows and saves them, and the values in play. InitialValues.lfxp: Tests/InitialValueTests.cs.
# Unreal's Libera.Runtime.InitialValues and Unity's LiberaGameApiVerification check the same.

const PackageScript := preload("res://liberafx_package.gd")
const STEP := 1.0 / 60.0

var failures := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	inspector()
	plays()
	saves()
	if failures == 0:
		print("PASS: Godot initial values of Input Properties: Inspector, play, saved scene")
	quit(1 if failures > 0 else 0)


func effect_of() -> Variant:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.autoplay = false
	var package: Resource = PackageScript.new()
	package.package_bytes = FileAccess.get_file_as_bytes("res://InitialValues.lfxp")
	effect.package = package
	root.add_child(effect)
	return effect


func shown(effect: Variant) -> Dictionary:
	var found := {}
	for property in effect.get_property_list():
		if property["name"].begins_with("properties/"):
			found[property["name"].trim_prefix("properties/")] = property
	return found


func inspector() -> void:
	var effect: Variant = effect_of()
	var types := {"Rate": TYPE_FLOAT, "Lit": TYPE_BOOL, "Tint": TYPE_COLOR, "Size": TYPE_VECTOR2, "Offset": TYPE_VECTOR3, "Weights": TYPE_VECTOR4, "Plain": TYPE_FLOAT}
	var list := shown(effect)
	check(list.keys() == types.keys(), "the Input Properties: %s" % [list.keys()])
	for name in list:
		check(list[name]["type"] == types[name] and not (list[name]["usage"] & PROPERTY_USAGE_STORAGE), "%s has its type and is not saved" % name)
	check(effect.get("properties/Rate") == 0.25 and effect.get("properties/Lit") == true and effect.get("properties/Offset") == Vector3(1, 2, 3)
			and effect.get("properties/Tint") == Color(1, 0.5, 0.25, 1), "they show the package's Initial values")
	check(not effect.property_can_revert("properties/Offset"), "nothing to reset")
	effect.set("properties/Offset", Vector3(4, 5, 6))
	check(effect.get("properties/Offset") == Vector3(4, 5, 6) and effect.property_can_revert("properties/Offset")
			and effect.property_get_revert("properties/Offset") == Vector3(1, 2, 3), "a value of the node, with the Initial value to go back to")
	check(shown(effect)["Offset"]["usage"] & PROPERTY_USAGE_STORAGE != 0, "it is saved")
	effect.set("properties/Offset", effect.property_get_revert("properties/Offset"))
	check(not effect.property_can_revert("properties/Offset"), "reset: the node follows the package")
	for port in effect.get_game_io_ports():
		if port["name"] == "Lit":
			check(port["is_bool"] and port["initial_value"] == true, "the port says so too")
		elif port["name"] == "Target" or port["name"] == "Heard":
			check(not port.has("initial_value"), "%s has none" % port["name"])
	check(effect.set_initial_property("Target", Vector3.ONE) != 0 and effect.set_initial_property("Rate", Vector2.ONE) != 0
			and effect.set_initial_property("None", 1.0) != 0, "a place in the world, another type and another name are refused")
	effect.free()


func plays() -> void:
	var effect: Variant = effect_of()
	check(effect.set_initial_property("Rate", 0.5) == 0, "before play")
	check(effect.play() == 0, "play: " + effect.get_gpu_error())
	effect.set_process_internal(false)
	step(effect)
	check(heard(effect) == 0.5 and effect.get_property("Lit") != null, "the effect starts with it")
	effect.set("properties/Rate", 0.75)
	step(effect)
	check(heard(effect) == 0.75, "the playing effect follows")
	effect.set_property("Rate", 2.0)
	effect.set_initial_property("Rate", 0.5)
	step(effect)
	check(heard(effect) == 2.0, "the game's value counts first")
	effect.clear_property("Rate")
	step(effect)
	check(heard(effect) == 0.5, "cleared: the node's value again")
	effect.stop()
	effect.play()
	effect.set_process_internal(false)
	step(effect)
	check(heard(effect) == 0.5, "it stays over stop and play")
	effect.clear_initial_property("Rate")
	step(effect)
	check(heard(effect) == 0.25, "the package's Initial value again")
	effect.free()


# A scene sets its properties one by one, perhaps before the package.
func saves() -> void:
	var effect: Variant = effect_of()
	effect.set("properties/Lit", false)
	var scene := PackedScene.new()
	check(scene.pack(effect) == OK, "pack")
	var names := []
	for index in scene.get_state().get_node_property_count(0):
		names.append(String(scene.get_state().get_node_property_name(0, index)))
	check(names.has("properties/Lit") and not names.has("properties/Rate"), "the scene holds only what the node changes: %s" % [names])
	var copy: Variant = scene.instantiate()
	check(copy.get("properties/Lit") == false and copy.get("properties/Rate") == 0.25, "and gives it back")
	copy.free()
	effect.free()


func heard(effect: Variant) -> float:
	var value: Variant = effect.get_property("Heard")
	return value[0] if value is PackedFloat64Array or value is Array else float(value)


func step(effect: Variant) -> void:
	check(effect._advance(STEP) == 0, "a step: " + effect.get_gpu_error())


func check(condition: bool, message: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
	return condition
