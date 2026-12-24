extends SceneTree

# Per-view drawing (#128, docs/design/camera-views.md "Drawing per view") through compiled packages: the fixtures of
# CommentImageSmokeTests --draw-order-fixtures <dir> (DrawOrderTests.WriteRenderViewFixtures). render-view-game.lfxp
# draws red and green quads into Game; render-view-minimap.lfxp draws blue and yellow quads into "Minimap". Both play
# at one owner in one World3D that two SubViewports show from the same place:
#   - an untagged camera (default cull mask) must show red / green and no blue / yellow;
#   - a camera in group "libera_view_Minimap" whose cull mask leaves the scene layers out (cull_mask 0: Godot keeps
#     Game draws on their nodes' layers) must get the Minimap layer bit and show blue / yellow and no red / green.
# Also: a camera mapped with set_camera_view("Minimap", path) gets the bit. Needs a real window;
# LIBERAFX_PIXEL_ARTIFACTS keeps the captures.
const SIZE := Vector2i(320, 240)
const MIN_PIXELS := 20
const MINIMAP_BIT := 1 << 28 # render_views::firstViewLayerBit: the first non-Game Render View
var artifact_dir := ""
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func fail(message: String) -> void:
	push_error("FAIL: " + message)
	failures += 1


func run() -> void:
	artifact_dir = OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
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
	var packages := {}
	for name in ["render-view-game", "render-view-minimap"]:
		packages[name] = FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
		if packages[name].is_empty():
			push_error("FAIL: compiler fixture res://%s.lfxp is missing" % name)
			quit(1)
			return

	var world := World3D.new()
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	world.environment = environment
	var game_view := view_port(world)
	var minimap_view := view_port(world)
	var game_camera := camera_in(game_view)
	var minimap_camera := camera_in(minimap_view)
	minimap_camera.cull_mask = 0
	minimap_camera.add_to_group("libera_view_Minimap")
	var mapped_camera := camera_in(view_port(world))
	mapped_camera.cull_mask = 0
	mapped_camera.name = "MappedCamera"

	var owner := Node3D.new()
	game_view.add_child(owner)
	var players := []
	for name in ["render-view-game", "render-view-minimap"]:
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		owner.add_child(player)
		if player._play_package(packages[name]) != 0 or not player.is_playing():
			fail("package %s does not play" % name)
		player.set_process_internal(false)
		players.append(player)
	players[0].set_camera_view("Minimap", players[0].get_path_to(mapped_camera))

	for i in range(4):
		for player in players:
			player._advance(1.0 / 60.0)
		await process_frame
	await RenderingServer.frame_post_draw

	if (minimap_camera.cull_mask & MINIMAP_BIT) == 0:
		fail("the camera in group libera_view_Minimap did not get the Minimap layer (cull mask %d)" % minimap_camera.cull_mask)
	if (mapped_camera.cull_mask & MINIMAP_BIT) == 0:
		fail("the camera mapped with set_camera_view did not get the Minimap layer (cull mask %d)" % mapped_camera.cull_mask)
	if (game_camera.cull_mask & MINIMAP_BIT) != 0:
		fail("the untagged camera got the Minimap layer")

	var game_image := game_view.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(game_image, "game_image")
	var minimap_image := minimap_view.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(minimap_image, "minimap_image")
	var counts := count(game_image)
	if counts.red + counts.green <= MIN_PIXELS or counts.blue + counts.yellow != 0:
		fail("the untagged camera must show the Game scope only: %s" % str(counts))
	counts = count(minimap_image)
	if counts.blue + counts.yellow <= MIN_PIXELS or counts.red + counts.green != 0:
		fail("the Minimap camera must show the Minimap scope only: %s" % str(counts))
	if not artifact_dir.is_empty():
		DirAccess.make_dir_recursive_absolute(artifact_dir)
		game_image.save_png(artifact_dir.path_join("render-view.game.png"))
		minimap_image.save_png(artifact_dir.path_join("render-view.minimap.png"))
	for player in players:
		player.stop()
	if failures == 0:
		print("PASS: Godot draws each scope only into the cameras that draw its Render View")
		quit(0)
	else:
		push_error("FAIL: %d render-view checks failed" % failures)
		quit(1)


func view_port(world: World3D) -> SubViewport:
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = world
	viewport.own_world_3d = false
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	return viewport


# The draw-order fixtures' sprites sit 1 m in front of and behind the owner along Z and face the camera.
func camera_in(viewport: SubViewport) -> Camera3D:
	var camera := Camera3D.new()
	camera.fov = 30.0
	camera.far = 100.0
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(0, 0.3, 10), Vector3(0, 0, -1.5))
	camera.make_current()
	return camera


func count(image: Image) -> Dictionary:
	var counts := {"red": 0, "green": 0, "blue": 0, "yellow": 0}
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			var c := image.get_pixel(x, y)
			var r := c.r > 0.5
			var g := c.g > 0.5
			var b := c.b > 0.5
			var low_r := c.r < 0.25
			var low_g := c.g < 0.25
			var low_b := c.b < 0.25
			if r and low_g and low_b:
				counts.red += 1
			elif low_r and g and low_b:
				counts.green += 1
			elif low_r and low_g and b:
				counts.blue += 1
			elif r and g and low_b:
				counts.yellow += 1
	return counts
