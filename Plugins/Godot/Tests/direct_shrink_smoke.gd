extends SceneTree

# Direct Draws whose Draw Matrix becomes singular go on playing: one per renderer with its scale falling to 0 in the
# first second, and one whose Y axis falls to 0. The Draw Matrix's scale sizes all of them: halfway the sprite is half as
# wide; at the end the first model, sprite and metaball are gone, the flattened model is a flat square, the flattened
# sprite has no height, and the flattened metaball keeps its size (the longest axis).
# #368: two more sprites grow with Time in their Render Graph, each with the time of its own scope.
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
	world.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR # the metaball's material is lit
	world.environment.ambient_light_color = Color.WHITE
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
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	view.add_child(player)
	if not check(player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", cube) == 0, "Cube binds"):
		return
	if not check(player._play_package(package) == 0, "The effect loads"):
		return
	player.set_process_internal(false)
	var at := func(x: float, y: float) -> Vector2i: return Vector2i(camera.unproject_position(Vector3(x, y, 0)))
	# The scale is 1 - t. Sprites at x = -4, models at -2, metaballs (radius 0.25) at 0; shrinking at y = 0, flat at 2.
	# #368: the sprites at x = 2 grow with Time in their Render Graph: 1 m a second up to 1 m at y = 1, and at y = 3 in a
	# Spawnable that starts at 2.2 s and has its own time.
	var expected := {2: [true, true, true, true, true, true, true, false, false, false, false],
			15: [true, false, true, true, null, true, true, true, false, false, false],
			75: [false, false, false, false, false, true, true, true, true, true, false]}
	var names := ["sprite", "0.35 m beside its middle", "flat sprite", "model", "metaball", "flat model", "flat metaball", "growing sprite, 0.15 m beside its middle",
			"growing sprite, 0.35 m beside its middle", "late sprite", "late sprite, 0.35 m beside its middle"]
	var points: Array[Vector2i] = [at.call(-4, 0), at.call(-3.65, 0), at.call(-4, 2), at.call(-2, 0), at.call(0, 0), at.call(-2, 2), at.call(0, 2),
			at.call(2.15, 1), at.call(2.35, 1), at.call(2.05, 3), at.call(2.35, 3)]
	for frame in 76:
		var result: int = player._advance(0.0 if frame == 0 else 1.0 / 30.0)
		if not check(result == 0, "The effect goes on at %.2f s (result %d)" % [frame / 30.0, result]):
			return
		await process_frame
		if not expected.has(frame):
			continue
		await RenderingServer.frame_post_draw
		if DisplayServer.get_name() == "headless":
			continue
		var image := view.get_texture().get_image()
		for index in points.size():
			if expected[frame][index] == null: # a metaball smaller than its Voxel Size may be there or not
				continue
			var shown := image.get_pixelv(points[index]).get_luminance() > 0.1
			if not check(shown == expected[frame][index], "At %.2f s the %s is %s" %
					[frame / 30.0, names[index], "drawn" if shown else "missing"]):
				image.save_png("user://direct-shrink.png")
				return
	player.stop()
	player.free()
	print("PASS: the Draw Matrix sizes every Direct Draw renderer, down to scale 0, Time in a Render Graph runs, and the effect goes on")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
