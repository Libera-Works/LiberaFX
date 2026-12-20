extends SceneTree

# Direct Draws whose Draw Matrix becomes singular go on playing: one per renderer with its scale falling to 0 in the
# first second, and one with one axis falling to 0. At the end the first model is gone, the flattened one is a flat
# square, and the sprites keep their size (the Draw Matrix moves sprites, it does not size them).
# Fixture: CommentImageSmokeTests --direct-draw-fixture res://direct-shrink.lfxp shrink.

const SIZE := Vector2i(400, 240)


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var package := FileAccess.get_file_as_bytes("res://direct-shrink.lfxp")
	if not check(not package.is_empty(), "The shrinking Direct Draw fixture is available"):
		return
	var view := SubViewport.new()
	view.size = SIZE
	view.own_world_3d = true
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(view)
	var world := WorldEnvironment.new()
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.background_color = Color.BLACK
	view.add_child(world)
	# From above and in front: 40 pixels a metre; the flat cube lies in XZ.
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 6.0
	view.add_child(camera)
	camera.look_at_from_position(Vector3(0, 11, 10), Vector3(0, 1, 0))
	camera.make_current()
	var white := StandardMaterial3D.new()
	white.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	var cube := BoxMesh.new()
	cube.material = white
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	view.add_child(player)
	if not check(player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", cube) == 0, "Cube binds"):
		return
	if not check(player.play_package(package) == 0, "The effect loads"):
		return
	player.set_process(false)
	var gone := camera.unproject_position(Vector3(-2, 0, 0))
	var flat := camera.unproject_position(Vector3(-2, 2, 0))
	for frame in 76:
		var result: int = player.advance(0.0 if frame == 0 else 1.0 / 30.0)
		if not check(result == 0, "The effect goes on at %.2f s (result %d)" % [frame / 30.0, result]):
			return
		await process_frame
		if frame != 2 and frame != 15 and frame != 75: # halfway, half size: a model placed twice by its matrix is elsewhere
			continue
		await RenderingServer.frame_post_draw
		if DisplayServer.get_name() == "headless":
			continue
		var image := view.get_texture().get_image()
		var shown := [image.get_pixelv(Vector2i(gone)).r > 0.5, image.get_pixelv(Vector2i(flat)).r > 0.5]
		if not check(shown == ([true, true] if frame < 75 else [false, true]),
				"The shrinking and the flattening model at %.2f s: %s" % [frame / 30.0, shown]):
			return
	player.stop()
	player.free()
	print("PASS: Direct Draws with a Draw Matrix of scale 0 go on in every renderer")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
