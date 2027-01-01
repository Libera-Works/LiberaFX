extends SceneTree

# #326: the project's interpreter file reaches an exported game. Writes two small projects, exports a .pck of each (--export-pack
# needs no export templates) and asks a Godot that runs the .pck. One preset exports all resources, the other only the main scene.
# With liberafx_export_plugin.gd the file must arrive in both; what happens without it is printed. #537: the same for a platform
# profile, which no setting names; one in a folder with .gdignore stays out. #589: the render target slots of the project file, as a block.

const FILE := "libera-interpreter.lfxshaders"
const SETTINGS := '{"version":1,"renderTargetSlots":[{"name":"Glow","channels":[{},{},{},{}],"blend":"Add","clear":[0,0,0,0]}]}'
const PROFILE := "[limits]\nmaxEffects = 7\n"


func _initialize() -> void:
	var work := OS.get_cmdline_user_args()[0]
	for filter in ["all_resources", "scenes"]:
		for plugin in [true, false]:
			var found := export_and_look(work.path_join("%s-%s" % [filter, "plugin" if plugin else "plain"]), filter, plugin)
			print("PROJECT_SHADER_EXPORT filter=%s plugin=%s -> %s" % [filter, plugin, found])
			if plugin and found != "same":
				push_error("The interpreter file or the platform profile did not reach the exported game")
				quit(1)
				return
	print("LIBERA_PROJECT_SHADER_EXPORT_SMOKE_OK")
	quit(0)


func export_and_look(folder: String, filter: String, plugin: bool) -> String:
	DirAccess.make_dir_recursive_absolute(folder.path_join("addons/liberafx"))
	var enabled := "\n[editor_plugins]\nenabled=PackedStringArray(\"res://addons/liberafx/plugin.cfg\")\n" if plugin else ""
	write(folder, "project.godot", "config_version=5\n[application]\nconfig/name=\"export\"\nrun/main_scene=\"res://main.tscn\"\n[libera_fx]\nruntime/keep_compute_shaders=false\nshaders/project_interpreter=\"res://fx/%s\"\nruntime/project_settings_file=\"res://fx/project.lfxsettings\"\n%s" % [FILE, enabled])
	write(folder, "export_presets.cfg", "[preset.0]\nname=\"pack\"\nplatform=\"Windows Desktop\"\nrunnable=true\nexport_filter=\"%s\"\nexport_files=PackedStringArray(\"res://main.tscn\")\ninclude_filter=\"\"\nexclude_filter=\"\"\n[preset.0.options]\n" % filter)
	write(folder, "main.tscn", "[gd_scene load_steps=2 format=3]\n[ext_resource type=\"Script\" path=\"res://main.gd\" id=\"1\"]\n[node name=\"Main\" type=\"Node\"]\nscript = ExtResource(\"1\")\n")
	write(folder, "main.gd", "extends Node\nfunc _ready() -> void:\n\tprint(\"FILE=\", FileAccess.get_file_as_string(\"res://fx/%s\").md5_text())\n\tprint(\"PROFILE=\", FileAccess.get_file_as_string(\"res://fx/limits/Handheld.lfxprofile\").md5_text())\n\tprint(\"IGNORED=\", FileAccess.file_exists(\"res://notes/Old.lfxprofile\"))\n\tprint(\"SLOTS=\", FileAccess.get_file_as_bytes(\"res://fx/project.lfxsettings.slots\").hex_encode())\n\tprint(\"GLOBALS=\", FileAccess.get_file_as_bytes(\"res://fx/project.lfxsettings.globals\").hex_encode())\n\tprint(\"JSON=\", FileAccess.file_exists(\"res://fx/project.lfxsettings\"))\n\tget_tree().quit()\n" % FILE)
	DirAccess.make_dir_recursive_absolute(folder.path_join("fx"))
	var text := "{ \"simulate\": \"#version 450\\n\" }\n"
	write(folder, "fx/" + FILE, text)
	write(folder, "fx/project.lfxsettings", SETTINGS)
	for profile in ["fx/limits/Handheld.lfxprofile", "notes/Old.lfxprofile"]:
		DirAccess.make_dir_recursive_absolute(folder.path_join(profile).get_base_dir())
		write(folder, profile, PROFILE)
	write(folder, "notes/.gdignore", "")
	write(folder, "addons/liberafx/plugin.cfg", "[plugin]\nname=\"x\"\ndescription=\"\"\nauthor=\"\"\nversion=\"1\"\nscript=\"plugin.gd\"\n")
	write(folder, "addons/liberafx/plugin.gd", "@tool\nextends EditorPlugin\nvar it: EditorExportPlugin\nfunc _enter_tree() -> void:\n\tGDExtensionManager.load_extension(\"%s\")\n\tit = preload(\"liberafx_export_plugin.gd\").new()\n\tadd_export_plugin(it)\nfunc _exit_tree() -> void:\n\tremove_export_plugin(it)\n" % ProjectSettings.globalize_path("res://liberafx.gdextension"))
	write(folder, "addons/liberafx/liberafx_export_plugin.gd", FileAccess.get_file_as_string("res://liberafx_export_plugin.gd"))
	write(folder, "addons/liberafx/liberafx_renderer_check.gd", FileAccess.get_file_as_string("res://liberafx_renderer_check.gd"))
	var pack := folder + ".pck"
	var output := []
	var code: int = load("res://liberafx_test_child.gd").run(["--headless", "--path", folder, "--export-pack", "pack", pack], output)
	if not FileAccess.file_exists(pack):
		print("\n".join(output))
		return "no pack (%d)" % code
	output.clear()
	load("res://liberafx_test_child.gd").run(["--headless", "--main-pack", pack], output)
	var said := "\n".join(output)
	if said.contains("IGNORED=true"):
		return "a profile of a folder that Godot ignores is in the game"
	if said.contains("FILE=" + text.md5_text()):
		if not said.contains("PROFILE=" + PROFILE.md5_text()):
			return "no profile"
		if not said.contains("GLOBALS=" + "LFGI".to_ascii_buffer().hex_encode()):
			return "no globals"
		if not said.contains("JSON=false"):
			return "the project file itself is in the game"
		return "same" if said.contains("SLOTS=" + "LFRS".to_ascii_buffer().hex_encode()) and said.contains("Glow".to_ascii_buffer().hex_encode()) else "no slots"
	if said.contains("FILE=" + "".md5_text()):
		return "missing"
	return "unknown: " + said


func write(folder: String, name: String, text: String) -> void:
	var file := FileAccess.open(folder.path_join(name), FileAccess.WRITE)
	file.store_string(text)
	file.close()
