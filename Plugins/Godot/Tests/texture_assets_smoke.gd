extends SceneTree

# #357 (docs/design/material-export.md, section 9): the textures of an imported effect as .exr files beside it, the same cases as in
# Unity and Unreal. Projects of their own are imported by real editor passes (godot --import, with a window: the pictures
# are drawn on the GPU); each case changes files as a user does, and asks a Godot that runs in the project what is there.
# No case makes a second file or writes over an edited one.
# Then the player: a texture that is bound for the effect's own is what is drawn.
# Fixtures: CommentImageSmokeTests --procedural-fixtures <dir> (TextureImport*.lfxp).

const FIRST := "effects/fire_Slash_Procedural_Texture.exr"
const EFFECT := "effects/fire.lfxp"
# Not more: each Godot draws on the same GPU, and a slow one must keep up.
const SIDE_BY_SIDE := 3

var original: PackedByteArray
var changed: PackedByteArray
var renamed: PackedByteArray
var two: PackedByteArray
var work: String
var failures := 0
var cases: Array[Callable] = []
var mutex := Mutex.new()


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	original = FileAccess.get_file_as_bytes("res://TextureImport.lfxp")
	changed = FileAccess.get_file_as_bytes("res://TextureImportChanged.lfxp")
	renamed = FileAccess.get_file_as_bytes("res://TextureImportRenamed.lfxp")
	two = FileAccess.get_file_as_bytes("res://TextureImportTwo.lfxp")
	work = OS.get_cmdline_user_args()[0]
	cases = [open_editor, effect_moved, settings, first_import_and_move, not_imported, two_effects, edited_and_deleted, older_project_and_names, compatibility, equal_names, new_folder]
	var workers: Array[Thread] = []
	for index in SIDE_BY_SIDE:
		workers.append(Thread.new())
		workers[-1].start(work_off)
	for worker in workers:
		while worker.is_alive():
			await process_frame
		worker.wait_to_finish()
	await drawn()
	if failures == 0:
		print("PASS: Godot textures of an effect as files")
	quit(0 if failures == 0 else 1)


# Every case has projects of its own and mostly waits for a Godot that it started (about 75 in all, one after the other three minutes).
func work_off() -> void:
	while true:
		mutex.lock()
		var case: Variant = cases.pop_front()
		mutex.unlock()
		if case == null:
			return
		var begin := Time.get_ticks_msec()
		(case as Callable).call()
		print("CASE %s: %.0f s" % [(case as Callable).get_method(), (Time.get_ticks_msec() - begin) / 1000.0])


func first_import_and_move() -> void:
	var project := make("first")
	put(project, EFFECT, original)
	import_project(project)
	expect("first import", project, [FIRST], EFFECT, FIRST, true)
	import_project(project)
	expect("opened again", project, [FIRST], EFFECT, FIRST, true)
	var written := FileAccess.get_file_as_bytes(project.path_join(FIRST))
	remove_tree(project.path_join(".godot"))
	import_project(project)
	expect("a fresh clone", project, [FIRST], EFFECT, FIRST, true)
	check(FileAccess.get_file_as_bytes(project.path_join(FIRST)) == written, "A second import writes nothing")
	# The user files it away under another name, and chooses other import settings.
	DirAccess.make_dir_recursive_absolute(project.path_join("mine"))
	for suffix in ["", ".import"]:
		DirAccess.rename_absolute(project.path_join(FIRST + suffix), project.path_join("mine/Flame.exr" + suffix))
	replace(project, "mine/Flame.exr.import", FIRST, "mine/Flame.exr")
	replace(project, "mine/Flame.exr.import", "mipmaps/generate=false", "mipmaps/generate=true")
	import_project(project)
	put(project, EFFECT, changed)
	import_project(project)
	expect("moved, then the effect changed", project, ["mine/Flame.exr"], EFFECT, "mine/Flame.exr", true)
	check(FileAccess.get_file_as_bytes(project.path_join("mine/Flame.exr")) != written, "The new picture is in the same file")
	check(FileAccess.get_file_as_string(project.path_join("mine/Flame.exr.import")).contains("mipmaps/generate=true"), "The user's import settings stay")


