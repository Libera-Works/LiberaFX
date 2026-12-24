extends SceneTree

# #262 (docs/design/instance-matrix.md): each Spawnable instance measures its LOD distance (and sorts, and centres its
# bounds) from its own Instance Matrix, not from the owner. instance-lod.lfxp of CommentImageSmokeTests
# --draw-order-fixtures <dir> (DrawOrderTests.InstanceMatrix.cs): "Here", a red 1 m sprite at the identity (the
# effect's world origin, pin unconnected), and "There", a green 4 m sprite whose pin takes effect (3, 0, 30) = Godot
# (3, 0, -30); both draw only closer than 20 m. The owner sits at the origin. Two SubViewports of one World3D:
#   - "here" camera 5 m in front of Here: red draws, green does not (There is 35 m away; from the owner it is 5 m);
#   - "there" camera 5 m in front of There: green draws (from the owner it would be 25 m and hidden).
# Needs a real window; LIBERAFX_PIXEL_ARTIFACTS keeps the captures.
const SIZE := Vector2i(320, 240)
const MIN_PIXELS := 20
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func fail(message: String) -> void:
	push_error("FAIL: " + message)
	failures += 1


func run() -> void:
	var artifact_dir := OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	if DisplayServer.get_name() == "headless":
		push_error("FAIL: a real display backend is required")
		quit(1)
		return
	var package := FileAccess.get_file_as_bytes("res://instance-lod.lfxp")
	if package.is_empty():
		push_error("FAIL: compiler fixture res://instance-lod.lfxp is missing")
		quit(1)
		return
	ClassDB.class_call_static("LiberaFxQuality", "set_tier", 2)
	var world := World3D.new()
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	world.environment = environment
	var here_view := view_port(world)
	var there_view := view_port(world)
	camera_in(here_view, Vector3(0, 0, 5), Vector3.ZERO)
	camera_in(there_view, Vector3(3, 0, -25), Vector3(3, 0, -30))

	var owner := Node3D.new()
	here_view.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if player._play_package(package) != 0 or not player.is_playing():
		fail("instance-lod.lfxp does not play")
	player.set_process_internal(false)
	for i in range(6):
		player._advance(1.0 / 60.0)
		await process_frame
	await RenderingServer.frame_post_draw
	var here_image := here_view.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(here_image, "here_image")
	var there_image := there_view.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(there_image, "there_image")
	var here := count(here_image)
	var there := count(there_image)
	print("OBS: here ", here, " there ", there)
	if here.red <= MIN_PIXELS or here.green != 0:
		fail("5 m from Here: red draws, green (35 m from its instance) does not: %s" % str(here))
	if there.green <= MIN_PIXELS:
		fail("5 m from There: green draws (its LOD distance is from its Instance Matrix, not the owner): %s" % str(there))
	if not artifact_dir.is_empty():
		DirAccess.make_dir_recursive_absolute(artifact_dir)
		here_image.save_png(artifact_dir.path_join("instance-lod.here.png"))
		there_image.save_png(artifact_dir.path_join("instance-lod.there.png"))
	player.stop()
	quit(1 if failures > 0 else 0)


func view_port(world: World3D) -> SubViewport:
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = world
	viewport.own_world_3d = false
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	return viewport


# The vertical field of view covers ±2.2 m at 5 m.
func camera_in(viewport: SubViewport, from: Vector3, target: Vector3) -> Camera3D:
	var camera := Camera3D.new()
	camera.fov = rad_to_deg(2.0 * atan(2.2 / 5.0))
	camera.far = 100.0
	viewport.add_child(camera)
	camera.look_at_from_position(from, target)
	camera.make_current()
	return camera


func count(image: Image) -> Dictionary:
	var counts := {"red": 0, "green": 0}
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			var c := image.get_pixel(x, y)
			if c.r > 0.5 and c.g < 0.25 and c.b < 0.25:
				counts.red += 1
			elif c.r < 0.25 and c.g > 0.5 and c.b < 0.25:
				counts.green += 1
	return counts
