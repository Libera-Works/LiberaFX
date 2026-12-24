extends SceneTree

# #450: the sprite that the sprite editor made of a written sheet plays with the texture that the user chose: its four pictures
# follow each other. The import of the effect finds the texture by its path, which has a space and Japanese letters. The package
# and the sheet come from CommentImageSmokeTests --written-picture-sprite. Unity's LiberaWrittenPictureVerification does the same.

const SHEET := "res://書いた絵/Written 2x2.res"
const SIZE := 64


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	# As a resource, so that this project needs no import by the Godot editor.
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(SHEET.get_base_dir()))
	var sheet := ImageTexture.create_from_image(Image.load_from_file(ProjectSettings.globalize_path("res://Written_2x2.png")))
	if not check(ResourceSaver.save(sheet, SHEET) == OK, "The texture is saved"):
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
	effect.set_process_internal(false)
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
	print("PASS: Godot finds the texture of a written sheet by its path, and the sprite plays the pictures")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