# #647: a package that cannot play is refused when it is imported, and the log says why.
func not_imported() -> void:
	var project := make("broken")
	var old := original.duplicate()
	old.encode_u32(16, 255)
	put(project, "effects/old.lfxp", old)
	put(project, "effects/cut.lfxp", original.slice(0, original.size() - 40))
	var said := import_project(project)
	check(said.contains("old.lfxp: The package was made by another LIBERA FX version"), "An old package is refused")
	check(said.contains("cut.lfxp: The package does not load"), "A broken package is refused")


# Without a RenderingDevice the CPU draws the file, and the effect plays from it. Another renderer finds the same file: the
# picture that the GPU draws there is the one in it, and nothing is written.
func compatibility() -> void:
	var project := make("compatibility")
	replace(project, "project.godot", "\"forward_plus\"", "\"gl_compatibility\"")
	put(project, EFFECT, original)
	var said := import_project(project)
	check(not said.contains("cannot play"), "Compatibility: the import has nothing to warn of")
	expect("Compatibility", project, [FIRST], EFFECT, FIRST, true)
	write(project, "play.gd", PLAY)
	var output := []
	load("res://liberafx_test_child.gd").run(["--path", project, "-s", "res://play.gd", "--", "res://" + EFFECT], output)
	if not check("\n".join(output).contains("PLAYS gl_compatibility 2"), "Compatibility: the effect plays from the file"):
		print("\n".join(output))
	var written := FileAccess.get_file_as_bytes(project.path_join(FIRST))
	replace(project, "project.godot", "\"gl_compatibility\"", "\"forward_plus\"")
	import_project(project)
	expect("then Forward+", project, [FIRST], EFFECT, FIRST, true)
	remove_tree(project.path_join(".godot"))
	import_project(project)
	expect("then Forward+, all imported again", project, [FIRST], EFFECT, FIRST, true)
	check(FileAccess.get_file_as_bytes(project.path_join(FIRST)) == written, "Another renderer writes nothing")


# #381: the effect goes to another folder and its texture stays where it is: the record goes with the effect, so the next
# import writes to the same file. First in the editor, then all three files of the effect while the editor is closed.
func effect_moved() -> void:
	var project := make("effect_moved")
	put(project, EFFECT, original)
	import_project(project)
	expect("before the effect moves", project, [FIRST], EFFECT, FIRST, true)
	var record := FileAccess.get_file_as_string(project.path_join(EFFECT + ".assets.tres"))
	DirAccess.make_dir_recursive_absolute(project.path_join("other"))
	DirAccess.make_dir_recursive_absolute(project.path_join("addons/mover"))
	write(project, "addons/mover/plugin.cfg", "[plugin]\nname=\"mover\"\ndescription=\"\"\nauthor=\"\"\nversion=\"1\"\nscript=\"plugin.gd\"\n")
	write(project, "addons/mover/plugin.gd", MOVER)
	var settings_text := FileAccess.get_file_as_string(project.path_join("project.godot"))
	replace(project, "project.godot", "\"res://addons/liberafx/plugin.cfg\"", "\"res://addons/liberafx/plugin.cfg\", \"res://addons/mover/plugin.cfg\"")
	var output := []
	load("res://liberafx_test_child.gd").run(["--path", project, "--editor", "--quit-after", "100000"], output)
	print("--- the editor moves the effect\n%s" % "\n".join(output))
	write(project, "project.godot", settings_text)
	check("\n".join(output).contains("MOVED"), "The editor has moved the effect")
	check(not FileAccess.file_exists(project.path_join(EFFECT + ".assets.tres"))
		and FileAccess.get_file_as_string(project.path_join("other/fire.lfxp.assets.tres")) == record and not record.is_empty(),
		"The record went with the effect, unchanged")
	import_project(project)
	expect("the effect moved in the editor", project, [FIRST], "other/fire.lfxp", FIRST, true)
	put(project, "other/fire.lfxp", changed)
	import_project(project)
	expect("the effect moved, then changed", project, [FIRST], "other/fire.lfxp", FIRST, true)

	DirAccess.make_dir_recursive_absolute(project.path_join("third"))
	for suffix in ["", ".import", ".assets.tres"]:
		check(DirAccess.rename_absolute(project.path_join("other/fire.lfxp" + suffix), project.path_join("third/fire.lfxp" + suffix)) == OK, "Move fire.lfxp" + suffix)
	put(project, "third/fire.lfxp", original)
	import_project(project)
	expect("the effect moved while the editor was closed", project, [FIRST], "third/fire.lfxp", FIRST, true)


