extends SceneTree

# #326: a project's shader function gives the right values in an exported game, not only in a project that Godot runs from its folder.
# Writes a project with the GDExtension, two effects and the project's interpreter, exports it as a .pck (--export-pack needs no
# export templates) and runs the .pck. The game compares the function with the built-in Smoothstep, which computes the same curve.
# A second export without the interpreter must refuse the effect by the pack's name: so the first one cannot pass by accident.
# Fixtures as project_shader_smoke. Requires LIBERAFX_GODOT_TEST_HOOKS; the game opens a window (it needs a RenderingDevice).

const GAME := """extends Node
const GpuParticles := preload("res://gpu_particles.generated.gd")

func particles(file: String) -> PackedByteArray:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	add_child(player)
	var bytes := FileAccess.get_file_as_bytes("res://effects/" + file)
	if bytes.is_empty():
		print("GAME_FAILED: no ", file)
		return bytes
	bytes[28] = 0
	if player._play_package(bytes) != 0:
		print("GAME_REFUSED: ", player.get_gpu_error())
		return PackedByteArray()
	player.set_process_internal(false) # playing turns it on: the steps are made by hand
	for frame in 40:
		if player._advance(1.0 / 60.0) != 0:
			print("GAME_FAILED: ", player.get_gpu_error())
			return PackedByteArray()
		await get_tree().process_frame
	var read: Dictionary = player.call("_test_read_gpu_particles", 0)
	if read.get("result", -1) != 0:
		print("GAME_FAILED: readback ", read.get("error", ""))
		return PackedByteArray()
	var state: PackedFloat32Array = read["state"]
	player.queue_free()
	return state.to_byte_array()

func _ready() -> void:
	await get_tree().process_frame # a node takes no children while it is set up
	# Files of the pack, not of the folder the test runs in.
	print("GAME_FROM_PACK: ", ProjectSettings.get_setting("application/config/name") == "exported")
	var own := await particles("game-own.lfxp")
	var plain := await particles("game-plain.lfxp")
	var alive := 0
	var changing := 0
	var worst := 0.0
	if own.size() == plain.size():
		for index in plain.size() / GpuParticles.STRIDE:
			if not GpuParticles.alive(plain, index):
				continue
			alive += 1
			var expected := GpuParticles.color(plain, index)
			var off := (expected - GpuParticles.color(own, index)).abs()
			worst = maxf(worst, off[off.max_axis_index()])
			if expected.x > 0.01 and expected.x < 0.99:
				changing += 1
		if alive > 0 and changing > 0 and worst < 1e-5:
			print("GAME_VALUES_OK")
	print("GAME particles=%d inside_the_curve=%d worst_difference=%s plain=%s" % [alive, changing, worst, not plain.is_empty()])
	get_tree().quit()
"""


func _initialize() -> void:
	var work := OS.get_cmdline_user_args()[0]
	var good := play(work.path_join("game"), true)
	print(good)
	if not good.contains("GAME_FROM_PACK: true") or not good.contains("GAME_VALUES_OK"):
		fail("The project's function does not give the built-in values in the exported game")
		return
	var without := play(work.path_join("game-without"), false)
	print(without)
	if not without.contains("GAME_REFUSED: ") or not without.contains("studio.nodes.fx") or not without.contains("plain=true"):
		fail("Without the interpreter the game must refuse the effect by its pack's name and play the other one")
		return
	print("LIBERA_PROJECT_SHADER_GAME_SMOKE_OK")
	quit(0)


func fail(message: String) -> void:
	print("FAIL: ", message) # push_error goes to another file
	push_error("FAIL: " + message)
	quit(1)


func play(folder: String, interpreter: bool) -> String:
	for child in ["bin", "effects", "fx", "addons/liberafx", ".godot"]:
		DirAccess.make_dir_recursive_absolute(folder.path_join(child))
	var setting := "shaders/project_interpreter=\"res://fx/libera-interpreter.lfxshaders\"\n" if interpreter else ""
	write(folder, "project.godot", "config_version=5\n[application]\nconfig/name=\"exported\"\nrun/main_scene=\"res://main.tscn\"\n[rendering]\nrenderer/rendering_method=\"mobile\"\n[libera_fx]\nruntime/keep_compute_shaders=false\n%s[editor_plugins]\nenabled=PackedStringArray(\"res://addons/liberafx/plugin.cfg\")\n" % setting)
	# Effects go into the pack as USAGE.txt tells: the non-resource filter. The interpreter needs no filter.
	write(folder, "export_presets.cfg", "[preset.0]\nname=\"pack\"\nplatform=\"Windows Desktop\"\nrunnable=true\nexport_filter=\"all_resources\"\ninclude_filter=\"*.lfxp\"\nexclude_filter=\"\"\n[preset.0.options]\n")
	write(folder, "main.tscn", "[gd_scene load_steps=2 format=3]\n[ext_resource type=\"Script\" path=\"res://main.gd\" id=\"1\"]\n[node name=\"Main\" type=\"Node\"]\nscript = ExtResource(\"1\")\n")
	write(folder, "main.gd", GAME)
	write(folder, ".godot/extension_list.cfg", "res://liberafx.gdextension\n")
	write(folder, "addons/liberafx/plugin.cfg", "[plugin]\nname=\"x\"\ndescription=\"\"\nauthor=\"\"\nversion=\"1\"\nscript=\"plugin.gd\"\n")
	write(folder, "addons/liberafx/plugin.gd", "@tool\nextends EditorPlugin\nvar it: EditorExportPlugin\nfunc _enter_tree() -> void:\n\tit = preload(\"liberafx_export_plugin.gd\").new()\n\tadd_export_plugin(it)\nfunc _exit_tree() -> void:\n\tremove_export_plugin(it)\n")
	for pair in [["liberafx_export_plugin.gd", "addons/liberafx/liberafx_export_plugin.gd"], ["liberafx_renderer_check.gd", "addons/liberafx/liberafx_renderer_check.gd"],
			["liberafx.gdextension", "liberafx.gdextension"], ["icon.png", "icon.png"],
			["bin/liberafx_godot.dll", "bin/liberafx_godot.dll"], ["gpu_particles.generated.gd", "gpu_particles.generated.gd"],
			["project-own.lfxp", "effects/game-own.lfxp"], ["project-plain.lfxp", "effects/game-plain.lfxp"], ["project-good.lfxshaders", "fx/libera-interpreter.lfxshaders"]]:
		var file := FileAccess.open(folder.path_join(pair[1]), FileAccess.WRITE)
		file.store_buffer(FileAccess.get_file_as_bytes("res://" + pair[0]))
		file.close()
	var pack := folder + ".pck"
	var output := []
	load("res://liberafx_test_child.gd").run(["--headless", "--path", folder, "--export-pack", "pack", pack], output)
	if not FileAccess.file_exists(pack):
		return "no pack\n" + "\n".join(output)
	output.clear()
	# The library is found beside the game, here in the bin folder of the project this test runs in.
	load("res://liberafx_test_child.gd").run(["--rendering-method", "mobile", "--fixed-fps", "60", "--main-pack", pack], output)
	return "\n".join(output)


func write(folder: String, name: String, text: String) -> void:
	var file := FileAccess.open(folder.path_join(name), FileAccess.WRITE)
	file.store_string(text)
	file.close()
