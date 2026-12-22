@tool
extends RefCounted
## #357 (docs/design/material-export.md, section 9): the textures of an imported effect as .exr files beside it.
## Only a Procedural Texture that does not change can be a file; the others stay inside the effect. A reimport never makes
## one twice and never writes over what the user changed. <source file>.assets.tres (liberafx_import_record.gd), section
## "textures", says which file is which texture: key "<effect id>-<node id>", fields
##   asset    uid of the file, wherever the user moves it
##   content  what the picture was made from
##   written  SHA-256 of the file as it was written: another one means that the user edited it
##   owner    uid of the other effect that made the file and writes it; "" for this one

const Record := preload("liberafx_import_record.gd")
const SECTION := "textures"
const KEEP_INSIDE_SETTING := "libera_fx/import/keep_textures_and_materials_inside"
const PLACE_OPTION := "textures_and_materials/place"
const MISSING_OPTION := "textures_and_materials/missing_files"
const REPLACE_OPTION := "textures_and_materials/replace_%s_%s"
enum Place { AS_PROJECT, BESIDE_EFFECT, INSIDE_EFFECT }
enum Missing { WARN, LEAVE_OUT, MAKE_AGAIN }


static func available() -> bool:
	return ClassDB.class_exists("LiberaTextureAssets")


## The effect's textures that do not change: {effect, node, name, content, size} each, in the order of the package.
static func textures(package_bytes: PackedByteArray) -> Array:
	return ClassDB.class_call_static("LiberaTextureAssets", "constant_textures", package_bytes) if available() else []


static func register_setting() -> void:
	if not ProjectSettings.has_setting(KEEP_INSIDE_SETTING):
		ProjectSettings.set_setting(KEEP_INSIDE_SETTING, false)
	ProjectSettings.set_initial_value(KEEP_INSIDE_SETTING, false)
	ProjectSettings.add_property_info({"name": KEEP_INSIDE_SETTING, "type": TYPE_BOOL})


## The import options of an effect: where its textures are, what to do about files that are gone, and one replacement each.
static func options(source_file: String, package_bytes: PackedByteArray) -> Array[Dictionary]:
	var result: Array[Dictionary] = []
	var all := textures(package_bytes)
	if all.is_empty():
		return result
	result.append({"name": PLACE_OPTION, "default_value": Place.AS_PROJECT, "property_hint": PROPERTY_HINT_ENUM,
		"hint_string": "As the project,Beside the effect,Inside the effect"})
	result.append({"name": MISSING_OPTION, "default_value": Missing.WARN, "property_hint": PROPERTY_HINT_ENUM,
		"hint_string": "Leave out and warn,Leave out,Make again"})
	# A node that was renamed keeps the option that the .import file has, and so the user's choice.
	var stored := ConfigFile.new()
	var names := PackedStringArray()
	if stored.load(source_file + ".import") == OK and stored.has_section("params"):
		names = stored.get_section_keys("params")
	for texture in all:
		var option: String = REPLACE_OPTION % [texture["name"], str(texture["node"]).left(8)]
		for name in names:
			if _is_replacement(name, texture):
				option = name
		result.append({"name": option, "default_value": "", "property_hint": PROPERTY_HINT_FILE,
			"hint_string": "*.exr,*.png,*.jpg,*.webp,*.tres,*.res"})
	return result


static func _is_replacement(option: String, texture: Dictionary) -> bool:
	return option.begins_with("textures_and_materials/replace_") and option.ends_with("_" + str(texture["node"]).left(8))


