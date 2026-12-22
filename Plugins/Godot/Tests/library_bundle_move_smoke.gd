extends SceneTree

# #381 (docs/design/shared-libraries.md §5.4): importing a .lfxbundle again never makes a second library, wherever the
# user has moved things. A small project of its own is imported by a real editor pass (godot --headless --import); each
# case starts from a first import, moves files as a user does, and asks a Godot that runs in the project what is there.
# - moved: the library (with its .uid) moves to another folder; the bundle is replaced by a newer one.
# - clone: the library moves, then .godot is deleted: what a colleague's fresh clone has. Then a newer bundle comes.
# - bundle_moved: without a library folder the library lies beside the bundle; the bundle moves, the library stays.
# Each time: one .lfxpts in the project, at its place, up to date, and the one the effect loads.
# Fixture: CommentImageSmokeTests --point-set-fixtures <dir> (gpu-point-set-library-soft.lfxbundle).

const IMPORTER := "liberafx_bundle_import_plugin.gd"

var bundle: PackedByteArray
var failures := 0


func _initialize() -> void:
	bundle = FileAccess.get_file_as_bytes("res://gpu-point-set-library-soft.lfxbundle")
	var work := OS.get_cmdline_user_args()[0]
	moved(work.path_join("moved"))
	clone(work.path_join("clone"))
	bundle_moved(work.path_join("bundle_moved"))
	if failures == 0:
		print("PASS: Godot library bundle after a move")
	quit(0 if failures == 0 else 1)


func moved(project: String) -> void:
	if not make(project, "res://core"):
		return
	move_library(project, "core", "mine")
	write_bundle(project, "effects/fire.lfxbundle", 1)
	expect("moved", project, "effects/fire.lfxbundle", "res://mine/MyShapes.lfxpts", 1)


func clone(project: String) -> void:
	if not make(project, "res://core"):
		return
	move_library(project, "core", "mine")
	import_project(project) # the editor sees the move, as it does when the user works in it
	remove_tree(project.path_join(".godot"))
	expect("clone", project, "effects/fire.lfxbundle", "res://mine/MyShapes.lfxpts", 0)
	write_bundle(project, "effects/fire.lfxbundle", 1)
	expect("clone, newer bundle", project, "effects/fire.lfxbundle", "res://mine/MyShapes.lfxpts", 1)


func bundle_moved(project: String) -> void:
	if not make(project, ""):
		return
	var library: String = libraries_of(project)[0]
	DirAccess.make_dir_recursive_absolute(project.path_join("other"))
	for file in DirAccess.get_files_at(project.path_join("effects")):
		if file.begins_with("fire.lfxbundle"):
			DirAccess.rename_absolute(project.path_join("effects").path_join(file), project.path_join("other").path_join(file))
	write_bundle(project, "other/fire.lfxbundle", 1)
	expect("bundle moved", project, "other/fire.lfxbundle", "res://" + library, 1)


# A project with the LIBERA FX extension and the bundle import, and its first import.
func make(project: String, library_folder: String) -> bool:
	remove_tree(project)
	var addon := project.path_join("addons/liberafx")
	DirAccess.make_dir_recursive_absolute(addon)
	DirAccess.make_dir_recursive_absolute(project.path_join("bin"))
	DirAccess.make_dir_recursive_absolute(project.path_join("effects"))
	for file in DirAccess.get_files_at("res://bin"):
		DirAccess.copy_absolute(ProjectSettings.globalize_path("res://bin".path_join(file)), project.path_join("bin").path_join(file))
	write(project, "liberafx.gdextension", FileAccess.get_file_as_string("res://liberafx.gdextension").replace("res://icon.png", "").replace("./icon.png", ""))
	for file in with_preloads(IMPORTER):
		write(project, "addons/liberafx/" + file, FileAccess.get_file_as_string("res://" + file))
	write(project, "addons/liberafx/plugin.cfg", "[plugin]\nname=\"x\"\ndescription=\"\"\nauthor=\"\"\nversion=\"1\"\nscript=\"plugin.gd\"\n")
	write(project, "addons/liberafx/plugin.gd", "@tool\nextends EditorPlugin\nvar it: EditorImportPlugin\nfunc _enter_tree() -> void:\n\tit = preload(\"liberafx_bundle_import_plugin.gd\").new()\n\tadd_import_plugin(it)\nfunc _exit_tree() -> void:\n\tremove_import_plugin(it)\n")
	write(project, "project.godot", "config_version=5\n[application]\nconfig/name=\"move\"\n[editor_plugins]\nenabled=PackedStringArray(\"res://addons/liberafx/plugin.cfg\")\n[libera_fx]\nimport/library_folder=\"%s\"\n" % library_folder)
	write(project, "look.gd", LOOK)
	write_bundle(project, "effects/fire.lfxbundle", 0)
	import_project(project)
	var libraries := libraries_of(project)
	var folder := library_folder.trim_prefix("res://") if not library_folder.is_empty() else "effects"
	return check(libraries.size() == 1 and libraries[0].begins_with(folder + "/Shapes.Sphere."),
		"%s: the first import writes one library: %s" % [project.get_file(), libraries])


