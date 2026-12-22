@tool
extends EditorExportPlugin
## #326, a trial (docs/design/shared-contracts.md 8.7): an exported game gets the project's GPU particle interpreter. Godot exports
## resources only, so the file that LiberaFxConverter wrote is added here, whatever the export preset's filters say. The same for
## the list of the project's globals (#290), which the LIBERA editor wrote.

const INTERPRETER_SETTING := "libera_fx/shaders/project_interpreter"
const GLOBALS_SETTING := "libera_fx/runtime/globals_list"


func _get_name() -> String:
	return "LiberaFX"


func _export_begin(_features: PackedStringArray, _is_debug: bool, _path: String, _flags: int) -> void:
	_add_named_file(INTERPRETER_SETTING, "the game would refuse the effects that use the project's shader functions")
	_add_named_file(GLOBALS_SETTING, "the game would not know the globals of effects that are not playing")


func _add_named_file(setting: String, without: String) -> void:
	var path := str(ProjectSettings.get_setting(setting, ""))
	if path.is_empty():
		return
	var bytes := FileAccess.get_file_as_bytes(path)
	if bytes.is_empty():
		push_error("Libera FX: %s (%s) is missing; %s." % [path, setting, without])
		return
	add_file(path, bytes, false)
