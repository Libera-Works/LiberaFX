extends SceneTree

# #381/#357: the record of the assets that an import made (liberafx_import_record.gd), without an import and without the
# extension: sections of several writers in one file, no write without a change, a broken file, a moved asset and source.

const Record := preload("res://liberafx_import_record.gd")
var failed := false


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	var folder := "res://import_record_" + str(Time.get_ticks_usec())
	DirAccess.make_dir_recursive_absolute(folder.path_join("moved"))
	var source := folder.path_join("fire.lfxbundle")
	var record := Record.path_of(source)
	put(source, "source")
	put(folder.path_join("a.txt"), "a")
	check(record == source + ".assets.tres" and Record.readable(source) and Record.read(source, "libraries").is_empty(), "No file: no rows")
	check(Record.write(source, "libraries", {}) == OK and not FileAccess.file_exists(record), "No rows: no file")

	var uid := Record.asset_uid(folder.path_join("a.txt"))
	check(uid.begins_with("uid://") and Record.asset_uid(folder.path_join("a.txt")) == uid, "A file keeps its uid: " + uid)
	var rows := {"b/Out": {"asset": uid}, "a/Out": {"asset": "uid://unknown", "later": 3}}
	check(Record.write(source, "libraries", rows) == OK and Record.read(source, "libraries") == rows, "The rows are read as written")
	var text := FileAccess.get_file_as_string(record)
	check(text.find("a/Out") < text.find("b/Out") and text.contains(uid), "Sorted text: " + text)
	check(Record.write(source, "textures", {"id": {"replacement": uid, "forgotten": true}}) == OK and Record.read(source, "libraries") == rows
		and Record.read(source, "textures")["id"]["forgotten"] == true, "Another section is kept, and a row needs no asset")

	# Nothing different, also in another order: the file is not touched. A changed byte would show a write.
	put(record, FileAccess.get_file_as_string(record) + "\n; untouched\n")
	check(Record.write(source, "libraries", {"a/Out": rows["a/Out"], "b/Out": rows["b/Out"]}) == OK
		and FileAccess.get_file_as_string(record).contains("; untouched"), "No write without a change")

	check(Record.asset_path(rows["b/Out"]) == folder.path_join("a.txt"), "The asset is found")
	check(DirAccess.rename_absolute(folder.path_join("a.txt"), folder.path_join("moved/b.txt")) == OK, "Move the asset")
	ResourceUID.set_id(ResourceUID.text_to_id(uid), folder.path_join("moved/b.txt"))
	check(Record.asset_path(rows["b/Out"]) == folder.path_join("moved/b.txt"), "The asset is found where it is now")
	DirAccess.remove_absolute(folder.path_join("moved/b.txt"))
	check(Record.asset_path(rows["b/Out"]).is_empty() and Record.asset_path(rows["a/Out"]).is_empty() and Record.asset_path({}).is_empty(), "A row whose asset is gone")

	var target := folder.path_join("moved/smoke.lfxbundle")
	check(not Record.follow(source, target), "The record stays while its source is there")
	DirAccess.rename_absolute(source, target)
	check(Record.follow(source, target) and not FileAccess.file_exists(record) and Record.read(target, "libraries") == rows, "The record goes with its source")
	check(not Record.follow(source, target), "Nothing left to move")

	check(Record.write(target, "textures", {}) == OK and Record.write(target, "libraries", {}) == OK and not FileAccess.file_exists(Record.path_of(target)), "The last row takes the file with it")
	put(Record.path_of(target), "<<<<<<< a merge conflict\n")
	print("The next two errors are expected.")
	check(not Record.readable(target) and Record.write(target, "libraries", rows) == ERR_FILE_CORRUPT
		and FileAccess.get_file_as_string(Record.path_of(target)).begins_with("<<<<<<<"), "A broken record is not written over")
	remove(folder)
	if not failed:
		print("PASS: Godot import record")
	quit(1 if failed else 0)


func put(path: String, text: String) -> void:
	var out := FileAccess.open(path, FileAccess.WRITE)
	out.store_string(text)
	out.close()


func remove(folder: String) -> void:
	for name in DirAccess.get_directories_at(folder):
		remove(folder.path_join(name))
	for name in DirAccess.get_files_at(folder):
		DirAccess.remove_absolute(folder.path_join(name))
	DirAccess.remove_absolute(folder)


func check(value: bool, message: String) -> bool:
	if not value:
		failed = true
		printerr("FAIL: " + message)
	return value
