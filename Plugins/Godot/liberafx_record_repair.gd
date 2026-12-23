@tool
extends RefCounted
## #381 (docs/design/shared-libraries.md §5.4): makes the record of an import (liberafx_import_record.gd) again after it could
## not be read. Only because the user said so (liberafx_record_dialog.gd): this is the only place that searches the project.
## Nothing is deleted and nothing is guessed: when two files could be the one, the record stays as it is and both are named.
## - A library is found by its id and output, wherever it is.
## - A texture has no id of its own. What is left of the broken text still names its file; else a file with the same bytes
##   that no other effect has made is taken. A file that the user edited stays the user's.

const Record := preload("liberafx_import_record.gd")
const Libraries := preload("liberafx_library_import.gd")
const TextureAssets := preload("liberafx_texture_assets.gd")


## The files of the project that a record can name: {"lfxpts": paths, "exr": paths, "records": paths}. One walk serves all
## records that are made again together.
static func files_of_project(folder := "res://", found := {}) -> Dictionary:
	if found.is_empty():
		found = {"lfxpts": [], "exr": [], "records": []}
	if FileAccess.file_exists(folder.path_join(".gdignore")):
		return found
	for file in DirAccess.get_files_at(folder):
		if file.get_extension() in ["lfxpts", "exr"]:
			found[file.get_extension()].append(folder.path_join(file))
		elif file.ends_with(Record.SUFFIX):
			found["records"].append(folder.path_join(file))
	for sub in DirAccess.get_directories_at(folder):
		if not sub.begins_with("."):
			files_of_project(folder.path_join(sub), found)
	return found


## Writes the record of source_file new. Returns {"done": the source can be imported again, "undecided": [{"name", "files"}]}:
## when something could not be decided, nothing is written.
static func make_again(source_file: String, project: Dictionary) -> Dictionary:
	var package := FileAccess.get_file_as_bytes(source_file)
	var undecided := []
	var sections := {}
	if source_file.get_extension() == "lfxbundle":
		var files: Array = ClassDB.class_call_static("LiberaLibraryResource", "read_bundle", package) if Libraries.available() else []
		if files.is_empty():
			return {"done": true, "undecided": []} # the import says what is wrong with it
		package = files[0]["bytes"]
		sections[Libraries.RECORD_SECTION] = _libraries(files, project["lfxpts"], undecided)
	sections[TextureAssets.SECTION] = _textures(source_file, package, project, undecided)
	if not undecided.is_empty():
		return {"done": false, "undecided": undecided}
	var error := Record.replace(source_file, sections)
	if error != OK:
		push_error("LIBERA FX: cannot write %s (%s), so %s is not imported." % [Record.path_of(source_file), error_string(error), source_file])
	return {"done": error == OK, "undecided": []}


static func _libraries(files: Array, candidates: Array, undecided: Array) -> Dictionary:
	var there := {}
	for path: String in candidates:
		var library: Resource = ClassDB.instantiate("LiberaLibraryResource")
		if library.set_data(FileAccess.get_file_as_bytes(path)) == 0:
			there.get_or_add(_identity(library), []).append(path)
	var rows := {}
	var slots := Libraries.slots(files[0]["bytes"])
	for file: Dictionary in files:
		var library: Resource = ClassDB.instantiate("LiberaLibraryResource")
		if int(file["kind"]) != 2 or library.set_data(file["bytes"]) != 0:
			continue
		var paths: Array = there.get(_identity(library), [])
		if paths.size() > 1:
			undecided.append({"name": "%s.%s" % [library.get_library_name(), library.get_library_output()], "files": paths})
		elif paths.size() == 1:
			rows[Libraries.slot_key(slots[int(file["slot"])])] = {"asset": Record.asset_uid(paths[0])}
	return rows


static func _identity(library: Resource) -> String:
	return "%s/%s" % [library.get_library_id(), library.get_library_output()]


static func _textures(source_file: String, package: PackedByteArray, project: Dictionary, undecided: Array) -> Dictionary:
	var rows := {}
	var text := FileAccess.get_file_as_string(Record.path_of(source_file))
	for texture: Dictionary in TextureAssets.textures(package):
		var key := "%s-%s" % [texture["effect"], texture["node"]]
		var left := _left_of(text, key)
		var ids: Array = left["asset"]
		var there := ids.filter(func(id: String) -> bool: return not Record.asset_path({"asset": id}).is_empty())
		if there.size() > 1:
			undecided.append({"name": texture["name"], "files": there.map(func(id: String) -> String: return Record.asset_path({"asset": id}))})
		elif not ids.is_empty():
			# A file that is gone keeps its row: the user deleted it, so it is not made again by itself.
			rows[key] = _row(there[0] if there.size() == 1 else ids[-1], left)
		else:
			var paths := _same_picture(source_file, package, texture, project)
			if paths.size() > 1:
				undecided.append({"name": texture["name"], "files": paths})
			elif paths.size() == 1:
				rows[key] = {"asset": Record.asset_uid(paths[0]), "content": texture["content"], "written": FileAccess.get_sha256(paths[0]), "owner": ""}
	return rows


# What the broken text still says of one texture: every value of each field, in the order of the text. After a merge conflict
# these are the values of both sides.
static func _left_of(text: String, key: String) -> Dictionary:
	var values := {"asset": [], "content": [], "written": [], "owner": []}
	for part in RegEx.create_from_string("\"%s\"\\s*:\\s*\\{([^{}]*)" % key).search_all(text):
		for field: String in values:
			for found in RegEx.create_from_string("\"%s\"\\s*:\\s*\"([^\"]*)\"" % field).search_all(part.get_string(1)):
				if not found.get_string(1) in values[field]:
					values[field].append(found.get_string(1))
	return values


# The file as one of the sides wrote it: the import may write the present picture into it. Any other bytes are the user's.
static func _row(asset: String, left: Dictionary) -> Dictionary:
	var path := Record.asset_path({"asset": asset})
	var now := FileAccess.get_sha256(path) if not path.is_empty() else ""
	var as_written: bool = now in left["written"] and not now.is_empty()
	return {"asset": asset, "content": "" if as_written or left["content"].is_empty() else left["content"][-1],
		"written": now if as_written else "", "owner": "" if left["owner"].is_empty() else left["owner"][-1]}


static func _same_picture(source_file: String, package: PackedByteArray, texture: Dictionary, project: Dictionary) -> Array:
	if project["exr"].is_empty():
		return []
	var picture := TextureAssets.bake(package, texture)
	if picture.is_empty():
		return []
	var others := {}
	for record: String in project["records"]:
		var other := record.trim_suffix(Record.SUFFIX)
		if other != source_file:
			for row: Dictionary in Record.read(other, TextureAssets.SECTION).values():
				others[Record.asset_path(row)] = true
	return project["exr"].filter(func(path: String) -> bool:
		return not others.has(path) and FileAccess.get_file_as_bytes(path) == picture)
