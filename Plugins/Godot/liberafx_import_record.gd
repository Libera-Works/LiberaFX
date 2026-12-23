@tool
extends RefCounted
## #381/#357 (docs/design/shared-libraries.md §5.4): which assets the import of an effect made, in <source file>.assets.tres
## beside the source: fire.lfxbundle.assets.tres. A reimport finds them there wherever the user moved them, so it makes
## none a second time. The file belongs into version control; .godot/imported, where the imported resource is, does not.
##
## It is a plain Resource with one metadata entry, so that it opens without this plugin:
##   metadata/liberafx_assets = { section: { key: { "asset": "uid://...", more fields of the section } } }
## Sections: "libraries" (liberafx_library_import.gd), key "<library id>/<output>". One importer writes one section.

const SUFFIX := ".assets.tres"
const ENTRY := "liberafx_assets"
const HEADER := "[gd_resource type=\"Resource\" format=3]\n\n[resource]\nmetadata/%s = " % ENTRY

## The sources whose import stopped because their record cannot be read, {source: true}. The editor plugin asks the user about
## them once no import runs (liberafx_record_dialog.gd).
static var stopped := {}


static func path_of(source_file: String) -> String:
	return source_file + SUFFIX


## False when the file is there and cannot be read, for example with the marks of a merge conflict. An import must stop
## then: without the record it would make every asset again.
static func readable(source_file: String) -> bool:
	return _read_all(source_file) != null


## The rows of one section: {key: row}. {} when there is none.
static func read(source_file: String, section: String) -> Dictionary:
	var all: Variant = _read_all(source_file)
	var rows: Variant = all.get(section, {}) if all is Dictionary else {}
	return rows.duplicate(true) if rows is Dictionary else {}


## Replaces the rows of one section and keeps all others. Writes only when something is different, and removes the file
## when nothing is left. It is a plain file write: no import starts by it.
static func write(source_file: String, section: String, rows: Dictionary) -> Error:
	var before: Variant = _read_all(source_file)
	if not before is Dictionary:
		push_error("LIBERA FX: %s cannot be read, so it is not changed. Repair it or delete it." % path_of(source_file))
		return ERR_FILE_CORRUPT
	var after: Dictionary = before.duplicate(true)
	if rows.is_empty():
		after.erase(section)
	else:
		after[section] = rows
	after = _sorted(after)
	if after == before:
		return OK
	return _store(source_file, after)


static func _store(source_file: String, all: Dictionary) -> Error:
	if all.is_empty():
		return DirAccess.remove_absolute(path_of(source_file))
	var out := FileAccess.open(path_of(source_file), FileAccess.WRITE)
	if out == null:
		return FileAccess.get_open_error()
	out.store_string(HEADER + var_to_str(all) + "\n")
	out.close()
	return OK


## Puts these sections in the place of a record that cannot be read. Only when the user said so (liberafx_record_repair.gd).
static func replace(source_file: String, sections: Dictionary) -> Error:
	if readable(source_file):
		return ERR_ALREADY_EXISTS
	var all := {}
	for section: String in sections:
		if not sections[section].is_empty():
			all[section] = sections[section]
	return _store(source_file, _sorted(all))


## Where the asset of a row is now; "" when the row names none, or when it is gone.
static func asset_path(row: Dictionary) -> String:
	var id := ResourceUID.text_to_id(str(row.get("asset", "")))
	if id == ResourceUID.INVALID_ID or not ResourceUID.has_id(id):
		return ""
	var path := ResourceUID.get_id_path(id)
	return path if FileAccess.file_exists(path) else ""


## The uid:// of a file, giving it one (a .uid file beside it, as the editor does) when it has none yet.
static func asset_uid(path: String) -> String:
	var id := ResourceLoader.get_resource_uid(path)
	if id == ResourceUID.INVALID_ID and FileAccess.file_exists(path + ".uid"):
		id = ResourceUID.text_to_id(FileAccess.get_file_as_string(path + ".uid").strip_edges())
	if id == ResourceUID.INVALID_ID:
		id = ResourceUID.create_id()
		var out := FileAccess.open(path + ".uid", FileAccess.WRITE)
		if out != null:
			out.store_string(ResourceUID.id_to_text(id) + "\n")
			out.close()
	if ResourceUID.has_id(id):
		ResourceUID.set_id(id, path)
	else:
		ResourceUID.add_id(id, path)
	return ResourceUID.id_to_text(id)


## The source was moved or renamed in the editor: its record goes with it. True when there was one to move.
static func follow(old_source: String, new_source: String) -> bool:
	var from := path_of(old_source)
	var to := path_of(new_source)
	# Not over another one, and not when the user moved both together.
	if not FileAccess.file_exists(from) or FileAccess.file_exists(to) or FileAccess.file_exists(old_source):
		return false
	return DirAccess.rename_absolute(from, to) == OK


## All sections; {} without a file, null when it cannot be read.
static func _read_all(source_file: String) -> Variant:
	var path := path_of(source_file)
	if not FileAccess.file_exists(path):
		return {}
	var resource: Resource = ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE)
	if resource == null:
		return null
	var all: Variant = resource.get_meta(ENTRY, {})
	return all if all is Dictionary else null


# The same content is the same text for everybody: a record is compared and merged in version control.
static func _sorted(value: Dictionary) -> Dictionary:
	var keys := value.keys()
	keys.sort()
	var result := {}
	for key in keys:
		result[key] = _sorted(value[key]) if value[key] is Dictionary else value[key]
	return result
