@tool
extends EditorExportPlugin
## #326, a trial (docs/design/shared-contracts.md 8.7): an exported game gets the project's GPU particle interpreter. Godot exports
## resources only, so the file that LiberaFxConverter wrote is added here, whatever the export preset's filters say. The same for
## every platform profile of the project (#537): runtime_profile is a path, also one that a script sets, so nothing says which of them
## the game reads. Of the LIBERA editor's project file the game gets the globals (#290) and the render target slots as two small binary
## lists, not the file itself: a game reads no JSON (#589).

const RendererCheck := preload("liberafx_renderer_check.gd")
const INTERPRETER_SETTING := "libera_fx/shaders/project_interpreter"
const PROJECT_FILE_SETTING := "libera_fx/runtime/project_settings_file"
const SLOTS_EXTENSION := ".slots" # kLbSlotBlockExtension of the extension
const GLOBALS_EXTENSION := ".globals" # kLbGlobalBlockExtension


func _get_name() -> String:
	return "LiberaFX"


func _export_begin(_features: PackedStringArray, _is_debug: bool, _path: String, _flags: int) -> void:
	_add_named_file(INTERPRETER_SETTING, "the game would refuse the effects that use the project's shader functions")
	_add_project_file()
	_add_profiles("res://")


func _export_file(path: String, _type: String, features: PackedStringArray) -> void:
	RendererCheck.warn_at_export(path, features)


func _add_named_file(setting: String, without: String) -> void:
	var path := str(ProjectSettings.get_setting(setting, ""))
	if path.is_empty():
		return
	var bytes := FileAccess.get_file_as_bytes(path)
	if bytes.is_empty():
		push_error("Libera FX: %s (%s) is missing; %s." % [path, setting, without])
		return
	add_file(path, bytes, false)


func _add_project_file() -> void:
	var path := str(ProjectSettings.get_setting(PROJECT_FILE_SETTING, ""))
	if path.is_empty():
		return
	var text := FileAccess.get_file_as_string(path)
	if text.is_empty():
		push_error("Libera FX: %s (%s) is missing; the game would have the default render target slot, and no globals of effects that are not playing."
				% [path, PROJECT_FILE_SETTING])
		return
	_add_block(path + GLOBALS_EXTENSION, "LiberaFxGlobals", "convert_list", text, "the game would not know the globals of effects that are not playing")
	_add_block(path + SLOTS_EXTENSION, "LiberaRenderTargets", "convert_slot_definitions", text, "the game would have the default render target slot")


func _add_block(path: String, type: String, convert: String, text: String, without: String) -> void:
	var block := PackedByteArray()
	if ClassDB.class_exists(type):
		block = ClassDB.class_call_static(type, convert, text)
	if block.is_empty():
		push_error("Libera FX: %s could not be made; %s." % [path, without])
		return
	add_file(path, block, false)


func _add_profiles(folder: String) -> void:
	if FileAccess.file_exists(folder.path_join(".gdignore")):
		return
	for file in DirAccess.get_files_at(folder):
		if file.get_extension().to_lower() == "lfxprofile":
			add_file(folder.path_join(file), FileAccess.get_file_as_bytes(folder.path_join(file)), false)
	for each in DirAccess.get_directories_at(folder):
		if not each.begins_with("."):
			_add_profiles(folder.path_join(each))