# What the FileSystem dock does with a file that the user moves: the file, its .import, the signal, a scan. The dock itself
# cannot be asked by a script.
const MOVER := """@tool
extends EditorPlugin
func _enter_tree() -> void:
	move.call_deferred()
func settled() -> void:
	await get_tree().create_timer(3.0).timeout
	while EditorInterface.get_resource_filesystem().is_scanning():
		await get_tree().process_frame
func move() -> void:
	await settled()
	for suffix in ["", ".import"]:
		DirAccess.rename_absolute("res://effects/fire.lfxp" + suffix, "res://other/fire.lfxp" + suffix)
	EditorInterface.get_file_system_dock().files_moved.emit("res://effects/fire.lfxp", "res://other/fire.lfxp")
	EditorInterface.get_resource_filesystem().scan()
	await settled()
	print("MOVED")
	get_tree().quit()
"""


# The editor knows the project. While it is closed, an effect is copied into a folder that it has never seen.
func new_folder() -> void:
	var project := make("folder")
	import_project(project)
	DirAccess.make_dir_recursive_absolute(project.path_join("new/deep"))
	put(project, "new/deep/fire.lfxp", original)
	import_project(project)
	var file := "new/deep/fire_Slash_Procedural_Texture.exr"
	expect("a folder that was never scanned", project, [file], "new/deep/fire.lfxp", file, true)
	replace(project, "new/deep/fire.lfxp.import", "textures_and_materials/place=0", "textures_and_materials/place=1")
	import_project(project)
	expect("the effect imported a second time", project, [file], "new/deep/fire.lfxp", file, true)


func edited_and_deleted() -> void:
	var project := make("edited")
	put(project, EFFECT, original)
	import_project(project)
	put(project, FIRST, painted())
	put(project, EFFECT, changed)
	import_project(project)
	expect("edited, then the effect changed", project, [FIRST], EFFECT, FIRST, false)
	check(FileAccess.get_file_as_bytes(project.path_join(FIRST)) == painted(), "An edited file is not written")
	for suffix in ["", ".import"]:
		DirAccess.remove_absolute(project.path_join(FIRST + suffix))
	put(project, EFFECT, original)
	import_project(project)
	expect("deleted", project, [], EFFECT, "", false)
	replace(project, EFFECT + ".import", "textures_and_materials/missing_files=0", "textures_and_materials/missing_files=2")
	put(project, EFFECT, changed)
	import_project(project)
	expect("make again", project, [FIRST], EFFECT, FIRST, true)


func older_project_and_names() -> void:
	# A build machine makes nothing, and that is also how a project looks that an earlier version imported.
	var project := make("older")
	put(project, EFFECT, original)
	import_project(project, true)
	expect("without a window", project, [], EFFECT, "", false)
	remove_tree(project.path_join(".godot"))
	import_project(project)
	expect("the import after the update", project, [FIRST], EFFECT, FIRST, true)
	put(project, EFFECT, renamed)
	import_project(project)
	expect("the node renamed", project, [FIRST], EFFECT, FIRST, true)
	# The record did not get saved: the file is known by its picture.
	DirAccess.remove_absolute(project.path_join(EFFECT + ".assets.tres"))
	put(project, EFFECT, original)
	import_project(project)
	expect("the record is lost", project, [FIRST], EFFECT, FIRST, true)

	project = make("names")
	put(project, "effects/fire_Flame__A_B_.exr", painted())
	put(project, EFFECT, renamed)
	import_project(project)
	expect("the name is taken", project, ["effects/fire_Flame__A_B_.exr", "effects/fire_Flame__A_B_2.exr"], EFFECT, "effects/fire_Flame__A_B_2.exr", true)
	check(FileAccess.get_file_as_bytes(project.path_join("effects/fire_Flame__A_B_.exr")) == painted(), "A file of the user is never written")


