@tool
extends EditorPlugin

# The part of globals_picker_smoke.gd that runs inside the Godot editor, as a plugin of its small project.

const Inspector := preload("liberafx_globals_inspector.gd")
const LIST := "res://project.lfxsettings"
const TIMEOUT := 60.0

var inspector: EditorInspectorPlugin
var failures := 0
var waited := 0.0


func _enter_tree() -> void:
	write_list("Wind")
	inspector = Inspector.new()
	add_inspector_plugin(inspector)
	run.call_deferred()


func _exit_tree() -> void:
	remove_inspector_plugin(inspector)


func _process(delta: float) -> void:
	waited += delta
	if waited > TIMEOUT:
		push_error("FAIL: timed out")
		get_tree().quit(1)


func run() -> void:
	await get_tree().process_frame
	while EditorInterface.get_resource_filesystem().is_scanning():
		await get_tree().process_frame
	var node := Node.new()
	node.set_script(load("res://node.gd"))
	add_child(node)
	var any := await show_in_inspector(node, "any")
	var heard := picker(EditorInterface.get_inspector(), "heard")
	if check(any != null and heard != null, "both fields have the picker") and check(picker(EditorInterface.get_inspector(), "plain") == null, "another String has not"):
		check(text(any) == "None", "nothing chosen: " + text(any))
		check(items(any) == ["None", "Wind (Input Property, Vector3)", "Lightning (Input Signal)", "Boom (Output Signal, Float)"], "all kinds: %s" % [items(any)])
		check(items(heard) == ["None", "Lightning (Input Signal)"], "one kind: %s" % [items(heard)])
		await choose(any, 1)
		await choose(heard, 1)
		check(node.get("any") is StringName and node.get("any") == StringName(id(0x11)) and node.get("heard") == id(0x21), "the ids are stored: %s %s" % [node.get("any"), node.get("heard")])
		check(text(any) == "Wind (Input Property, Vector3)" and text(heard) == "Lightning (Input Signal)", "the names: %s, %s" % [text(any), text(heard)])

		# The LIBERA editor saves a rename while this editor is open: the same id has the new name.
		write_list("WindDirection")
		check(inspector.has_pickers(), "the plugin looks at the file while a picker is there")
		inspector.refresh()
		check(text(any) == "WindDirection (Input Property, Vector3)" and node.get("any") == StringName(id(0x11)), "the new name: " + text(any))
		write(LIST, "{ no")
		inspector.refresh()
		check(text(any) == "No list: " + id(0x11) and not inspector.problem.is_empty(), "the id without a list: " + text(any))
		write_list("Wind")
		inspector.refresh()
		check(text(any) == "Wind (Input Property, Vector3)", "the list is back: " + text(any))
		await unknown(node)
	EditorInterface.inspect_object(null)
	await get_tree().process_frame
	check(not inspector.has_pickers(), "no picker is left")
	node.free()
	if failures == 0:
		print("GLOBALS_PICKER_EDITOR_OK")
	get_tree().quit(1 if failures > 0 else 0)


func unknown(node: Node) -> void:
	node.set("any", StringName(id(0x77)))
	node.set("heard", id(0x31)) # known, of another kind
	EditorInterface.inspect_object(null)
	var any := await show_in_inspector(node, "any")
	var heard := picker(EditorInterface.get_inspector(), "heard")
	if not check(any != null and heard != null, "the fields again"):
		return
	check(text(any) == "Not in the list: " + id(0x77), "an unknown id is shown: " + text(any))
	check(text(heard) == "Boom (Output Signal, Float)", "an id of another kind is shown: " + text(heard))
	var scene := PackedScene.new()
	check(scene.pack(node) == OK and ResourceSaver.save(scene, "res://saved.tscn") == OK, "save")
	var loaded: Node = (ResourceLoader.load("res://saved.tscn", "", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene).instantiate()
	check(loaded.get("any") == StringName(id(0x77)) and loaded.get("heard") == id(0x31), "both are kept when the scene is saved and loaded: %s %s" % [loaded.get("any"), loaded.get("heard")])
	loaded.free()
	await choose(any, 0)
	check(node.get("any") == &"", "none again: %s" % node.get("any"))


func show_in_inspector(object: Object, property: String) -> EditorProperty:
	EditorInterface.inspect_object(object)
	for frame in 120:
		await get_tree().process_frame
		var found := picker(EditorInterface.get_inspector(), property)
		if found != null:
			return found
	return null


func picker(from: Node, property: String) -> EditorProperty:
	if from is EditorProperty and from.get_edited_property() == property and from is Inspector.Picker and not from.is_queued_for_deletion():
		return from
	for child in from.get_children(true):
		var found := picker(child, property)
		if found != null:
			return found
	return null


func text(from: EditorProperty) -> String:
	return from.button.get_item_text(from.button.selected)


func items(from: EditorProperty) -> Array:
	return range(from.button.item_count).map(func(index: int) -> String: return from.button.get_item_text(index))


func choose(from: EditorProperty, index: int) -> void:
	from.button.select(index)
	from.button.item_selected.emit(index)
	for frame in 5:
		await get_tree().process_frame


func check(passed: bool, what: String) -> bool:
	if not passed:
		failures += 1
		push_error("FAIL: " + what)
	return passed


func id(first: int) -> String:
	return "%02xb2c3d4-e5f6-4789-8abc-def012345678" % first


func write_list(wind: String) -> void:
	write(LIST, JSON.stringify({"globalGameIo": [
		{"id": id(0x11), "name": wind, "kind": "inputProperty", "type": "Vector3", "initial": [1, 0, 0]},
		{"id": id(0x21), "name": "Lightning", "kind": "inputSignal"},
		{"id": id(0x31), "name": "Boom", "kind": "outputSignal", "type": "Float"}]}))


func write(path: String, content: String) -> void:
	var file := FileAccess.open(path, FileAccess.WRITE)
	file.store_string(content)
	file.close()
