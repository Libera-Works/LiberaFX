extends SceneTree

# #381 (docs/design/shared-libraries.md §5.4): the record of an import cannot be read, as after a merge conflict. The Godot editor
# asks once for all effects that stopped for it. Projects of their own are opened by real editors with the LIBERA FX plugin;
# a second plugin there prints each dialog and presses its button.
# - make again: libraries and textures that were moved are found, so no file is made twice; an edited texture stays.
# - two files hold the same library: both are named, and nothing is changed.
# - later: nothing is changed. Without a window: the error of the import, no question, nothing is changed.
# Fixtures: CommentImageSmokeTests --point-set-fixtures (gpu-point-set-library-soft.lfxbundle), --procedural-fixtures
# (TextureImport.lfxp, TextureImportChanged.lfxp).

const Dialog := preload("res://liberafx_record_dialog.gd")
const BUNDLE := "effects/fire.lfxbundle"
const EFFECT := "effects/smoke.lfxp"

var bundle: PackedByteArray
var original: PackedByteArray
var changed: PackedByteArray
var work: String
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	bundle = FileAccess.get_file_as_bytes("res://gpu-point-set-library-soft.lfxbundle")
	original = FileAccess.get_file_as_bytes("res://TextureImport.lfxp")
	changed = FileAccess.get_file_as_bytes("res://TextureImportChanged.lfxp")
	work = OS.get_cmdline_user_args()[0]
	texts()
	make_again()
	lost_and_edited()
	twice()
	unchanged("later", "later")
	unchanged("headless", "")
	if failures == 0:
		print("PASS: Godot repair of an import record")
	quit(0 if failures == 0 else 1)


func texts() -> void:
	for key: String in Dialog.TEXTS:
		var both: Array = Dialog.TEXTS[key]
		check(both.size() == 2 and both[0].count("%s") == both[1].count("%s"), "'%s' is there in English and Japanese" % key)


# Two bundles with one library, and an effect with a texture: one question. All files were moved before, and all are newer.
func make_again() -> void:
	var project := make("make_again")
	put(project, "effects/ice.lfxbundle", bundle)
	import_project(project)
	var library := move(project, ".lfxpts", "mine/MyShapes")
	var picture := move(project, ".exr", "mine/Flame")
	var ids := [asset_of(project, BUNDLE), asset_of(project, EFFECT)]
	import_project(project) # the editor sees the moves
	for source in [BUNDLE, "effects/ice.lfxbundle", EFFECT]:
		break_record(project, source)
	put(project, BUNDLE, newer_bundle())
	put(project, "effects/ice.lfxbundle", newer_bundle())
	put(project, EFFECT, changed)
	var before := FileAccess.get_file_as_bytes(project.path_join(picture))
	var dialogs := open_editor(project, "yes")
	if check(dialogs.size() == 1, "make again: one dialog: %d" % dialogs.size()):
		for source in ["res://" + BUNDLE, "res://effects/ice.lfxbundle", "res://" + EFFECT]:
			check(dialogs[0].contains(source), "make again: the dialog names " + source)
	check(files_of(project, ".lfxpts") == [library], "make again: one library: %s" % [files_of(project, ".lfxpts")])
	check(files_of(project, ".exr") == [picture], "make again: one texture: %s" % [files_of(project, ".exr")])
	check([asset_of(project, BUNDLE), asset_of(project, EFFECT)] == ids and asset_of(project, "effects/ice.lfxbundle") == ids[0],
		"make again: the records name the same files as before: %s" % [ids])
	check(FileAccess.get_file_as_bytes(project.path_join(library)) == library_bytes(newer_bundle()), "make again: the library is the newer one")
	check(FileAccess.get_file_as_bytes(project.path_join(picture)) != before, "make again: the texture has the new picture")
	check(open_editor(project, "yes").is_empty(), "make again: the next start asks nothing")


# Nothing is left of the text: the texture is found by its bytes. Then the user edits it, and the record breaks again.
func lost_and_edited() -> void:
	var project := make("lost")
	DirAccess.remove_absolute(project.path_join(BUNDLE))
	import_project(project)
	var picture := move(project, ".exr", "mine/Flame")
	var id := asset_of(project, EFFECT)
	import_project(project)
	write(project, EFFECT + ".assets.tres", "<<<<<<< HEAD\n")
	touch(project, EFFECT)
	check(open_editor(project, "yes").size() == 1, "lost: one dialog")
	check(files_of(project, ".exr") == [picture] and asset_of(project, EFFECT) == id, "lost: the moved texture is found: %s" % [files_of(project, ".exr")])
	var image := Image.create(8, 8, false, Image.FORMAT_RGBAH)
	image.fill(Color(0.25, 0.5, 2, 1))
	put(project, picture, image.save_exr_to_buffer())
	import_project(project)
	break_record(project, EFFECT)
	put(project, EFFECT, changed)
	check(open_editor(project, "yes").size() == 1, "edited: one dialog")
	check(files_of(project, ".exr") == [picture] and FileAccess.get_file_as_bytes(project.path_join(picture)) == image.save_exr_to_buffer(),
		"edited: the user's picture stays: %s" % [files_of(project, ".exr")])