# The second one in the order of the package gets a 2, and both keep their files.
func equal_names() -> void:
	var project := make("equal")
	put(project, EFFECT, two)
	import_project(project)
	var second := FIRST.replace(".exr", "2.exr")
	var before := [FileAccess.get_file_as_bytes(project.path_join(FIRST)), FileAccess.get_file_as_bytes(project.path_join(second))]
	check(before[0] != before[1], "Two nodes with one name: each file has its own picture")
	for what in ["two nodes with one name", "a second import of both"]:
		expect(what, project, [FIRST, second], EFFECT, FIRST, true)
		expect(what, project, [FIRST, second], EFFECT, second, true, 1)
		remove_tree(project.path_join(".godot"))
		import_project(project)
	check(before == [FileAccess.get_file_as_bytes(project.path_join(FIRST)), FileAccess.get_file_as_bytes(project.path_join(second))], "A second import writes neither")


func two_effects() -> void:
	var project := make("two")
	var other := original.duplicate()
	other[other.size() - 1] ^= 1 # the last byte of the effect's id
	put(project, EFFECT, original)
	put(project, "effects/smoke.lfxp", other)
	import_project(project)
	var second := "effects/smoke_Slash_Procedural_Texture.exr"
	expect("two effects, one picture", project, [FIRST, second], EFFECT, FIRST, true)
	expect("two effects, one picture", project, [FIRST, second], "effects/smoke.lfxp", second, true)

	project = make("copy")
	put(project, EFFECT, original)
	import_project(project)
	put(project, "effects/fire2.lfxp", original)
	import_project(project)
	expect("the same effect twice", project, [FIRST], "effects/fire2.lfxp", FIRST, true)
	put(project, EFFECT, changed)
	import_project(project)
	remove_tree(project.path_join(".godot"))
	import_project(project)
	second = "effects/fire2_Slash_Procedural_Texture.exr"
	expect("one of them changed", project, [FIRST, second], EFFECT, FIRST, true)
	expect("one of them changed", project, [FIRST, second], "effects/fire2.lfxp", second, true)


# The editor stays open: when one effect writes another picture into its file, the effect that links it is imported again.
func open_editor() -> void:
	var project := make("open")
	put(project, EFFECT, original) # alone, so that it makes the file
	import_project(project)
	put(project, "effects/fire2.lfxp", original)
	import_project(project)
	expect("before the editor opens", project, [FIRST], EFFECT, FIRST, true)
	expect("before the editor opens", project, [FIRST], "effects/fire2.lfxp", FIRST, true)
	put(project, EFFECT, changed)
	var output := []
	var code: int = load("res://liberafx_test_child.gd").run(["--path", project, "--editor", "--windowed", "--quit-after", "600"], output)
	var said := "\n".join(output)
	print("--- the editor was open (%d)\n%s" % [code, said])
	check(not said.contains("liberafx_editor_plugin.gd"), "No error of the plugin in the open editor")
	var second := "effects/fire2_Slash_Procedural_Texture.exr"
	expect("in the open editor the other effect follows", project, [FIRST, second], EFFECT, FIRST, true)
	expect("in the open editor the other effect follows", project, [FIRST, second], "effects/fire2.lfxp", second, true)


