extends SceneTree

# #351 Vertex Animation: a box of eight cubes breaks, read from a texture. The four boxes play the same second in four ways, and
# at 2.5 s each is somewhere else: the Direct Draw in the middle (the time of the effect), the particle that was born at 0.25 s
# and lives for ever at a quarter, the one whose pin Animation holds 0.75 there, and the one without a loop at its end.
# The outer edge of a box is 0.49 m from its middle when whole and 1.24 m when broken.
# The second effect has the same four boxes, each drawn by one GPU particle.
# Fixtures: CommentImageSmokeTests --direct-draw-fixture res://vertex-animation.lfxp animation (and -gpu.lfxp gpu-animation).

const SIZE := Vector2i(640, 240)
const EXTENSION := "res://liberafx.gdextension"


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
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
	world.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	world.environment.ambient_light_color = Color.WHITE
	view.add_child(world)
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 4.5
	view.add_child(camera)
	camera.look_at_from_position(Vector3(0, 0, 10), Vector3.ZERO)
	camera.make_current()
	if not await play(view, camera, "res://vertex-animation.lfxp", "CPU particles"):
		return
	# The Compatibility renderer has no GPU particles.
	if RenderingServer.get_rendering_device() != null and not await play(view, camera, "res://vertex-animation-gpu.lfxp", "GPU particles"):
		return
	print("PASS: a Vertex Animation plays with the effect's time, with a particle's age, from its pin, and stops without a loop")
	quit(0)


func play(view: SubViewport, camera: Camera3D, path: String, particles: String) -> bool:
	var package := FileAccess.get_file_as_bytes(path)
	if not check(not package.is_empty(), "The fixture %s is available" % path):
		return false
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	view.add_child(player)
	if not check(player._play_package(package) == 0, particles + ": the effect loads"):
		return false
	player.set_process_internal(false)
	# Where the outer edge of each box is, by the effect's time: 0.49 + 0.75 * place.
	var edge := func(place: float) -> float: return 0.49 + 0.75 * place
	var expected := {6: [0.2, -1.0, 0.75, 0.2], 75: [0.5, 0.25, 0.75, 1.0]}
	var names := ["with the effect's time", "of the particle", "with a wired place", "without a loop"]
	for frame in 76:
		var result: int = player._advance(0.0 if frame == 0 else 1.0 / 30.0)
		if not check(result == 0, particles + ": the effect goes on at %.2f s (result %d)" % [frame / 30.0, result]):
			return false
		await process_frame
		if not expected.has(frame):
			continue
		await RenderingServer.frame_post_draw
		if DisplayServer.get_name() == "headless":
			continue
		var image := view.get_texture().get_image()
		for index in 4:
			var place: float = expected[frame][index]
			var middle := Vector3(-4.5 + 3.0 * index, 0, 0)
			var reach: float = edge.call(maxf(place, 0.0))
			for corner in [Vector3(1, 1, 0), Vector3(-1, 1, 0), Vector3(1, -1, 0), Vector3(-1, -1, 0)]:
				for probe in [[reach - 0.07, place >= 0.0], [reach + 0.07, false]]:
					var at := Vector2i(camera.unproject_position(middle + corner * probe[0]))
					var shown := image.get_pixelv(at).get_luminance() > 0.1
					if not check(shown == probe[1], particles + ": at %.2f s the box %s is %s %.2f m from its middle, corner %s" %
							[frame / 30.0, names[index], "drawn" if shown else "missing", probe[0], corner]):
						image.save_png("user://vertex-animation.png")
						return false
	player.stop()
	player.free()
	return true


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