## Makes and updates the files of an effect and its record. import_file(path: String, is_new: bool) -> Error imports a file
## that was written. Returns the package's texture_assets: {texture binding: Texture2D}; null when the import must stop.
static func update(source_file: String, package_bytes: PackedByteArray, import_options: Dictionary, import_file: Callable) -> Variant:
	var bindings := {}
	var all := textures(package_bytes)
	if not Record.readable(source_file):
		push_error("LIBERA FX: %s cannot be read. Repair it or delete it, then import %s again." % [Record.path_of(source_file), source_file])
		return null
	var rows := Record.read(source_file, SECTION)
	if all.is_empty() and rows.is_empty():
		return bindings
	var place := int(import_options.get(PLACE_OPTION, Place.AS_PROJECT))
	var missing := int(import_options.get(MISSING_OPTION, Missing.WARN))
	var inside := place == Place.INSIDE_EFFECT
	var new_inside := inside or (place == Place.AS_PROJECT and bool(ProjectSettings.get_setting(KEEP_INSIDE_SETTING, false)))
	var obstacle := _obstacle(source_file, all)
	var kept := {}
	var left_inside := 0
	for texture in all:
		var key := "%s-%s" % [texture["effect"], texture["node"]]
		var binding := "procedural:" + str(texture["node"])
		var row: Dictionary = rows.get(key, {})
		if not row.is_empty():
			kept[key] = row
		var replacement := _replacement(source_file, import_options, texture)
		if replacement != null:
			bindings[binding] = replacement
			continue
		if inside:
			continue
		var path := Record.asset_path(row)
		if not row.is_empty() and path.is_empty() and missing != Missing.MAKE_AGAIN:
			# Gone: never made again by itself. The user deleted it, or a colleague did not commit it.
			if missing == Missing.WARN:
				push_warning(("LIBERA FX: %s: the file of the texture '%s' is gone. The effect plays with the picture inside it. " +
					"In the import settings, set Missing Files to Make Again, or to Leave Out to hear no more of it.") % [source_file, texture["name"]])
			continue
		if not path.is_empty():
			var made := _made(row, key)
			if FileAccess.get_sha256(path) != str(made.get("written", "")):
				if str(made.get("content", "")) != str(texture["content"]):
					print("LIBERA FX: %s has a new picture for %s, which you edited. Yours stays; delete the file and set Missing Files to Make Again for the new one." % [source_file, path])
				_bind(bindings, binding, path)
				continue
			if str(made.get("content", "")) == str(texture["content"]):
				_bind(bindings, binding + ":" + str(texture["content"]), path)
				continue
			if not obstacle.is_empty():
				left_inside += 1
				continue
			if str(made.get("owner", "")).is_empty():
				if _write(package_bytes, texture, path, import_file, false):
					kept[key] = _row(path, texture)
					_bind(bindings, binding + ":" + str(texture["content"]), path)
				continue
			# Another effect made it and shows another picture: this one gets its own.
		elif row.is_empty() and new_inside:
			continue
		if not obstacle.is_empty():
			left_inside += 1
			continue
		var linked := _find(source_file, key, texture)
		if linked.is_empty():
			linked = _make(source_file, package_bytes, texture, import_file)
		if linked.is_empty():
			continue
		kept[key] = linked
		_bind(bindings, binding + ":" + str(texture["content"]), Record.asset_path(linked))
	if left_inside != 0:
		print("LIBERA FX: %s: %d texture(s) stay inside the effect: %s." % [source_file, left_inside, obstacle])
	for key in rows:
		# The texture left the effect: its row goes, its file stays.
		if not kept.has(key) and not Record.asset_path(rows[key]).is_empty():
			print("LIBERA FX: %s has no use for %s any more. The file stays." % [source_file, Record.asset_path(rows[key])])
	if Record.write(source_file, SECTION, kept) != OK:
		push_error("LIBERA FX: cannot write %s." % Record.path_of(source_file))
		return null
	return bindings


## True when a file that the effect uses is gone, or was written since by the effect that made it: import it again.
## pictures: the changed files, {path: true when it was removed}.
static func is_outdated(source_file: String, pictures: Dictionary) -> bool:
	var removed := pictures.values().has(true)
	var rows := Record.read(source_file, SECTION)
	for key in rows:
		var row: Dictionary = rows[key]
		var path := Record.asset_path(row)
		if removed and path.is_empty():
			return true
		if pictures.has(path) and FileAccess.get_sha256(path) != str(row.get("written", "")):
			return true
	return false


# Why no file can be made for this effect here, or "".
static func _obstacle(source_file: String, all: Array) -> String:
	if not all.is_empty() and str(all[0]["effect"]).is_empty():
		return "its project was never saved, so it has no id. Save it and export it again"
	if not source_file.begins_with("res://"):
		return "its folder is not in the project"
	if DisplayServer.get_name() == "headless":
		return "this import runs without a window, and nobody would commit the files"
	if RenderingServer.get_rendering_device() == null:
		return "there is no RenderingDevice to draw them (Forward+ or Mobile)"
	return ""


static func _replacement(source_file: String, import_options: Dictionary, texture: Dictionary) -> Texture2D:
	for option in import_options:
		var path := str(import_options[option])
		if path.is_empty() or not _is_replacement(str(option), texture):
			continue
		var replacement := ResourceLoader.load(path) as Texture2D if ResourceLoader.exists(path) else null
		if replacement == null:
			push_warning("LIBERA FX: %s: %s is no texture, so it does not replace '%s'." % [source_file, path, texture["name"]])
		return replacement
	return null