func settings() -> void:
	var project := make("settings", "\n[libera_fx]\nimport/keep_textures_and_materials_inside=true\n")
	put(project, EFFECT, original)
	import_project(project)
	expect("the project keeps them inside", project, [], EFFECT, "", false)
	choose(project, 0, 1)
	expect("the effect's own choice wins", project, [FIRST], EFFECT, FIRST, true)
	choose(project, 1, 0)
	expect("the project's setting unlinks nothing", project, [FIRST], EFFECT, FIRST, true)
	choose(project, 0, 2)
	expect("inside: the file stays and is not used", project, [FIRST], EFFECT, "", false)
	choose(project, 2, 0)
	expect("back again: the same file", project, [FIRST], EFFECT, FIRST, true)
	put(project, "mine.exr", painted())
	var text := FileAccess.get_file_as_string(project.path_join(EFFECT + ".import"))
	var at := text.find("textures_and_materials/replace_")
	var line := text.substr(at, text.find("\n", at) - at)
	replace(project, EFFECT + ".import", line, line.get_slice("=", 0) + "=\"res://mine.exr\"")
	put(project, EFFECT, renamed)
	import_project(project)
	expect("the user's own texture, also after the node was renamed", project, [FIRST, "mine.exr"], EFFECT, "mine.exr", false)

	project = make("no_id")
	# The id is the last 16 bytes; the header has the length and a flag that says so.
	var none := original.slice(0, original.size() - 16)
	none.encode_s64(8, none.size())
	none.encode_u32(20, none.decode_u32(20) & ~1)
	put(project, EFFECT, none)
	import_project(project)
	expect("an effect without an id", project, [], EFFECT, "", false)


# The effect's choice changes, and .godot goes, so that the unchanged effect is imported again.
func choose(project: String, before: int, after: int) -> void:
	replace(project, EFFECT + ".import", "textures_and_materials/place=%d" % before, "textures_and_materials/place=%d" % after)
	remove_tree(project.path_join(".godot"))
	import_project(project)


# A black picture in the place of the effect's own leaves nothing of the additive slash.
func drawn() -> void:
	var viewport := SubViewport.new()
	viewport.size = Vector2i(320, 240)
	viewport.own_world_3d = true
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var environment := WorldEnvironment.new()
	environment.environment = Environment.new()
	environment.environment.background_mode = Environment.BG_COLOR
	environment.environment.background_color = Color.BLACK
	viewport.add_child(environment)
	var camera := Camera3D.new()
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(4, 3.5, 5), Vector3(0, 0.8, 0))
	camera.current = true
	var texture: Dictionary = ClassDB.class_call_static("LiberaTextureAssets", "constant_textures", original)[0]
	var own := "procedural:" + str(texture["node"])
	var black := ImageTexture.create_from_image(Image.create(4, 4, false, Image.FORMAT_RGBA8))
	check(await lit(viewport, "", null) > 20, "The effect's own texture is drawn")
	check(await lit(viewport, own, black) == 0, "A picture of the user is drawn instead")
	check(await lit(viewport, own + ":" + str(texture["content"]), black) == 0, "A file that was made from this texture is drawn")
	check(await lit(viewport, own + ":other", black) > 20, "A file that was made from another texture is not")


func lit(viewport: SubViewport, binding: String, texture: Texture2D) -> int:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(player)
	if texture != null:
		check(player.set_texture_binding(binding, texture) == 0, "Bind " + binding)
	check(player._play_package(original) == 0, "Play: " + player.get_gpu_error())
	for frame in 12:
		await process_frame
	await RenderingServer.frame_post_draw
	var image: Image = load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), "texture-" + binding.md5_text().left(6))
	player.stop()
	player.queue_free()
	await process_frame
	var count := 0
	for y in image.get_height():
		for x in image.get_width():
			var color := image.get_pixel(x, y)
			if maxf(color.r, maxf(color.g, color.b)) > 0.02:
				count += 1
	return count


# A project with the whole addon, as a user has it.
func make(name: String, more := "") -> String:
	var project := work.path_join(name)
	remove_tree(project)
	for folder in ["addons/liberafx", "bin", "effects", ".godot"]:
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
	write(project, "project.godot", "config_version=5\n[application]\nconfig/name=\"textures\"\n[editor_plugins]\nenabled=PackedStringArray(\"res://addons/liberafx/plugin.cfg\")\n[rendering]\nrenderer/rendering_method=\"forward_plus\"\n" + more)
	write(project, "look.gd", LOOK)
	return project


