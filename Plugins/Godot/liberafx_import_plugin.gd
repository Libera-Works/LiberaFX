@tool
extends EditorImportPlugin
## Imports .lfxp compiled effect packages as LiberaFxPackage resources.

const PackageScript := preload("liberafx_package.gd")
const ResourceAdapter := preload("liberafx_resource_adapter.gd")
const Libraries := preload("liberafx_library_import.gd")


func _get_importer_name() -> String:
	return "liberafx.package"


func _get_visible_name() -> String:
	return "LIBERA FX Package"


func _get_recognized_extensions() -> PackedStringArray:
	return PackedStringArray(["lfxp"])


func _get_save_extension() -> String:
	return "res"


func _get_resource_type() -> String:
	return "Resource"


func _get_preset_count() -> int:
	return 1


func _get_preset_name(_preset_index: int) -> String:
	return "Default"


func _get_import_options(path: String, _preset_index: int) -> Array[Dictionary]:
	# #244: one option per soft Point Set library slot (the .lfxpts bound to it).
	if not FileAccess.file_exists(path):
		return []
	return Libraries.slot_options(FileAccess.get_file_as_bytes(path))


func _get_option_visibility(_path: String, _option_name: StringName, _options: Dictionary) -> bool:
	return true


func _import(source_file: String, save_path: String, options: Dictionary,
		_platform_variants: Array[String], _gen_files: Array[String]) -> Error:
	var bytes := FileAccess.get_file_as_bytes(source_file)
	if bytes.size() < 24:
		return ERR_FILE_CORRUPT
	var magic := bytes.slice(0, 4).get_string_from_ascii()
	if magic != "LFXP":
		return ERR_INVALID_DATA
	# #97: an exported package names the engine its asset references are for (Name.<engine>.lfxp);
	# the string follows the 24-byte header (u32 length, UTF-8).
	if bytes.size() >= 28:
		var length := bytes.decode_u32(24)
		if length > 0 and length <= 64 and 28 + length <= bytes.size():
			var target := bytes.slice(28, 28 + length).get_string_from_utf8()
			if target != "Godot":
				push_error("LIBERA FX: %s was exported for '%s', not Godot. Import the .godot.lfxp file the editor wrote." % [source_file, target])
				return ERR_INVALID_DATA
	var pkg: Resource = PackageScript.new()
	pkg.set("package_bytes", bytes)
	pkg.set("source_file", source_file)
	pkg.set("auto_resolved_resources", ResourceAdapter.resolve_package_resources(bytes))
	pkg.set("soft_libraries", Libraries.bind(source_file, bytes, options, {}))
	return ResourceSaver.save(pkg, "%s.%s" % [save_path, _get_save_extension()])
