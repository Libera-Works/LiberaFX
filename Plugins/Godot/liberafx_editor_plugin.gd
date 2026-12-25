@tool
extends EditorPlugin
## LIBERA FX for the Godot editor: .lfxp import and Live Preview (#237).
## Live Preview: "Connect to LIBERA FX" finds the LIBERA FX editor running on this PC (Windows named-pipe discovery,
## as Unreal's "Connect to Libera") and plays its effect in the Godot editor's 3D viewport, among the edited scene,
## seen by the editor camera, without running the game. Nothing is added to the scene: the preview root is an
## internal, ownerless child of the editor viewport. Advanced ▸ Paste Connection is the manual path.

const ImportPluginScript := preload("liberafx_import_plugin.gd")
const BundleImportPluginScript := preload("liberafx_bundle_import_plugin.gd")
const Libraries := preload("liberafx_library_import.gd")
const TextureAssets := preload("liberafx_texture_assets.gd")
const ImportRecord := preload("liberafx_import_record.gd")
const RecordDialog := preload("liberafx_record_dialog.gd")
const ExportPluginScript := preload("liberafx_export_plugin.gd")
const GlobalsInspectorScript := preload("liberafx_globals_inspector.gd")
const LivePreviewScript := preload("liberafx_live_preview.gd")
const SETTINGS_SECTION := "liberafx_preview"
const PLACE_ORIGIN := 0
const PLACE_SELECTED := 1
## Test hook: a result path; the plugin connects through LIBERAFX_PREVIEW_DISCOVERY_PIPE, checks the preview and quits.
const TEST_ENV := "LIBERAFX_GODOT_TEST_EDITOR_PREVIEW"

var _import_plugin: EditorImportPlugin
var _bundle_import_plugin: EditorImportPlugin
var _export_plugin: EditorExportPlugin
var _globals_inspector: EditorInspectorPlugin
var _globals_wait := 0.0
var _dock: Control
var _status_label: Label
var _connect_btn: Button
var _disconnect_btn: Button
var _auto_connect: CheckBox
var _picker: OptionButton
var _placement: OptionButton
var _advanced: VBoxContainer
var _invitation_edit: TextEdit
var _pem_edit: TextEdit

var _discovery_thread: Thread
var _candidates: Array = []
var _preview_root: Node3D
var _preview_player: Node
var _preview_client: Node
var _follow: Node3D
var _test: RefCounted
var _pictures := {} # #357: {path: removed}, looked at together once no import runs (_process)
var _importing := false
var _quiet_frames := 0
var _record_dialog := RecordDialog.new() # #381


func _enter_tree() -> void:
	_import_plugin = ImportPluginScript.new()
	add_import_plugin(_import_plugin)
	# #244: .lfxbundle import and the project's library folder for its libraries.
	if not ProjectSettings.has_setting(Libraries.LIBRARY_FOLDER_SETTING):
		ProjectSettings.set_setting(Libraries.LIBRARY_FOLDER_SETTING, "")
	ProjectSettings.set_initial_value(Libraries.LIBRARY_FOLDER_SETTING, "")
	ProjectSettings.add_property_info({"name": Libraries.LIBRARY_FOLDER_SETTING, "type": TYPE_STRING, "hint": PROPERTY_HINT_DIR})
	TextureAssets.register_setting() # #357
	_bundle_import_plugin = BundleImportPluginScript.new()
	add_import_plugin(_bundle_import_plugin)
	EditorInterface.get_resource_filesystem().resources_reimporting.connect(_on_import_started)
	EditorInterface.get_resource_filesystem().resources_reimported.connect(_on_pictures_changed)
	EditorInterface.get_file_system_dock().file_removed.connect(_on_picture_removed)
	EditorInterface.get_file_system_dock().files_moved.connect(_on_file_moved)
	_export_plugin = ExportPluginScript.new() # #326
	add_export_plugin(_export_plugin)
	_globals_inspector = GlobalsInspectorScript.new() # #290
	add_inspector_plugin(_globals_inspector)
	_build_dock()
	add_control_to_bottom_panel(_dock, "LIBERA FX")
	set_process(true)
	var test_result := OS.get_environment(TEST_ENV)
	if not test_result.is_empty():
		var test_script: Script = load(get_script().resource_path.get_base_dir().path_join("liberafx_editor_preview_test.gd"))
		_test = test_script.new(self, test_result)
	elif _auto_connect.button_pressed:
		_discover.call_deferred()