func twice() -> void:
	var project := make("twice")
	import_project(project)
	var library := move(project, ".lfxpts", "mine/MyShapes")
	put(project, "copy/Same.lfxpts", FileAccess.get_file_as_bytes(project.path_join(library)))
	import_project(project)
	break_record(project, BUNDLE)
	put(project, BUNDLE, newer_bundle())
	var before := state(project)
	var dialogs := open_editor(project, "yes")
	if check(dialogs.size() == 2, "twice: the question, then the answer: %d" % dialogs.size()):
		check(dialogs[1].contains("res://" + library) and dialogs[1].contains("res://copy/Same.lfxpts"), "twice: both files are named")
	check(state(project) == before, "twice: nothing is changed")


# answer "": a headless import, then a headless editor.
func unchanged(what: String, answer: String) -> void:
	var project := make(what)
	import_project(project)
	move(project, ".lfxpts", "mine/MyShapes")
	import_project(project)
	break_record(project, BUNDLE)
	put(project, BUNDLE, newer_bundle())
	var before := state(project)
	if answer.is_empty():
		var said := import_project(project, true)
		check(said.contains(BUNDLE + ".assets.tres cannot be read"), what + ": the import says why it stops")
		touch(project, BUNDLE)
		check(open_editor(project, "yes", true).is_empty(), what + ": an editor without a window asks nothing")
	else:
		check(open_editor(project, answer).size() == 1, what + ": one dialog")
	check(state(project) == before, what + ": nothing is changed")


# What a user would lose or get twice: every library, texture and record with its content.
func state(project: String) -> Dictionary:
	var result := {}
	for suffix in [".lfxpts", ".exr", ".assets.tres"]:
		for file: String in files_of(project, suffix):
			result[file] = FileAccess.get_sha256(project.path_join(file))
	return result


func make(name: String) -> String:
	var project := work.path_join(name)
	remove_tree(project)
	for folder in ["bin", ".godot"]:
		DirAccess.make_dir_recursive_absolute(project.path_join(folder))
	for file in DirAccess.get_files_at("res://bin"):
		DirAccess.copy_absolute(ProjectSettings.globalize_path("res://bin".path_join(file)), project.path_join("bin").path_join(file))
	write(project, "liberafx.gdextension", FileAccess.get_file_as_string("res://liberafx.gdextension").replace("res://icon.png", "").replace("./icon.png", ""))
	# As in a project that has opened the addon once (docs/site/troubleshooting.md#godot-first-import).
	write(project, ".godot/extension_list.cfg", "res://liberafx.gdextension\n")
	for file in DirAccess.get_files_at("res://"):
		if file.begins_with("liberafx_") and file.ends_with(".gd"):
			write(project, "addons/liberafx/" + file, FileAccess.get_file_as_string("res://" + file))
	write(project, "addons/liberafx/plugin.cfg", FileAccess.get_file_as_string("res://plugin.cfg"))
	write(project, "addons/answer/plugin.cfg", "[plugin]\nname=\"answer\"\ndescription=\"\"\nauthor=\"\"\nversion=\"1\"\nscript=\"plugin.gd\"\n")
	write(project, "addons/answer/plugin.gd", ANSWER)
	write(project, "project.godot", PROJECT)
	put(project, BUNDLE, bundle)
	put(project, EFFECT, original)
	return project


const PROJECT := """config_version=5
[application]
config/name="record"
[editor_plugins]
enabled=PackedStringArray("res://addons/liberafx/plugin.cfg", "res://addons/answer/plugin.cfg")
[rendering]
renderer/rendering_method="forward_plus"
"""

# It ends the editor when no dialog has come for a while after the last import.
const ANSWER := """@tool
extends EditorPlugin
var _still := 0.0
func _process(delta: float) -> void:
	var answer := OS.get_environment("LIBERAFX_TEST_ANSWER")
	if answer.is_empty():
		return
	var dialog: AcceptDialog = EditorInterface.get_base_control().get_node_or_null("LiberaFxRecordDialog")
	if dialog != null and dialog.visible:
		print("DIALOG " + dialog.dialog_text.c_escape())
		if dialog is ConfirmationDialog and answer == "later":
			dialog.get_cancel_button().pressed.emit()
		else:
			dialog.get_ok_button().pressed.emit()
		_still = 0.0
	_still = 0.0 if EditorInterface.get_resource_filesystem().is_scanning() else _still + minf(delta, 0.1)
	if _still > 5.0:
		get_tree().quit()
"""


