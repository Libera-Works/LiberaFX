@tool
extends EditorInspectorPlugin
## #290 (docs/design/game-api.md §9.3): choose a global of the project by its name, in the Inspector. For an exported String or
## StringName with the hint "libera_global":
##     @export_custom(PROPERTY_HINT_NONE, "libera_global") var wind: StringName
## "libera_global:input_property", ":input_signal" or ":output_signal" offers that kind alone. The names come from the file of the
## project setting Libera Fx > Runtime > Project Settings File; what is stored is the id alone, so a rename changes nothing in the game.

const SETTING := "libera_fx/runtime/project_settings_file"
const HINT := "libera_global"
const KINDS := {"inputProperty": "Input Property", "inputSignal": "Input Signal", "outputSignal": "Output Signal"}

## The file has another content or the setting names another file. The pickers on the screen listen.
signal list_changed

## Why there is no list; empty when there is one.
var problem := ""
var _entries: Array[Dictionary] = []
var _read := ""


func _init() -> void:
	refresh()


func _can_handle(_object: Object) -> bool:
	return true


func _parse_property(_object: Object, type: Variant.Type, name: String, _hint_type: PropertyHint, hint_string: String,
		_usage_flags: int, _wide: bool) -> bool:
	if type not in [TYPE_STRING, TYPE_STRING_NAME] or not (hint_string == HINT or hint_string.begins_with(HINT + ":")):
		return false
	add_property_editor(name, Picker.new(self, hint_string.trim_prefix(HINT).trim_prefix(":").to_camel_case(), type))
	return true


## Reads the list again. The LIBERA FX plugin calls it once a second while a picker is on the screen.
func refresh() -> void:
	var path := str(ProjectSettings.get_setting(SETTING, ""))
	var text := "" if path.is_empty() else FileAccess.get_file_as_string(path)
	if path + "\n" + text == _read:
		return
	_read = path + "\n" + text
	_entries = []
	problem = ""
	if path.is_empty():
		problem = "No list of globals. Set Project Settings > Libera Fx > Runtime > Project Settings File."
	else:
		var json := JSON.new()
		if json.parse(text) != OK or not json.data is Dictionary:
			problem = "The list of globals cannot be read: " + path
		else:
			var items: Variant = json.data.get("globalGameIo", [])
			for item: Variant in items if items is Array else []:
				if item is Dictionary and item.get("id") is String and item.get("name") is String and KINDS.has(item.get("kind")):
					_entries.append(item)
	list_changed.emit()


func has_pickers() -> bool:
	return not list_changed.get_connections().is_empty()


func of_kind(kind: String) -> Array[Dictionary]:
	return _entries.filter(func(entry: Dictionary) -> bool: return kind.is_empty() or entry["kind"] == kind)


func find(id: String) -> Dictionary:
	for entry in _entries:
		if digits(entry["id"]) == digits(id):
			return entry
	return {}


## "Wind (Input Property, Vector3)". An id that the list does not have is shown as such.
func label(id: String) -> String:
	if id.is_empty():
		return "None"
	var entry := find(id)
	if entry.is_empty():
		return ("Not in the list: " if problem.is_empty() else "No list: ") + id
	var type: Variant = entry.get("type")
	return "%s (%s%s)" % [entry["name"], KINDS[entry["kind"]], ", " + type if type is String else ""]


static func digits(id: String) -> String:
	return id.to_lower().replace("-", "")


class Picker extends EditorProperty:
	var button := OptionButton.new()
	var _list: EditorInspectorPlugin
	var _kind: String
	var _type: Variant.Type
	var _shown := false # the stored id has its item

	func _init(list: EditorInspectorPlugin, kind: String, type: Variant.Type) -> void:
		_list = list
		_kind = kind
		_type = type
		button.clip_text = true
		button.fit_to_longest_item = false
		button.item_selected.connect(_choose)
		add_child(button)
		add_focusable(button)

	func _enter_tree() -> void:
		_list.list_changed.connect(_update_property)
		_list.refresh()

	func _exit_tree() -> void:
		_list.list_changed.disconnect(_update_property)

	func _set_read_only(read_only: bool) -> void:
		button.disabled = read_only

	# The first item is None. What is stored and not among the choices, an unknown id or one of another kind, has an item too.
	func _update_property() -> void:
		var object := get_edited_object()
		if object == null:
			return
		var value: Variant = object.get(get_edited_property())
		var id := "" if value == null else str(value)
		button.clear()
		_shown = false
		_add("", id)
		for entry: Dictionary in _list.of_kind(_kind):
			_add(entry["id"], id)
			button.set_item_tooltip(button.item_count - 1, str(entry.get("note", "")))
		if not _shown:
			_add(id, id)
		if button.item_count == 1 or not _list.problem.is_empty():
			button.add_item("The list has no such global." if _list.problem.is_empty() else _list.problem)
			button.set_item_disabled(button.item_count - 1, true)
		button.tooltip_text = _list.label(id)

	func _add(id: String, stored: String) -> void:
		button.add_item(_list.label(id))
		button.set_item_metadata(button.item_count - 1, id)
		if _list.digits(id) == _list.digits(stored):
			button.select(button.item_count - 1)
			_shown = true

	func _choose(index: int) -> void:
		var id: String = button.get_item_metadata(index)
		emit_changed(get_edited_property(), StringName(id) if _type == TYPE_STRING_NAME else id)
