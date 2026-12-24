extends SceneTree

# A CPU ribbon is drawn in every frame, also in its first one and in those where it outgrows its mesh and gets a
# larger one: a fountain whose particles leave trails, from its start. Each moment is drawn twice; both pictures are
# the same.
# Fixture: CommentImageSmokeTests --topology-fixtures <dir>: trail.lfxp.

const SIZE := Vector2i(480, 360)


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var package := FileAccess.get_file_as_bytes("res://trail.lfxp")
	if not check(not package.is_empty(), "The trail fixture is available"):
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
	var camera := Camera3D.new()
	view.add_child(camera)
	camera.look_at_from_position(Vector3(0, 1, 7), Vector3(0, 1, 0))
	camera.make_current()
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	view.add_child(player)
	player.set_texture_binding("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture", ImageTexture.create_from_image(image))
	if not check(player._play_package(package) == 0, "The effect loads"):
		return
	player.set_process_internal(false)
	var vertices := 0
	for frame in 60:
		if not check(player._advance(1.0 / 60.0) == 0, "Advance %d" % frame):
			return
		var first := await lit_pixels(view)
		# The same moment once more: the mesh exists by now.
		if not check(player._advance(0.0) == 0, "Advance %d again" % frame):
			return
		var again := await lit_pixels(view)
		vertices = player.get_render_stats().get("ribbon_vertices", 0)
		if not check(first == again, "Frame %d (%d vertices) shows the whole ribbon: %d lit pixels, %d when drawn again" %
				[frame, vertices, first, again]):
			return
	if not check(vertices > 1024, "The trails outgrew their first mesh (%d vertices)" % vertices):
		return
	player.stop()
	player.free()
	print("PASS: a CPU ribbon is drawn in every frame while it grows")
	quit(0)


func lit_pixels(view: SubViewport) -> int:
	await process_frame
	await RenderingServer.frame_post_draw
	var image := view.get_texture().get_image()
	var lit := 0
	for y in SIZE.y:
		for x in SIZE.x:
			if image.get_pixel(x, y).get_luminance() > 0.02:
				lit += 1
	return lit


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
