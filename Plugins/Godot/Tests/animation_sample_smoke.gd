extends SceneTree

# #287, #449: the sample for effects in animations that the add-on ships, in a project of its own with nothing but the add-on, as a
# user has it: imported by a real editor pass, then played for one round at 60, at 30 and at an uneven number of frames a second.
# What has to happen when is the table in the figure's file (Humanoid.glb, written by Tools/HumanoidModel/events.py):
# - every landing of a foot starts its dust once, in that frame, on the ground where the foot is then, and nothing else starts dust;
# - every cut starts the trail once and ends it at its end; each frame in between adds one particle, in the middle of the blade as
#   it is drawn in that frame, and the way of the trail lies on the blade.
# When the sample is out of date: Tools/Write-AnimationSamples.py.

const ADDON := "Plugins/Godot"
const PROJECT := "config_version=5\n[application]\nconfig/name=\"sample\"\n[editor_plugins]\nenabled=PackedStringArray(\"res://addons/liberafx/plugin.cfg\")\n"


func _initialize() -> void:
	var arguments := OS.get_cmdline_user_args()
	var addon := arguments[0].path_join(ADDON)
	var project := arguments[1].path_join("project")
	remove_tree(project)
	var target := project.path_join("addons/liberafx")
	copy_tree("res://bin", target.path_join("bin"))
	for folder: String in ["shaders", "samples"]:
		copy_tree(addon.path_join(folder), target.path_join(folder))
	for file in DirAccess.get_files_at(addon):
		if file.get_extension() in ["gd", "cfg", "png", "gdextension"]:
			copy(addon.path_join(file), target.path_join(file))
	var trail: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(arguments[0].path_join("Editor/Assets/Samples/SwordTrail.lfxproj")))
	var blade: Dictionary = trail["Nodes"].filter(func(node: Dictionary) -> bool: return node["Name"] == "Blade")[0]
	copy("res://animation_sample_play.gd", project.path_join("play.gd"))
	var file := FileAccess.open(project.path_join("project.godot"), FileAccess.WRITE)
	file.store_string(PROJECT)
	file.close()

	var failed := 0
	var output := []
	OS.execute(OS.get_executable_path(), ["--headless", "--path", project, "--import"], output, true)
	print("--- import\n", "\n".join(output))
	if "ERROR" in "\n".join(output):
		failed += 1
		push_error("FAIL: the add-on and its sample import without an error")
	for rate: String in ["60", "30", "47"]:
		output = []
		var code := OS.execute(OS.get_executable_path(), ["--headless", "--path", project, "--fixed-fps", rate, "--script", "res://play.gd", "--", blade["Id"]], output, true)
		var said := "\n".join(output)
		print("--- %s frames a second (%d)\n%s" % [rate, code, said])
		if code != 0 or not "PASS" in said or "ERROR" in said:
			failed += 1
			push_error("FAIL: the sample at %s frames a second" % rate)
	if failed == 0:
		print("PASS: Godot animation sample")
	quit(mini(failed, 1))


func copy(from: String, to: String) -> void:
	DirAccess.make_dir_recursive_absolute(to.get_base_dir())
	var error := DirAccess.copy_absolute(ProjectSettings.globalize_path(from), to)
	if error != OK:
		push_error("FAIL: copy %s: %s" % [from, error_string(error)])


func copy_tree(from: String, to: String) -> void:
	for file in DirAccess.get_files_at(from):
		copy(from.path_join(file), to.path_join(file))
	for folder in DirAccess.get_directories_at(from):
		copy_tree(from.path_join(folder), to.path_join(folder))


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
