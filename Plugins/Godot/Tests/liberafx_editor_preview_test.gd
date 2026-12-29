@tool
extends RefCounted
## #237 test hook for the Godot editor live preview, loaded by liberafx_editor_plugin.gd when
## LIBERAFX_GODOT_TEST_EDITOR_PREVIEW names a result file (driver: --godot-editor-preview). It opens res://main.tscn,
## photographs the empty 3D viewport, presses Connect (discovery through LIBERAFX_PREVIEW_DISCOVERY_PIPE), waits for
## the package, then checks: the preview root is internal and ownerless under the editor viewport, outside the
## edited scene; the player sees the editor camera; the viewport shows the effect (pixels changed). Writes the
## result as JSON and quits the editor. Before it quits, the driver asks for preview pictures over the same connection
## (#354) and writes pictures.done beside the result file. Then it stops, and the dock has to count the attempts to connect again.

const SETTLE_FRAMES := 45
const DRAW_FRAMES := 90
const TIMEOUT_FRAMES := 3600

var _plugin: EditorPlugin
var _result_path: String
var _frame := 0
var _state := "open"
var _ready_frame := -1
var _baseline: Image
var _checks: Dictionary = {}


func _init(plugin: EditorPlugin, result_path: String) -> void:
	_plugin = plugin
	_result_path = result_path


func package_ready(_sequence: int) -> void:
	if _ready_frame < 0:
		_ready_frame = _frame


func tick() -> void:
	_frame += 1
	if _frame > TIMEOUT_FRAMES:
		_finish(false, "Timed out in state '%s': %s" % [_state, _plugin.call("status_text")])
		return
	match _state:
		"open":
			EditorInterface.open_scene_from_path("res://main.tscn")
			EditorInterface.set_main_screen_editor("3D")
			_state = "settle"
		"settle":
			if _frame >= SETTLE_FRAMES:
				_baseline = _capture()
				_plugin.call("discover_now")
				_state = "connect"
		"connect":
			if _ready_frame >= 0 and _frame >= _ready_frame + DRAW_FRAMES:
				_verify()
		"pictures":
			if FileAccess.file_exists(_result_path.get_base_dir().path_join("pictures.done")):
				_frame = 0 # the time limit starts again
				_state = "reconnect"
		"reconnect":
			if str(_plugin.call("status_text")).contains("(2 of 5)"):
				_finish(true, "")


func _capture() -> Image:
	var viewport := EditorInterface.get_editor_viewport_3d(0)
	return load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), "viewport") if viewport != null else null


func _verify() -> void:
	var viewport := EditorInterface.get_editor_viewport_3d(0)
	var root: Node3D = _plugin.call("preview_root")
	var player: Node = _plugin.call("preview_player")
	if root == null or player == null:
		_finish(false, "No preview root or player after the package arrived.")
		return
	var scene := EditorInterface.get_edited_scene_root()
	_checks["internal_child_of_editor_viewport"] = root.get_parent() == viewport and root.owner == null \
			and not viewport.get_children(false).has(root)
	_checks["outside_edited_scene"] = scene == null or not scene.is_ancestor_of(root)
	var camera := player.get_viewport().get_camera_3d() if player.get_viewport() != null else null
	_checks["editor_camera"] = camera != null and camera == viewport.get_camera_3d() \
			and (scene == null or not scene.is_ancestor_of(camera))
	var image := _capture()
	var changed := 0
	if image != null and _baseline != null and image.get_size() == _baseline.get_size():
		for y in range(0, image.get_height(), 2):
			for x in range(0, image.get_width(), 2):
				var a := image.get_pixel(x, y)
				var b := _baseline.get_pixel(x, y)
				if absf(a.r - b.r) + absf(a.g - b.g) + absf(a.b - b.b) > 0.06:
					changed += 1
	_checks["changed_pixels"] = changed
	_checks["globals_picker"] = _plugin.get("_globals_inspector") is EditorInspectorPlugin # #290: globals_picker_smoke tests it
	var drawn := changed >= 20
	var ok: bool = _checks["internal_child_of_editor_viewport"] and _checks["outside_edited_scene"] \
			and _checks["editor_camera"] and _checks["globals_picker"] and drawn
	if image != null:
		image.save_png(_result_path.get_base_dir().path_join("editor-preview.png"))
	if ok:
		_state = "pictures"
	else:
		_finish(false, "Checks failed: %s" % JSON.stringify(_checks))


func _finish(ok: bool, error: String) -> void:
	if _state == "done":
		return
	_state = "done"
	var file := FileAccess.open(_result_path, FileAccess.WRITE)
	if file != null:
		file.store_string(JSON.stringify({"ok": ok, "error": error, "checks": _checks,
				"status": str(_plugin.call("status_text"))}))
		file.close()
	_plugin.get_tree().quit(0 if ok else 1)