func _exit_tree() -> void:
	var files := EditorInterface.get_resource_filesystem()
	if files != null and files.resources_reimported.is_connected(_on_pictures_changed):
		files.resources_reimported.disconnect(_on_pictures_changed)
		files.resources_reimporting.disconnect(_on_import_started)
	var file_dock := EditorInterface.get_file_system_dock()
	if file_dock != null and file_dock.file_removed.is_connected(_on_picture_removed):
		file_dock.file_removed.disconnect(_on_picture_removed)
	if file_dock != null and file_dock.files_moved.is_connected(_on_file_moved):
		file_dock.files_moved.disconnect(_on_file_moved)
	set_process(false)
	_join_discovery()
	_disconnect_preview()
	_record_dialog.close()
	if _dock != null:
		remove_control_from_bottom_panel(_dock)
		_dock.queue_free()
		_dock = null
	if _globals_inspector != null:
		remove_inspector_plugin(_globals_inspector)
		_globals_inspector = null
	if _export_plugin != null:
		remove_export_plugin(_export_plugin)
		_export_plugin = null
	if _import_plugin != null:
		remove_import_plugin(_import_plugin)
		_import_plugin = null
	if _bundle_import_plugin != null:
		remove_import_plugin(_bundle_import_plugin)
		_bundle_import_plugin = null


# #357: the user edited or deleted a picture that an effect uses, or the effect that made it wrote another one: the effects
# that use it are imported again, so that they show it, or their own when it is gone.
func _on_pictures_changed(paths: PackedStringArray) -> void:
	_importing = false
	for path in paths:
		if path.get_extension() == "exr":
			_pictures[path] = false


func _on_picture_removed(path: String) -> void:
	if path.get_extension() == "exr":
		_pictures[path] = true


func _on_import_started(_paths: PackedStringArray) -> void:
	_importing = true


# Many pictures at once (a fresh clone, a deleted folder) are one walk through the project. Called by _process: Godot refuses
# an import inside another one, and its progress window does not work in a deferred call. It waits some frames, because Godot
# with --import quits in the first one after its imports, and would free this plugin in the middle of another import.
func _import_effects_of_pictures() -> void:
	var pictures := _pictures
	_pictures = {}
	var files := EditorInterface.get_resource_filesystem()
	var outdated := PackedStringArray()
	var folders: Array[EditorFileSystemDirectory] = [files.get_filesystem()]
	while not folders.is_empty():
		var folder: EditorFileSystemDirectory = folders.pop_back()
		if folder == null:
			continue
		for index in folder.get_subdir_count():
			folders.append(folder.get_subdir(index))
		for index in folder.get_file_count():
			var source := folder.get_file_path(index)
			if source.get_extension() in ["lfxp", "lfxbundle"] and FileAccess.file_exists(ImportRecord.path_of(source)) \
					and TextureAssets.is_outdated(source, pictures):
				outdated.append(source)
	if not outdated.is_empty():
		files.reimport_files(outdated)


# #381: the record of an import goes with its source. After the dock is done: the user may have chosen the record too.
func _on_file_moved(old_file: String, new_file: String) -> void:
	_follow_source.call_deferred(old_file, new_file)


func _follow_source(old_file: String, new_file: String) -> void:
	if ImportRecord.follow(old_file, new_file):
		EditorInterface.get_resource_filesystem().update_file(ImportRecord.path_of(old_file))
		EditorInterface.get_resource_filesystem().update_file(ImportRecord.path_of(new_file))


func _setting(key: String, fallback: Variant) -> Variant:
	return EditorInterface.get_editor_settings().get_project_metadata(SETTINGS_SECTION, key, fallback)


func _set_setting(key: String, value: Variant) -> void:
	EditorInterface.get_editor_settings().set_project_metadata(SETTINGS_SECTION, key, value)


