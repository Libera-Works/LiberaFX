@tool
extends EditorImportPlugin
## #244: imports a .lfxbundle (one effect and the .lfxpts files it uses) as a LiberaFxPackage resource; the libraries go
## to the project's library folder and are bound to their slots (liberafx_library_import.gd). The effect is this
## resource itself (no .lfxp is written), and a reimport updates the library files it wrote wherever they are now.

const PackageScript := preload("liberafx_package.gd")
const ResourceAdapter := preload("liberafx_resource_adapter.gd")
const Libraries := preload("liberafx_library_import.gd")
const TextureAssets := preload("liberafx_texture_assets.gd")
const RendererCheck := preload("liberafx_renderer_check.gd")


func _get_importer_name() -> String:
	return "liberafx.bundle"


func _get_visible_name() -> String:
	return "LIBERA FX Effect Bundle"


func _get_recognized_extensions() -> PackedStringArray:
	return PackedStringArray(["lfxbundle"])


func _get_save_extension() -> String:
	return "res"


func _get_resource_type() -> String:
	return "Resource"


func _get_preset_count() -> int:
	return 1


func _get_preset_name(_preset_index: int) -> String:
	return "Default"


func _get_import_order() -> int:
	return 1 # #357: after the textures


func _get_priority() -> float:
	return 1.0


func _get_import_options(path: String, _preset_index: int) -> Array[Dictionary]:
	if not Libraries.available() or not FileAccess.file_exists(path):
		return []
	var files: Array = ClassDB.class_call_static("LiberaLibraryResource", "read_bundle", FileAccess.get_file_as_bytes(path))
	if files.is_empty():
		return []
	return Libraries.slot_options(files[0]["bytes"]) + TextureAssets.options(path, files[0]["bytes"])


func _get_option_visibility(_path: String, _option_name: StringName, _options: Dictionary) -> bool:
	return true


func _import(source_file: String, save_path: String, options: Dictionary,
		_platform_variants: Array[String], _gen_files: Array[String]) -> Error:
	# The library files the previous import wrote (by uid, so after a move too): updated in place, never copied.
	var previous := "%s.%s" % [save_path, _get_save_extension()]
	var extracted := Libraries.extract_bundle(source_file, FileAccess.get_file_as_bytes(source_file), "",
		Libraries.recorded_libraries(previous))
	if extracted.is_empty():
		return ERR_INVALID_DATA
	var bytes: PackedByteArray = extracted["package"]
	var textures: Variant = TextureAssets.update(source_file, bytes, options, _import_picture)
	if textures == null:
		return ERR_FILE_CORRUPT
	var pkg: Resource = PackageScript.new()
	pkg.set("texture_assets", textures)
	pkg.set("package_bytes", bytes)
	pkg.set("source_file", source_file)
	pkg.set("auto_resolved_resources", ResourceAdapter.resolve_package_resources(bytes))
	pkg.set("soft_libraries", Libraries.bind(source_file, bytes, options, extracted["libraries"]))
	pkg.set("bundle_libraries", extracted["uids"])
	RendererCheck.warn(source_file, bytes, textures)
	return ResourceSaver.save(pkg, "%s.%s" % [save_path, _get_save_extension()])


# #357: a picture that this import wrote. A picture that was there keeps its import settings.
func _import_picture(path: String, is_new: bool) -> Error:
	if is_new:
		EditorInterface.get_resource_filesystem().update_file(path) # it imports only files that it knows
	return append_import_external_resource(path, TextureAssets.new_file_options() if is_new else {}, "texture" if is_new else "")
