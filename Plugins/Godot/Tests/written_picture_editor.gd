@tool
extends EditorPlugin

# The part of written_picture_smoke.gd that runs inside the Godot editor, as a plugin of its small project.

const Adapter := preload("liberafx_resource_adapter.gd")
const SHEET := "res://LiberaPictures/Written_2x2.png"
const TIMEOUT := 60.0

var failures := 0
var waited := 0.0


func _enter_tree() -> void:
	run.call_deferred()


func _process(delta: float) -> void:
	waited += delta
	if waited > TIMEOUT:
		push_error("FAIL: timed out")
		get_tree().quit(1)


func run() -> void:
	await get_tree().process_frame
	while EditorInterface.get_resource_filesystem().is_scanning():
		await get_tree().process_frame
	# LIBERA FX writes the sheet while the Godot editor is open: the folder is new to it.
	var file := ProjectSettings.globalize_path(SHEET)
	DirAccess.make_dir_recursive_absolute(file.get_base_dir())
	copy("res://first.bin", file)
	var reply := ask(file)
	check(reply.get("operation") == "import" and reply.get("error") == null and reply.get("path") == SHEET, "the first import: %s" % [reply])
	while not ResourceLoader.exists(SHEET):
		await get_tree().process_frame
	check(size() == Vector2i(64, 64), "the picture has its size: %s" % [size()])
	# The same file written again: now the sheet, which written_picture_smoke.gd plays.
	copy("res://second.bin", file)
	reply = ask(file)
	check(reply.get("error") == null and reply.get("path") == SHEET, "the import again: %s" % [reply])
	check(size() == Vector2i(128, 128), "the new sheet is there at once: %s" % [size()])
	check(ask(file.get_base_dir().path_join("None.png")).get("error") != null, "a file that is not there is refused")
	check(ask(OS.get_executable_path()).get("error") != null, "a file of another place is refused")
	if failures == 0:
		print("WRITTEN_PICTURE_EDITOR_OK")
	get_tree().quit(1 if failures > 0 else 0)


func size() -> Vector2i:
	var texture := ResourceLoader.load(SHEET, "", ResourceLoader.CACHE_MODE_IGNORE) as Texture2D
	return Vector2i(texture.get_size()) if texture != null else Vector2i.ZERO


func ask(file: String) -> Dictionary:
	return JSON.parse_string(Adapter.process_request(JSON.stringify({"type": "asset_import", "requestId": "7a1d3c52-9f0e-4b8a-a1c2-3d4e5f607182", "file": file})))


func copy(from: String, to: String) -> void:
	var file := FileAccess.open(to, FileAccess.WRITE)
	file.store_buffer(FileAccess.get_file_as_bytes(from))
	file.close()


func check(condition: bool, label: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + label)
	return condition