func _build_dock() -> void:
	_dock = VBoxContainer.new()
	_dock.custom_minimum_size = Vector2(0, 120)

	var row := HBoxContainer.new()
	_dock.add_child(row)
	_connect_btn = Button.new()
	_connect_btn.text = "Connect to LIBERA FX"
	_connect_btn.tooltip_text = "Find LIBERA FX running on this PC and connect securely. The effect plays in the 3D viewport."
	_connect_btn.pressed.connect(_discover)
	row.add_child(_connect_btn)
	_picker = OptionButton.new()
	_picker.visible = false
	_picker.tooltip_text = "Several LIBERA FX editors run on this PC: pick one."
	_picker.item_selected.connect(_connect_candidate)
	row.add_child(_picker)
	_disconnect_btn = Button.new()
	_disconnect_btn.text = "Disconnect"
	_disconnect_btn.disabled = true
	_disconnect_btn.pressed.connect(_disconnect_preview)
	row.add_child(_disconnect_btn)
	_auto_connect = CheckBox.new()
	_auto_connect.text = "Connect on startup"
	_auto_connect.button_pressed = bool(_setting("auto_connect", false))
	_auto_connect.toggled.connect(func(on: bool) -> void: _set_setting("auto_connect", on))
	row.add_child(_auto_connect)
	var place_label := Label.new()
	place_label.text = "  Place at:"
	row.add_child(place_label)
	_placement = OptionButton.new()
	_placement.add_item("World origin", PLACE_ORIGIN)
	_placement.add_item("Selected node", PLACE_SELECTED)
	_placement.tooltip_text = "Selected node: the effect follows the Node3D selected when you choose this."
	_placement.item_selected.connect(_on_placement_selected)
	row.add_child(_placement)
	var advanced_toggle := Button.new()
	advanced_toggle.text = "Advanced"
	advanced_toggle.toggle_mode = true
	advanced_toggle.toggled.connect(func(on: bool) -> void: _advanced.visible = on)
	row.add_child(advanced_toggle)

	_status_label = Label.new()
	_status_label.text = "Disconnected."
	_dock.add_child(_status_label)

	_advanced = VBoxContainer.new()
	_advanced.visible = false
	_dock.add_child(_advanced)
	var hint := Label.new()
	hint.text = "Paste Connection: copy the invitation and the certificate in LIBERA FX > Preview Connections."
	_advanced.add_child(hint)
	_invitation_edit = TextEdit.new()
	_invitation_edit.custom_minimum_size = Vector2(0, 48)
	_invitation_edit.placeholder_text = '{"type":"liberafx_preview_connection","version":1,...}'
	_advanced.add_child(_invitation_edit)
	_pem_edit = TextEdit.new()
	_pem_edit.custom_minimum_size = Vector2(0, 48)
	_pem_edit.placeholder_text = "-----BEGIN CERTIFICATE-----"
	_advanced.add_child(_pem_edit)
	var paste_row := HBoxContainer.new()
	_advanced.add_child(paste_row)
	var paste_inv := Button.new()
	paste_inv.text = "Paste Invitation"
	paste_inv.pressed.connect(func() -> void: _invitation_edit.text = DisplayServer.clipboard_get().strip_edges())
	paste_row.add_child(paste_inv)
	var paste_pem := Button.new()
	paste_pem.text = "Paste Certificate"
	paste_pem.pressed.connect(func() -> void: _pem_edit.text = DisplayServer.clipboard_get().strip_edges())
	paste_row.add_child(paste_pem)
	var manual := Button.new()
	manual.text = "Connect"
	manual.pressed.connect(func() -> void:
		_connect(_invitation_edit.text.strip_edges(), _pem_edit.text.strip_edges()))
	paste_row.add_child(manual)


## The override pipe (tests, or an editor started with a fixed pipe name).
func discovery_override() -> String:
	var name := OS.get_environment("LIBERAFX_PREVIEW_DISCOVERY_PIPE")
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--libera-preview-discovery-pipe="):
			name = arg.get_slice("=", 1)
	return name


func _discover() -> void:
	if _discovery_thread != null:
		return
	if not ClassDB.class_exists(&"LiberaPreviewDiscovery"):
		_status_label.text = "The LIBERA FX extension is not loaded."
		return
	_picker.visible = false
	_candidates = []
	_status_label.text = "Finding LIBERA FX on this PC..."
	_connect_btn.disabled = true
	var override := discovery_override()
	_discovery_thread = Thread.new()
	_discovery_thread.start(func() -> Dictionary:
		var discovery: RefCounted = ClassDB.instantiate(&"LiberaPreviewDiscovery")
		var found: Array = discovery.call("discover", override)
		return {"candidates": found, "error": str(discovery.call("get_last_error"))})


func _join_discovery() -> void:
	if _discovery_thread != null and _discovery_thread.is_started():
		_discovery_thread.wait_to_finish()
	_discovery_thread = null


