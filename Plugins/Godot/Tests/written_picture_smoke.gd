extends SceneTree

# #450: a picture that LIBERA FX has written into a Godot project. First the Godot editor imports it on request, in a small project
# (written_picture_editor.gd checks there). Then the sprite that the sprite editor made of the sheet plays with the imported texture:
# its four pictures follow each other. The package and the sheet come from CommentImageSmokeTests --written-picture-import.
# Unity's LiberaWrittenPictureVerification does the same; Unreal's Libera.Editor.PictureImport imports.

const SHEET := "res://LiberaPictures/Written_2x2.png"
const PLUGIN := "[plugin]\nname=\"x\"\ndescription=\"\"\nauthor=\"\"\nversion=\"1\"\nscript=\"written_picture_editor.gd\"\n"
const SIZE := 64


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	var folder := OS.get_cmdline_user_args()[0].path_join("written")
	if not import_in_editor(folder):
		quit(1)
		return
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://WrittenPicture.godot.lfxp")
	var package: Resource = load("res://liberafx_package.gd").new()
	package.set("package_bytes", bytes)
	package.set("auto_resolved_resources", load("res://liberafx_resource_adapter.gd").resolve_package_resources(bytes))
	var resolved: Dictionary = package.get("auto_resolved_resources")
	if not check(resolved.has(SHEET) and resolved[SHEET] is Texture2D, "The package finds the sheet by its path: %s" % [resolved.keys()]):
		return
	var viewport := SubViewport.new()
	viewport.size = Vector2i(SIZE, SIZE)
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	viewport.world_3d.environment = environment
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 0.5
	camera.position = Vector3(0, 0, 10)
	viewport.add_child(camera)
	camera.make_current()
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.autoplay = false
	effect.package = package
	viewport.add_child(effect)
	if not check(effect.play() == 0, "The effect plays"):
		return
	effect.set_process(false)
	# Picture k shows green k / 4 (linear) and blue 0.5; the pictures change four times a second.
	var greens := []
	for picture in 4:
		effect._advance(0.125 if picture == 0 else 0.25)
		await process_frame
		await process_frame
		await RenderingServer.frame_post_draw
		var image := viewport.get_texture().get_image()
		load("res://liberafx_test_capture.gd").save(image, "picture-%d" % picture)
		var middle := image.get_pixel(SIZE / 2, SIZE / 2)
		greens.append(middle.g)
		if not check(middle.b > 0.6, "Picture %d is drawn: %s" % [picture, middle]):
			return
	print("greens ", greens)
	if not check(greens[0] < 0.1 and absf(greens[1] - 0.537) < 0.06 and absf(greens[2] - 0.735) < 0.06 and absf(greens[3] - 0.881) < 0.06,
			"The four pictures follow each other: %s" % [greens]):
		return
	print("PASS: Godot imports a written sheet on request, and its sprite plays the pictures")
	quit(0)


func import_in_editor(folder: String) -> bool:
	DirAccess.make_dir_recursive_absolute(folder.path_join("addons/written"))
	write(folder, "project.godot", "config_version=5\n[application]\nconfig/name=\"written\"\n[editor_plugins]\nenabled=PackedStringArray(\"res://addons/written/plugin.cfg\")\n".to_utf8_buffer())
	write(folder, "addons/written/plugin.cfg", PLUGIN.to_utf8_buffer())
	for script in ["written_picture_editor.gd", "liberafx_resource_adapter.gd"]:
		write(folder, "addons/written/" + script, FileAccess.get_file_as_bytes("res://" + script))
	write(folder, "first.bin", Image.create_empty(64, 64, false, Image.FORMAT_RGBA8).save_png_to_buffer())
	write(folder, "second.bin", FileAccess.get_file_as_bytes(ProjectSettings.globalize_path(SHEET)))
	var output := []
	var code := OS.execute(OS.get_executable_path(), ["--headless", "--editor", "--path", folder], output, true)
	var said := "\n".join(output)
	if code == 0 and said.contains("WRITTEN_PICTURE_EDITOR_OK"):
		# The texture that the editor made, at the same path in this project.
		var project := ProjectSettings.globalize_path("res://")
		write(project, "LiberaPictures/Written_2x2.png.import", FileAccess.get_file_as_bytes(folder.path_join("LiberaPictures/Written_2x2.png.import")))
		for imported in DirAccess.get_files_at(folder.path_join(".godot/imported")):
			write(project, ".godot/imported/" + imported, FileAccess.get_file_as_bytes(folder.path_join(".godot/imported").path_join(imported)))
		return true
	print(said)
	push_error("FAIL: the import in the Godot editor (exit code %d)" % code)
	return false


func write(folder: String, name: String, bytes: PackedByteArray) -> void:
	var file := FileAccess.open(folder.path_join(name), FileAccess.WRITE)
	file.store_buffer(bytes)
	file.close()


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
