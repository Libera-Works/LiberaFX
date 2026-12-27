extends SceneTree

# #290 (docs/design/game-api.md §9.3): choose a global in the Inspector, an id that the list does not have, and a list that changes
# while the editor is open. Writes a small project and starts the Godot editor in it, headless; globals_picker_editor.gd checks there.
# Unreal's Libera.Runtime.GlobalPicker and Unity's LiberaGlobalPickerVerification check the same.

const PLUGIN := "[plugin]\nname=\"x\"\ndescription=\"\"\nauthor=\"\"\nversion=\"1\"\nscript=\"globals_picker_editor.gd\"\n"
const NODE := """extends Node
@export_custom(PROPERTY_HINT_NONE, "libera_global") var any: StringName
@export_custom(PROPERTY_HINT_NONE, "libera_global:input_signal") var heard: String
@export var plain: String
"""


func _initialize() -> void:
	var folder := OS.get_cmdline_user_args()[0].path_join("picker")
	DirAccess.make_dir_recursive_absolute(folder.path_join("addons/picker"))
	write(folder, "project.godot", "config_version=5\n[application]\nconfig/name=\"picker\"\n[editor_plugins]\nenabled=PackedStringArray(\"res://addons/picker/plugin.cfg\")\n[libera_fx]\nruntime/project_settings_file=\"res://project.lfxsettings\"\n")
	write(folder, "node.gd", NODE)
	write(folder, "addons/picker/plugin.cfg", PLUGIN)
	for script in ["globals_picker_editor.gd", "liberafx_globals_inspector.gd"]:
		write(folder, "addons/picker/" + script, FileAccess.get_file_as_string("res://" + script))
	var output := []
	var code: int = load("res://liberafx_test_child.gd").run(["--headless", "--editor", "--path", folder], output)
	var said := "\n".join(output)
	if code != 0 or not said.contains("GLOBALS_PICKER_EDITOR_OK"):
		print(said)
		push_error("FAIL: the picker in the Godot editor (exit code %d)" % code)
		quit(1)
		return
	print("PASS: Godot's picker for global ids: choose, an unknown id, a list that changes")
	quit(0)


func write(folder: String, name: String, text: String) -> void:
	var file := FileAccess.open(folder.path_join(name), FileAccess.WRITE)
	file.store_string(text)
	file.close()