# The script and every script of the plugin that it needs.
func with_preloads(script: String) -> Array[String]:
	var files: Array[String] = [script]
	var pattern := RegEx.create_from_string("preload\\(\"(liberafx_\\w+\\.gd)\"\\)")
	var next := 0
	while next < files.size():
		for found in pattern.search_all(FileAccess.get_file_as_string("res://" + files[next])):
			if not found.get_string(1) in files:
				files.append(found.get_string(1))
		next += 1
	return files


func expect(what: String, project: String, source: String, library: String, revision: int) -> void:
	import_project(project)
	var libraries := libraries_of(project)
	check(libraries.size() == 1 and "res://" + libraries[0] == library, "%s: one library, at %s: %s" % [what, library, libraries])
	var output := []
	OS.execute(OS.get_executable_path(), ["--headless", "--path", project, "-s", "res://look.gd", "--", "res://" + source], output, true)
	var said := "\n".join(output)
	var line := ""
	for each in said.split("\n"):
		if each.begins_with("BOUND "):
			line = each.strip_edges()
	check(line == "BOUND %s %d" % [library, first_revision() + revision], "%s: the effect loads it, up to date: '%s'" % [what, line])
	if line.is_empty():
		print(said)


const LOOK := "extends SceneTree\nfunc _initialize() -> void:\n\tvar effect: Resource = load(OS.get_cmdline_user_args()[0])\n\tvar library: Resource = effect.get(\"soft_libraries\")[0] if effect != null else null\n\tprint(\"BOUND %s %d\" % [library.resource_path, library.get_library_revision()] if library != null else \"BOUND nothing\")\n\tquit()\n"


func import_project(project: String) -> void:
	var output := []
	var code := OS.execute(OS.get_executable_path(), ["--headless", "--path", project, "--import"], output, true)
	print("--- import %s (%d)\n%s" % [project.get_file(), code, "\n".join(output)])


func move_library(project: String, from: String, to: String) -> void:
	DirAccess.make_dir_recursive_absolute(project.path_join(to))
	var file: String = libraries_of(project)[0]
	for suffix in ["", ".uid"]:
		check(DirAccess.rename_absolute(project.path_join(file + suffix), project.path_join(to).path_join("MyShapes.lfxpts" + suffix)) == OK,
			"Move %s%s from %s" % [file, suffix, from])


# Every .lfxpts of the project, relative to it.
func libraries_of(project: String, folder := "") -> Array[String]:
	var found: Array[String] = []
	var here := project.path_join(folder) if not folder.is_empty() else project
	for file in DirAccess.get_files_at(here):
		if file.ends_with(".lfxpts"):
			found.append(folder.path_join(file) if not folder.is_empty() else file)
	for sub in DirAccess.get_directories_at(here):
		if sub != ".godot":
			found.append_array(libraries_of(project, folder.path_join(sub) if not folder.is_empty() else sub))
	return found


# Where the library's revision is in the bundle. .lfxpts: "LFPT", version, id, name, output, kind + 3, then the revision.
func revision_offset() -> int:
	var files: Array = ClassDB.class_call_static("LiberaLibraryResource", "read_bundle", bundle)
	var library: PackedByteArray = files[1]["bytes"]
	var at := bundle.size() - library.size() + 24
	for text in 2:
		at += 4 + bundle.decode_u32(at)
	return at + 4


func first_revision() -> int:
	return bundle.decode_s64(revision_offset())


func write_bundle(project: String, name: String, newer: int) -> void:
	var bytes := bundle.duplicate()
	bytes.encode_s64(revision_offset(), first_revision() + newer)
	var file := FileAccess.open(project.path_join(name), FileAccess.WRITE)
	file.store_buffer(bytes)
	file.close()


func write(project: String, name: String, text: String) -> void:
	var file := FileAccess.open(project.path_join(name), FileAccess.WRITE)
	file.store_string(text)
	file.close()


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
