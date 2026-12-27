@tool
extends EditorExportPlugin
## #326, a trial (docs/design/shared-contracts.md 8.7): an exported game gets the project's GPU particle interpreter. Godot exports
## resources only, so the file that LiberaFxConverter wrote is added here, whatever the export preset's filters say. The same for
## the list of the project's globals (#290), which the LIBERA editor wrote, and for every platform profile of the project (#537):
## runtime_profile is a path, also one that a script sets, so nothing says which of them the game reads. The render target slots of the
## same project file go beside it as a small binary list, so the game reads no JSON for them (#589).

const INTERPRETER_SETTING := "libera_fx/shaders/project_interpreter"
const PROJECT_FILE_SETTING := "libera_fx/runtime/project_settings_file"
const SLOTS_EXTENSION := ".slots" # kLbSlotBlockExtension of the extension


func _get_name() -> String:
	return "LiberaFX"


func _export_begin(_features: PackedStringArray, _is_debug: bool, _path: String, _flags: int) -> void:
	_add_named_file(INTERPRETER_SETTING, "the game would refuse the effects that use the project's shader functions")
	_add_named_file(PROJECT_FILE_SETTING, "the game would not know the globals of effects that are not playing")
	_add_slots()
	_add_profiles("res://")


func _add_named_file(setting: String, without: String) -> void:
	var path := str(ProjectSettings.get_setting(setting, ""))
	if path.is_empty():
		return
	var bytes := FileAccess.get_file_as_bytes(path)
	if bytes.is_empty():
		push_error("Libera FX: %s (%s) is missing; %s." % [path, setting, without])
		return
	add_file(path, bytes, false)


func _add_slots() -> void:
	var path := str(ProjectSettings.get_setting(PROJECT_FILE_SETTING, ""))
	var text := "" if path.is_empty() else FileAccess.get_file_as_string(path)
	if text.is_empty():
		return # _add_named_file said it
	var block := PackedByteArray()
	if ClassDB.class_exists("LiberaRenderTargets"):
		block = ClassDB.class_call_static("LiberaRenderTargets", "convert_slot_definitions", text)
	if block.is_empty():
		push_error("Libera FX: the render target slots of %s cannot be used; the game would have the default slot." % path)
		return
	add_file(path + SLOTS_EXTENSION, block, false)


func _add_profiles(folder: String) -> void:
	if FileAccess.file_exists(folder.path_join(".gdignore")):
		return
	for file in DirAccess.get_files_at(folder):
		if file.get_extension().to_lower() == "lfxprofile":
			add_file(folder.path_join(file), FileAccess.get_file_as_bytes(folder.path_join(file)), false)
	for each in DirAccess.get_directories_at(folder):
		if not each.begins_with("."):
			_add_profiles(folder.path_join(each))