# files: every .exr of the project. used: the file that the effect draws with, "" for the picture inside it. same: it shows
# the effect's own picture. texture: which one of the effect, in the order of the package.
func expect(what: String, project: String, files: Array, effect: String, used: String, same: bool, texture := 0) -> void:
	var found := pictures_of(project)
	found.sort()
	files.sort()
	check(found == files, "%s: the files are %s: %s" % [what, files, found])
	var output := []
	load("res://liberafx_test_child.gd").run(["--path", project, "-s", "res://look.gd", "--", "res://" + effect, str(texture)], output)
	var said := "\n".join(output)
	var line := ""
	for each in said.split("\n"):
		if each.begins_with("USES "):
			line = each.strip_edges()
	var wanted := "USES nothing" if used.is_empty() else "USES res://%s %s" % [used, "same" if same else "other"]
	if not check(line == wanted, "%s: %s: '%s'" % [what, wanted, line]):
		print(said)


const LOOK := """extends SceneTree
func _initialize() -> void:
	look.call_deferred()
func look() -> void:
	var effect: Resource = load(OS.get_cmdline_user_args()[0])
	var bytes: PackedByteArray = effect.package_bytes
	var all: Array = ClassDB.class_call_static("LiberaTextureAssets", "constant_textures", bytes)
	var index := int(OS.get_cmdline_user_args()[1])
	if index >= all.size():
		print("USES a package without this texture")
		quit()
		return
	var own: Dictionary = all[index]
	var bound: Dictionary = effect.texture_assets
	var picture: Texture2D = bound.get("procedural:" + own["node"], bound.get("procedural:" + own["node"] + ":" + own["content"]))
	if picture == null:
		print("USES nothing")
		quit()
		return
	var a := picture.get_image()
	var b: Image = ClassDB.class_call_static("LiberaTextureAssets", "bake", bytes, own["node"])
	var worst := 0.0
	var same := a != null and b != null and a.get_size() == b.get_size()
	if same:
		for y in range(0, a.get_height(), 5):
			for x in range(0, a.get_width(), 3):
				var c := a.get_pixel(x, y)
				var d := b.get_pixel(x, y)
				worst = maxf(worst, maxf(maxf(absf(c.r - d.r), absf(c.g - d.g)), maxf(absf(c.b - d.b), absf(c.a - d.a))))
	print("USES %s %s" % [picture.resource_path, "same" if same and worst <= 0.001 else "other"])
	print("largest difference %f" % worst)
	quit()
"""


# As a game plays it: the resource with the textures of its import.
const PLAY := """extends SceneTree
func _initialize() -> void:
	play.call_deferred()
func play() -> void:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	player.set_package(load(OS.get_cmdline_user_args()[0]))
	player.play()
	for frame in 6:
		await process_frame
	print("PLAYS %s %d" % [RenderingServer.get_current_rendering_method(), player.get_state()])
	quit()
"""


func import_project(project: String, headless := false) -> String:
	var output := []
	var arguments := ["--path", project, "--import"]
	if headless:
		arguments.push_front("--headless")
	var code: int = load("res://liberafx_test_child.gd").run(arguments, output)
	print("--- import %s (%d)\n%s" % [project.get_file(), code, "\n".join(output)])
	return "\n".join(output)


func pictures_of(project: String, folder := "") -> Array:
	var found := []
	for file in DirAccess.get_files_at(project.path_join(folder)):
		if file.ends_with(".exr"):
			found.append(folder.path_join(file))
	for sub in DirAccess.get_directories_at(project.path_join(folder)):
		if sub != ".godot":
			found.append_array(pictures_of(project, folder.path_join(sub)))
	return found


func painted() -> PackedByteArray:
	var image := Image.create(8, 8, false, Image.FORMAT_RGBAH)
	image.fill(Color(0.25, 0.5, 2, 1))
	return image.save_exr_to_buffer()


func put(project: String, name: String, bytes: PackedByteArray) -> void:
	var file := FileAccess.open(project.path_join(name), FileAccess.WRITE)
	file.store_buffer(bytes)
	file.close()


func write(project: String, name: String, text: String) -> void:
	put(project, name, text.to_utf8_buffer())


func replace(project: String, name: String, before: String, after: String) -> void:
	var text := FileAccess.get_file_as_string(project.path_join(name))
	if check(text.contains(before), "%s has %s" % [name, before]):
		write(project, name, text.replace(before, after))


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
		mutex.lock()
		failures += 1
		mutex.unlock()
		push_error(label)
	return condition
