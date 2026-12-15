extends SceneTree

# #146/#185 quality and LOD per view (docs/design/quality-lod.md §3.5) through a compiled package: quality-lod.lfxp of
# CommentImageSmokeTests --draw-order-fixtures <dir> (DrawOrderTests.QualityLod.cs) has three 1 m sprites: red "All"
# (every tier and distance), green "High" (Medium and up), blue "Near" (High and up, LOD band 0 = nearer than 20 m).
# One player, two SubViewports of one World3D whose cameras look at the owner from 5 m and 30 m:
#   - at tier High the near camera shows red, green and blue, the far one red and green but no blue;
#   - at tier Low both show red only;
#   - each camera keeps one bit of the reserved LOD layers (default 13..20) in its cull mask.
# Needs a real window; LIBERAFX_PIXEL_ARTIFACTS keeps the captures.
const SIZE := Vector2i(320, 240)
const MIN_PIXELS := 20
const LOD_RANGE := 0xFF << 12 # layers 13..20 (libera_fx/lod/first_view_layer default)
var artifact_dir := ""
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func fail(message: String) -> void:
	push_error("FAIL: " + message)
	failures += 1


func set_tier(tier: int) -> void:
	ClassDB.class_call_static("LiberaFxQuality", "set_tier", tier)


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
	var package := FileAccess.get_file_as_bytes("res://quality-lod.lfxp")
	if package.is_empty():
		push_error("FAIL: compiler fixture res://quality-lod.lfxp is missing")
		quit(1)
		return

	var world := World3D.new()
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	world.environment = environment
	var near_view := view_port(world)
	var far_view := view_port(world)
	var near_camera := camera_in(near_view, 5.0)
	var far_camera := camera_in(far_view, 30.0)

	var owner := Node3D.new()
	near_view.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	owner.add_child(player)
	if player.play_package(package) != 0 or not player.is_playing():
		fail("quality-lod.lfxp does not play")
	player.set_process(false)

	for tier in [2, 0]:
		set_tier(tier)
		for i in range(4):
			player.advance(1.0 / 60.0)
			await process_frame
		await RenderingServer.frame_post_draw
		var near_bits: int = near_camera.cull_mask & LOD_RANGE
		var far_bits: int = far_camera.cull_mask & LOD_RANGE
		if near_bits == 0 or far_bits == 0 or near_bits == far_bits or (near_bits & (near_bits - 1)) != 0:
			fail("each camera must keep one LOD layer of its own (near %x far %x)" % [near_bits, far_bits])
		var near_image := near_view.get_texture().get_image()
		var far_image := far_view.get_texture().get_image()
		var near := count(near_image)
		var far := count(far_image)
		if tier == 2:
			if near.red <= MIN_PIXELS or near.green <= MIN_PIXELS or near.blue <= MIN_PIXELS:
				fail("High, 5 m: red, green and blue must draw: %s" % str(near))
			if far.red <= MIN_PIXELS or far.green <= MIN_PIXELS or far.blue != 0:
				fail("High, 30 m: red and green draw, blue does not: %s" % str(far))
		else:
			if near.red <= MIN_PIXELS or near.green != 0 or near.blue != 0:
				fail("Low, 5 m: only red draws: %s" % str(near))
			if far.red <= MIN_PIXELS or far.green != 0 or far.blue != 0:
				fail("Low, 30 m: only red draws: %s" % str(far))
		if not artifact_dir.is_empty():
			DirAccess.make_dir_recursive_absolute(artifact_dir)
			var name := "high" if tier == 2 else "low"
			near_image.save_png(artifact_dir.path_join("lod-view.%s.near.png" % name))
			far_image.save_png(artifact_dir.path_join("lod-view.%s.far.png" % name))
	# #146/#185 the editor's LOD distance preview: at 30 m the 5 m camera draws like the far one; cleared, blue is back.
	set_tier(2)
	for distance in [30.0, -1.0]:
		ClassDB.class_call_static("LiberaFxQuality", "set_lod_distance", distance)
		for i in range(4):
			player.advance(1.0 / 60.0)
			await process_frame
		await RenderingServer.frame_post_draw
		var image := near_view.get_texture().get_image()
		var seen := count(image)
		if distance > 0.0:
			if seen.red <= MIN_PIXELS or seen.green <= MIN_PIXELS or seen.blue != 0:
				fail("High, 5 m camera, LOD distance 30 m: red and green draw, blue does not: %s" % str(seen))
		elif seen.blue <= MIN_PIXELS:
			fail("High, 5 m camera, LOD distance cleared: blue draws again: %s" % str(seen))
		if not artifact_dir.is_empty():
			image.save_png(artifact_dir.path_join("lod-view.override%s.png" % ("30" if distance > 0.0 else "-auto")))
	set_tier(-1)
	player.stop()
	if failures == 0:
		print("PASS: Godot draws each card only in the cameras whose quality tier and LOD band include it")
		quit(0)
	else:
		push_error("FAIL: %d LOD view checks failed" % failures)
		quit(1)


func view_port(world: World3D) -> SubViewport:
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = world
	viewport.own_world_3d = false
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	return viewport


# A camera on the owner's +Z side at distance metres; the vertical field of view covers ±2.2 m at the owner.
func camera_in(viewport: SubViewport, distance: float) -> Camera3D:
	var camera := Camera3D.new()
	camera.fov = rad_to_deg(2.0 * atan(2.2 / distance))
	camera.far = 100.0
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(0, 0, distance), Vector3.ZERO)
	camera.make_current()
	return camera


func count(image: Image) -> Dictionary:
	var counts := {"red": 0, "green": 0, "blue": 0}
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			var c := image.get_pixel(x, y)
			var low_r := c.r < 0.25
			var low_g := c.g < 0.25
			var low_b := c.b < 0.25
			if c.r > 0.5 and low_g and low_b:
				counts.red += 1
			elif low_r and c.g > 0.5 and low_b:
				counts.green += 1
			elif low_r and low_g and c.b > 0.5:
				counts.blue += 1
	return counts