func _process(delta: float) -> void:
	_globals_wait += delta
	if _globals_wait >= 1.0 and _globals_inspector != null and _globals_inspector.has_pickers():
		_globals_wait = 0.0
		_globals_inspector.refresh() # the LIBERA editor saves the list while this editor is open
	_record_dialog.tick(_importing or EditorInterface.get_resource_filesystem().is_scanning())
	if not _pictures.is_empty():
		_quiet_frames = 0 if _importing or EditorInterface.get_resource_filesystem().is_scanning() else _quiet_frames + 1
		if _quiet_frames > 10:
			_quiet_frames = 0
			_import_effects_of_pictures()
	if _discovery_thread != null and not _discovery_thread.is_alive():
		var outcome: Dictionary = _discovery_thread.wait_to_finish()
		_discovery_thread = null
		_connect_btn.disabled = false
		_candidates = outcome["candidates"]
		if _candidates.size() == 1:
			_connect_candidate(0)
		elif _candidates.is_empty():
			_status_label.text = str(outcome["error"])
		else:
			_picker.clear()
			for candidate in _candidates:
				_picker.add_item("LIBERA FX process " + str(candidate["pipe"]).trim_prefix("LiberaFX.Preview."))
			_picker.select(-1)
			_picker.visible = true
			_status_label.text = "Several LIBERA FX editors found. Pick one."
	if _preview_root != null and is_instance_valid(_preview_root):
		if _follow != null and is_instance_valid(_follow) and _follow.is_inside_tree():
			_preview_root.global_transform = _follow.global_transform
	if _test != null:
		_test.call("tick")


func _connect_candidate(index: int) -> void:
	if index < 0 or index >= _candidates.size():
		return
	var candidate: Dictionary = _candidates[index]
	_picker.visible = false
	_connect(str(candidate["invitation"]), str(candidate["certificate"]))


## Builds the preview in the editor viewport and connects.
func _connect(invitation: String, certificate: String) -> Error:
	_disconnect_preview()
	if not ClassDB.class_exists(&"LiberaFxEffect"):
		_status_label.text = "The LIBERA FX extension is not loaded."
		return ERR_UNAVAILABLE
	var viewport := EditorInterface.get_editor_viewport_3d(0)
	if viewport == null:
		_status_label.text = "Open a 3D scene to see the preview."
		return ERR_UNAVAILABLE
	_preview_root = Node3D.new()
	_preview_root.name = "LiberaFxEditorPreview"
	# Internal and ownerless: never saved, never in the Scene dock, kept across scene tabs.
	viewport.add_child(_preview_root, false, Node.INTERNAL_MODE_BACK)
	_apply_placement()
	_preview_player = ClassDB.instantiate(&"LiberaFxEffect")
	_preview_root.add_child(_preview_player)
	# Without a Controller an effect does not change the screen; one of the edited scene comes first.
	var controller: Node = ClassDB.instantiate(&"LiberaPostProcessController")
	controller.set_meta("libera_preview", true)
	_preview_root.add_child(controller)
	_preview_client = LivePreviewScript.new()
	_preview_root.add_child(_preview_client)
	_preview_client.connect("connection_closed", _on_connection_closed)
	_preview_client.connect("preview_error", _on_preview_error)
	_preview_client.connect("package_preview_ready", _on_package_ready)
	var err: Error = _preview_client.call("connect_package_local", _preview_player, invitation, certificate)
	if err != OK:
		_disconnect_preview()
		_status_label.text = "Connection failed (%s)." % error_string(err)
		return err
	_status_label.text = "Connecting to LIBERA FX..."
	_disconnect_btn.disabled = false
	return OK


func _on_placement_selected(_index: int) -> void:
	_apply_placement()


func _apply_placement() -> void:
	_follow = null
	if _placement.get_selected_id() == PLACE_SELECTED:
		for node in EditorInterface.get_selection().get_selected_nodes():
			if node is Node3D:
				_follow = node
				break
	if _preview_root != null and is_instance_valid(_preview_root):
		_preview_root.global_transform = _follow.global_transform if _follow != null else Transform3D.IDENTITY


func _disconnect_preview() -> void:
	if _preview_client != null and is_instance_valid(_preview_client):
		_preview_client.call("disconnect_preview")
	if _preview_player != null and is_instance_valid(_preview_player):
		_preview_player.call("stop")
	if _preview_root != null and is_instance_valid(_preview_root):
		_preview_root.get_parent().remove_child(_preview_root)
		_preview_root.queue_free()
	_preview_root = null
	_preview_player = null
	_preview_client = null
	if _disconnect_btn != null:
		_disconnect_btn.disabled = true
	if _status_label != null:
		_status_label.text = "Disconnected."


func _on_connection_closed() -> void:
	_disconnect_preview()
	_status_label.text = "Connection closed."


func _on_preview_error(message: String) -> void:
	_status_label.text = "Preview error: " + message


func _on_package_ready(sequence: int) -> void:
	_status_label.text = "Connected: previewing in the 3D viewport (package #%d)." % sequence
	if _test != null:
		_test.call("package_ready", sequence)


# Read by the test hook (liberafx_editor_preview_test.gd).
func preview_root() -> Node3D:
	return _preview_root


func preview_player() -> Node:
	return _preview_player


func status_text() -> String:
	return _status_label.text


func discover_now() -> void:
	_discover()