static func _row(path: String, texture: Dictionary) -> Dictionary:
	return {"asset": Record.asset_uid(path), "content": texture["content"], "written": FileAccess.get_sha256(path), "owner": ""}


# What is known of the row's file. The effect that made it knows; when that one is gone, this one is the maker.
static func _made(row: Dictionary, key: String) -> Dictionary:
	var owner := str(row.get("owner", ""))
	if not owner.is_empty():
		var id := ResourceUID.text_to_id(owner)
		var source := ResourceUID.get_id_path(id) if ResourceUID.has_id(id) else ""
		if not source.is_empty() and FileAccess.file_exists(source):
			var theirs: Dictionary = Record.read(source, SECTION).get(key, {})
			if str(theirs.get("asset", "")) == str(row.get("asset", "")):
				theirs["owner"] = owner
				return theirs
		row = row.duplicate()
		row["owner"] = ""
	return row


# The same effect under another name in this folder has made the file from the same content: a row that links it, or {}.
# Godot has no index to ask, so nothing outside the folder is searched.
static func _find(source_file: String, key: String, texture: Dictionary) -> Dictionary:
	var folder := source_file.get_base_dir()
	for file in DirAccess.get_files_at(folder):
		if not file.ends_with(Record.SUFFIX):
			continue
		var other := folder.path_join(file.trim_suffix(Record.SUFFIX))
		if other == source_file or not FileAccess.file_exists(other):
			continue
		var row: Dictionary = Record.read(other, SECTION).get(key, {})
		var id := ResourceLoader.get_resource_uid(other)
		if str(row.get("owner", "")).is_empty() and str(row.get("content", "")) == str(texture["content"]) \
				and not Record.asset_path(row).is_empty() and id != ResourceUID.INVALID_ID:
			row["owner"] = ResourceUID.id_to_text(id)
			return row
	return {}


# A new file, named after the node. Only its first name: the record knows it by its uid. A file with the same bytes is one
# that an import made whose record is lost. Any other file of that name is the user's and is never written.
static func _make(source_file: String, package_bytes: PackedByteArray, texture: Dictionary, import_file: Callable) -> Dictionary:
	var base := "%s_%s" % [source_file.get_basename(), texture["name"]]
	var path := base + ".exr"
	var number := 2
	if FileAccess.file_exists(path):
		var picture := _bake(package_bytes, texture)
		if picture == FileAccess.get_file_as_bytes(path) and not picture.is_empty() and ResourceLoader.exists(path):
			return _row(path, texture)
	while FileAccess.file_exists(path):
		path = "%s%d.exr" % [base, number]
		number += 1
	return _row(path, texture) if _write(package_bytes, texture, path, import_file, true) else {}


static func _bake(package_bytes: PackedByteArray, texture: Dictionary) -> PackedByteArray:
	var image: Image = ClassDB.class_call_static("LiberaTextureAssets", "bake", package_bytes, texture["node"])
	return PackedByteArray() if image == null or image.is_empty() else image.save_exr_to_buffer()


static func _write(package_bytes: PackedByteArray, texture: Dictionary, path: String, import_file: Callable, is_new: bool) -> bool:
	var picture := _bake(package_bytes, texture)
	var out := FileAccess.open(path, FileAccess.WRITE) if not picture.is_empty() else null
	if out == null:
		push_warning("LIBERA FX: cannot write %s. The effect plays with the picture inside it." % path)
		return false
	out.store_buffer(picture)
	out.close()
	var error: Error = import_file.call(path, is_new)
	if error != OK:
		push_warning("LIBERA FX: %s cannot be imported (%s). The effect plays with the picture inside it." % [path, error_string(error)])
		if is_new:
			# No record names it, so the next import would make another one beside it.
			for file in [path, path + ".import"]:
				if FileAccess.file_exists(file):
					DirAccess.remove_absolute(file)
		return false
	print("LIBERA FX: %s %s." % ["made" if is_new else "updated", path])
	return true


static func _bind(bindings: Dictionary, binding: String, path: String) -> void:
	var texture := ResourceLoader.load(path) as Texture2D
	if texture != null:
		bindings[binding] = texture


## The import settings of a new file: the same picture as the effect's own, linear half floats without mip levels. Later
## they are the user's.
static func new_file_options() -> Dictionary:
	return {"compress/mode": 3, "mipmaps/generate": false, "detect_3d/compress_to": 0, "process/fix_alpha_border": false,
		"process/premult_alpha": false, "process/hdr_as_srgb": false, "process/hdr_clamp_exposure": false, "process/size_limit": 0}
