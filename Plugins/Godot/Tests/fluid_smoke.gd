extends SceneTree

# What the smokes of fluids share: a picture without perspective, a player in it, and what the picture shows. A smoke extends it and has its own run.

const WIDTH := 320
const HEIGHT := 240


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	pass


func make_viewport() -> SubViewport:
	var viewport := SubViewport.new()
	viewport.size = Vector2i(WIDTH, HEIGHT)
	viewport.transparent_bg = true
	viewport.process_mode = Node.PROCESS_MODE_ALWAYS
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 160.0
	camera.position = Vector3(0, 0, 100)
	camera.current = true
	viewport.add_child(camera)
	return viewport


func load_player(parent: Node = null) -> Variant:
	if parent == null:
		parent = root
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	if not check(player != null, "LiberaFxEffect class is registered"):
		return null
	parent.add_child(player)
	return player


func capture(viewport: SubViewport, all_colors: bool = false) -> Dictionary:
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(image, "image")
	var result := {
		"colored": 0, "translucent": 0, "centroid_x": 0.0, "centroid_y": 0.0,
		"bounds_width": 0, "bounds_height": 0
	}
	var min_x := image.get_width()
	var max_x := -1
	var min_y := image.get_height()
	var max_y := -1
	for y in range(image.get_height()):
		for x in range(image.get_width()):
			var pixel := image.get_pixel(x, y)
			if (maxf(pixel.r, maxf(pixel.g, pixel.b)) > .02) if all_colors else (pixel.r > 0.08 and pixel.r > pixel.g * 1.4 and pixel.g > pixel.b):
				result.colored += 1
				result.centroid_x += x
				result.centroid_y += y
				min_x = min(min_x, x)
				max_x = max(max_x, x)
				min_y = min(min_y, y)
				max_y = max(max_y, y)
				if pixel.r < 0.95:
					result.translucent += 1
	if result.colored > 0:
		result.centroid_x /= result.colored
		result.centroid_y /= result.colored
		result.bounds_width = max_x - min_x + 1
		result.bounds_height = max_y - min_y + 1
	return result


func save_capture(viewport: SubViewport, file_name: String) -> String:
	var directory := OS.get_user_data_dir().path_join("captures")
	var error := DirAccess.make_dir_recursive_absolute(directory)
	if error != OK and error != ERR_ALREADY_EXISTS:
		return "capture directory error: " + str(error)
	var path := directory.path_join(file_name)
	error = load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), "viewport").save_png(path)
	return path if error == OK else "capture save error: " + str(error)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