# The texts of the dialogs that came.
func open_editor(project: String, answer: String, headless := false) -> Array:
	OS.set_environment("LIBERAFX_TEST_ANSWER", answer)
	var said := godot(["--path", project, "--editor", "--quit-after", "100000"], headless)
	OS.set_environment("LIBERAFX_TEST_ANSWER", "")
	return Array(said.split("\n")).filter(func(line: String) -> bool: return line.begins_with("DIALOG "))


func import_project(project: String, headless := false) -> String:
	return godot(["--path", project, "--import"], headless)


func godot(arguments: Array, headless: bool) -> String:
	var output := []
	var code: int = load("res://liberafx_test_child.gd").run((["--headless"] if headless else []) + arguments, output)
	print("--- godot %s (%d)\n%s" % [arguments, code, "\n".join(output)])
	return "\n".join(output)


# The only file with this suffix goes to another place, with what lies beside it. Returns its new path.
func move(project: String, suffix: String, to: String) -> String:
	var files := files_of(project, suffix)
	if not check(files.size() == 1, "One %s to move: %s" % [suffix, files]):
		return ""
	DirAccess.make_dir_recursive_absolute(project.path_join(to).get_base_dir())
	for more in ["", ".uid", ".import"]:
		if FileAccess.file_exists(project.path_join(files[0] + more)):
			DirAccess.rename_absolute(project.path_join(files[0] + more), project.path_join(to + suffix + more))
	return to + suffix


# A merge conflict in every row: both sides have the file, and each wrote something else.
func break_record(project: String, source: String) -> void:
	var name := source + ".assets.tres"
	var text := FileAccess.get_file_as_string(project.path_join(name))
	var line := RegEx.create_from_string("(?m)^\"(asset|written)\": .*$")
	if check(line.search(text) != null, name + " has rows to break"):
		text = line.sub(text, "<<<<<<< HEAD\n$0\n=======\n$0\n>>>>>>> theirs", true)
		write(project, name, text)


func asset_of(project: String, source: String) -> String:
	var found := RegEx.create_from_string("uid://\\w+").search_all(FileAccess.get_file_as_string(project.path_join(source + ".assets.tres")))
	return found[0].get_string() if found.size() == 1 else "%d files" % found.size()


# Without its .import file Godot imports the source again.
func touch(project: String, name: String) -> void:
	DirAccess.remove_absolute(project.path_join(name + ".import"))


func library_bytes(from: PackedByteArray) -> PackedByteArray:
	return ClassDB.class_call_static("LiberaLibraryResource", "read_bundle", from)[1]["bytes"]


# The bundle with the next revision of its library. .lfxpts: "LFPT", version, id, name, output, kind + 3, then the revision.
func newer_bundle() -> PackedByteArray:
	var bytes := bundle.duplicate()
	var at := bytes.size() - library_bytes(bytes).size() + 24
	for text in 2:
		at += 4 + bytes.decode_u32(at)
	bytes.encode_s64(at + 4, bytes.decode_s64(at + 4) + 1)
	return bytes


func files_of(project: String, suffix: String, folder := "") -> Array:
	var found := []
	for file in DirAccess.get_files_at(project.path_join(folder)):
		if file.ends_with(suffix):
			found.append(folder.path_join(file))
	for sub in DirAccess.get_directories_at(project.path_join(folder)):
		if sub != ".godot":
			found.append_array(files_of(project, suffix, folder.path_join(sub)))
	return found


func put(project: String, name: String, bytes: PackedByteArray) -> void:
	DirAccess.make_dir_recursive_absolute(project.path_join(name).get_base_dir())
	var file := FileAccess.open(project.path_join(name), FileAccess.WRITE)
	file.store_buffer(bytes)
	file.close()


func write(project: String, name: String, text: String) -> void:
	put(project, name, text.to_utf8_buffer())


func remove_tree(folder: String) -> void:
	if not DirAccess.dir_exists_absolute(folder):
		return
	var dir := DirAccess.open(folder)
	dir.include_hidden = true
	for sub in dir.get_directories():
		remove_tree(folder.path_join(sub))
	for file in dir.get_files():
		DirAccess.remove_absolute(folder.path_join(file))
	DirAccess.remove_absolute(folder)


func check(condition: bool, label: String) -> bool:
	print(("ok   " if condition else "FAIL ") + label)
	if not condition:
		failures += 1
		push_error(label)
	return condition
