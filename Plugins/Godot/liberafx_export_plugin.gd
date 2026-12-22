@tool
extends EditorExportPlugin
## #326, a trial (docs/design/shared-contracts.md 8.7): an exported game gets the project's GPU particle interpreter. Godot exports
## resources only, so the file that LiberaFxConverter wrote is added here, whatever the export preset's filters say.

const INTERPRETER_SETTING := "libera_fx/shaders/project_interpreter"


func _get_name() -> String:
	return "LiberaFX"


func _export_begin(_features: PackedStringArray, _is_debug: bool, _path: String, _flags: int) -> void:
	var path := str(ProjectSettings.get_setting(INTERPRETER_SETTING, ""))
	if path.is_empty():
		return
	var bytes := FileAccess.get_file_as_bytes(path)
	if bytes.is_empty():
		push_error("Libera FX: %s (%s) is missing; the game would refuse the effects that use the project's shader functions." % [path, INTERPRETER_SETTING])
		return
	add_file(path, bytes, false)
