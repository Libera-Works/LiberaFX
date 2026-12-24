extends SceneTree

# #285 per-camera evaluation (docs/design/camera-views.md "Per-view evaluation"): per-view.lfxp and per-view-gpu.lfxp of
# CommentImageSmokeTests --draw-order-fixtures <dir> (DrawOrderTests.PerView.cs) draw one 1 m sprite coloured by the
# camera that draws it: red when the Render View's position X is at least 0, green below. Two SubViewports of one
# World3D look at it from either side at once (two Game cameras, as in split screen):
#   - each view sees its own colour (one red, the other green), on the CPU sprite (GPU sprite chain) and on the GPU
#     Particle's sprites (RenderingDevice renderers) and on its GPU ribbons (per-view-gpu-ribbon.lfxp: the ribbon's Render
#     Graph colours its strips the same way); before #285 both showed the colour of one camera;
#   - not one pixel of the other camera's colour in either view, in any frame (a copy that ignores culling also
#     skips the cameras' layer test and shows to both: Godot GPU variants are culled by their box);
#   - with only one view rendering, that view still sees its own colour (no split, no copy).
#   - #300: per-view-model-wired.lfxp (the cube with a wired ShaderMaterial) and per-view-metaball-material.lfxp (the ball with
#     a ShaderMaterial) scale what they draw by the camera, and each view's copy draws with the one material of the draw.
#   - per-view-model.lfxp (a CPU model) and per-view-gpu-model.lfxp (GPU models) scale a cube by the camera: the view at
#     X >= 0 sees it, the other none of it; after the cameras changed places, the other way around.
#   - per-view-ribbon.lfxp and per-view-chain-ribbon.lfxp (CPU ribbons: a list and a particle topology) colour their strips,
#     per-view-metaball.lfxp (a CPU surface) scales its ball the same way, in every renderer.
#   - per-view-decal.lfxp (a CPU decal) and per-view-gpu-decal.lfxp (GPU decals) size their boxes by the camera. A decal is
#     one object for every camera, so it follows the effect's camera (the left view's): both views see the same, and a
#     warning says so once, not before a second camera draws one in the same frame (one that takes over from the first does not).
#   - per-view-wrap.lfxp (a CPU sprite) and per-view-wrap-gpu.lfxp (GPU sprites): Camera Wrap brings the sprite to the owner
#     for the camera at X >= 0 and leaves it 20 m away for the other, and the other way around after they changed places.
#   - #303: two effects of per-view.lfxp in one shared world draw in one batch per camera (two with two cameras, one with
#     one), and each view still sees only its own colour on both; before, the first camera's batch showed to both cameras
#     and the second camera's copies did not batch. Hidden, no camera's copy draws.
# Needs a real window; LIBERAFX_PIXEL_ARTIFACTS keeps the captures.
const SIZE := Vector2i(160, 120)
const MIN_PIXELS := 20
var artifact_dir := ""


class WarningLog:
	extends Logger
	var lock := Mutex.new()
	var decals := 0

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor_notify: bool,
			_error_type: int, _script_backtraces: Array[ScriptBacktrace]) -> void:
		if (code + rationale).contains("a Decal Renderer of"):
			lock.lock()
			decals += 1
			lock.unlock()


var failures := 0


func _initialize() -> void:
	run.call_deferred()


func fail(message: String) -> void:
	print("FAIL: " + message) # a kept log may hold the standard output only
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
	var world := World3D.new()
	var left := view_port(world)
	var right := view_port(world)
	camera_in(left, -3.0)
	camera_in(right, 3.0)
	var rendering_device := RenderingServer.get_rendering_device() != null
	await check(left, right, "per-view.lfxp")
	await check_model(left, right, "per-view-metaball-material.lfxp")
	await check_model(left, right, "per-view-model-wired.lfxp")
	await check_model(left, right, "per-view-wrap.lfxp")
	await check(left, right, "per-view-ribbon.lfxp")
	await check(left, right, "per-view-chain-ribbon.lfxp")
	await check_model(left, right, "per-view-metaball.lfxp")
	if rendering_device:
		await check_batched(left, right, "per-view.lfxp")
		await check(left, right, "per-view-gpu.lfxp")
		await check(left, right, "per-view-gpu-ribbon.lfxp")
		await check_model(left, right, "per-view-model.lfxp")
		await check_model(left, right, "per-view-gpu-model.lfxp")
		await check_model(left, right, "per-view-gpu-shape.lfxp") # #380 LIBERA FX's own box with the bound material
		await check_model(left, right, "per-view-wrap-gpu.lfxp")
		await check_decals(left, right, world)
	else:
		print("OBS: no RenderingDevice: GPU Particle part skipped")
	print("per_view_smoke: %d failure(s)" % failures)
	quit(1 if failures > 0 else 0)


func view_port(world: World3D) -> SubViewport:
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = world
	viewport.own_world_3d = false
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	return viewport


# A camera at (x, 0, 6) looking at the owner.
func camera_in(viewport: SubViewport, x: float) -> Camera3D:
	var camera := Camera3D.new()
	camera.fov = 30.0
	camera.far = 100.0
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(x, 0, 6), Vector3.ZERO)
	camera.make_current()
	return camera


# Decals on a black floor, seen from above on either side.
func check_decals(left: SubViewport, right: SubViewport, world: World3D) -> void:
	var log := WarningLog.new()
	OS.add_logger(log)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color.WHITE
	environment.ambient_light_energy = 1.0
	world.environment = environment
	var floor_mesh := PlaneMesh.new()
	floor_mesh.size = Vector2(12, 12)
	var black := StandardMaterial3D.new()
	black.albedo_color = Color.BLACK
	black.metallic_specular = 0.0
	floor_mesh.material = black
	var ground := MeshInstance3D.new()
	ground.mesh = floor_mesh
	left.add_child(ground)
	for file in ["per-view-decal.lfxp", "per-view-gpu-decal.lfxp"]:
		var package := FileAccess.get_file_as_bytes("res://" + file)
		var holder := Node3D.new()
		left.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		if package.is_empty() or player._play_package(package) != 0:
			fail("%s is missing or does not play" % file)
			holder.queue_free()
			continue
		player.set_process_internal(false)
		var before := log.decals
		# One camera takes over from the other from one frame to the next, and back: never two in one frame.
		for turn in 3:
			left.render_target_update_mode = SubViewport.UPDATE_DISABLED if turn == 1 else SubViewport.UPDATE_ALWAYS
			right.render_target_update_mode = SubViewport.UPDATE_ALWAYS if turn == 1 else SubViewport.UPDATE_DISABLED
			for i in range(5):
				player._advance(1.0 / 60.0)
				await process_frame
				await RenderingServer.frame_post_draw
		if log.decals != before:
			fail("%s: one camera took over from the other, and yet the warning for two came" % file)
		var seen := []
		for step in ["one", "both", "swapped"]:
			right.render_target_update_mode = SubViewport.UPDATE_DISABLED if step == "one" else SubViewport.UPDATE_ALWAYS
			var side := 3.0 if step == "swapped" else -3.0
			left.get_camera_3d().look_at_from_position(Vector3(side, 5, 6), Vector3.ZERO)
			right.get_camera_3d().look_at_from_position(Vector3(-side, 5, 6), Vector3.ZERO)
			for i in range(30):
				player._advance(1.0 / 60.0)
				await process_frame
				await RenderingServer.frame_post_draw
			# A viewport that is off keeps its last picture: nothing to read there.
			var pair := [reddish(left.get_texture().get_image()), -1 if step == "one" else reddish(right.get_texture().get_image())]
			if not artifact_dir.is_empty():
				DirAccess.make_dir_recursive_absolute(artifact_dir)
				left.get_texture().get_image().save_png(artifact_dir.path_join("%s.%s.png" % [file.get_basename(), step]))
			seen.append(pair)
			if step == "one" and before == 0 and log.decals != 0:
				fail("%s: one camera draws the decal, and yet the warning came" % file)
		print("OBS: ", file, " reddish pixels (left, right; -1: that camera is off): one camera, both, swapped ", seen, ", warnings ", log.decals)
		var first: bool = seen[0][0] > MIN_PIXELS
		if (seen[1][0] > MIN_PIXELS) != first or (seen[1][1] > MIN_PIXELS) != first:
			fail("%s: both views show the decal as the effect's one camera has it: %s" % [file, seen])
		if (seen[2][0] > MIN_PIXELS) == first or (seen[2][1] > MIN_PIXELS) == first:
			fail("%s: the decal follows the effect's camera when it changes sides: %s" % [file, seen])
		player.stop()
		holder.queue_free()
		await process_frame
	if log.decals != 1:
		fail("two cameras and two decals that read the camera: one warning, not %d" % log.decals)
	OS.remove_logger(log)
	ground.queue_free()
	world.environment = null


func reddish(image: Image) -> int:
	var pixels := 0
	for y in range(image.get_height()):
		for x in range(image.get_width()):
			var color := image.get_pixel(x, y)
			if color.r > 0.1 and color.r > 1.5 * color.g:
				pixels += 1
	return pixels


func check(left: SubViewport, right: SubViewport, file: String) -> void:
	var package := FileAccess.get_file_as_bytes("res://" + file)
	if package.is_empty():
		fail("compiler fixture res://%s is missing" % file)
		return
	var holder := Node3D.new()
	left.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if player._play_package(package) != 0 or not player.is_playing():
		fail("%s does not play" % file)
		holder.queue_free()
		return
	player.set_process_internal(false)
	for step in ["both", "one"]:
		right.render_target_update_mode = SubViewport.UPDATE_ALWAYS if step == "both" else SubViewport.UPDATE_DISABLED
		# Every frame is checked: a copy shown to the wrong camera shows up as a few pixels at the growing edge.
		for i in range(8):
			player._advance(1.0 / 60.0)
			await process_frame
			await RenderingServer.frame_post_draw
			if step == "both" and i < 7:
				var l := count(left.get_texture().get_image())
				var r := count(right.get_texture().get_image())
				if min(l.red, l.green) != 0 or min(r.red, r.green) != 0 or (l.red != 0) == (r.red != 0) and l.red + r.red != 0:
					fail("%s frame %d: a camera sees the other camera's colour: left %s, right %s" % [file, i, str(l), str(r)])
		var left_image := left.get_texture().get_image()
		var a := count(left_image)
		if step == "both":
			var right_image := right.get_texture().get_image()
			var b := count(right_image)
			print("OBS: %s two cameras: left %s, right %s" % [file, str(a), str(b)])
			var left_is_red: bool = a.red > a.green
			var own_left: int = a.red if left_is_red else a.green
			var other_left: int = a.green if left_is_red else a.red
			var own_right: int = b.green if left_is_red else b.red
			var other_right: int = b.red if left_is_red else b.green
			if own_left <= MIN_PIXELS or other_left != 0 or own_right <= MIN_PIXELS or other_right != 0:
				fail("%s: each camera sees only its own colour (one red, one green, no pixel of the other): left %s, right %s" % [file, str(a), str(b)])
			if not artifact_dir.is_empty():
				left_image.save_png(artifact_dir.path_join("per-view.%s.left.png" % file.get_basename()))
				right_image.save_png(artifact_dir.path_join("per-view.%s.right.png" % file.get_basename()))
		else:
			print("OBS: %s one camera: left %s" % [file, str(a)])
			if a.red + a.green <= MIN_PIXELS or (a.red != 0 and a.green != 0):
				fail("%s: alone, the left camera sees one colour: %s" % [file, str(a)])
	right.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	player.stop()
	holder.queue_free()
	await process_frame


# #303: two effects one above the other (the batch, at their middle, is nearer to both cameras than either effect, so a
# batch shown to the wrong camera draws over that camera's own sprites).
func check_batched(left: SubViewport, right: SubViewport, file: String) -> void:
	var package := FileAccess.get_file_as_bytes("res://" + file)
	var holders: Array = []
	var players: Array = []
	for y in [-0.8, 0.8]:
		var holder := Node3D.new()
		holder.position = Vector3(0, y, 0)
		left.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		if player._play_package(package) != 0 or not player.is_playing():
			fail("%s does not play in a batch" % file)
		player.set_process_internal(false)
		holders.append(holder)
		players.append(player)
	players[0]._test_set_draw_batching(true)
	for step in ["both", "one", "both again", "hidden"]:
		var cameras := 1 if step == "one" else 2
		right.render_target_update_mode = SubViewport.UPDATE_ALWAYS if cameras == 2 else SubViewport.UPDATE_DISABLED
		if step == "hidden":
			holders[0].visible = false
			holders[1].visible = false
		var what := "%s, two effects, %s" % [file, step]
		for i in range(8):
			players[0]._advance_together([players[1]], 1.0 / 60.0)
			await process_frame
			await RenderingServer.frame_post_draw
			if i < 2: # a new camera is found and the new copies only enrol in the first frames
				continue
			var l := count(left.get_texture().get_image())
			var r := count(right.get_texture().get_image()) if cameras == 2 else {"red": 0, "green": 0}
			if step == "hidden":
				if l.red + l.green + r.red + r.green != 0:
					fail("%s, frame %d: nothing is drawn: left %s, right %s" % [what, i, str(l), str(r)])
			elif min(l.red, l.green) != 0 or l.red + l.green <= 2 * MIN_PIXELS:
				fail("%s, frame %d: the left camera sees both effects in its own colour: %s" % [what, i, str(l)])
			elif cameras == 2 and (min(r.red, r.green) != 0 or r.red + r.green <= 2 * MIN_PIXELS or (l.red != 0) == (r.red != 0)):
				fail("%s, frame %d: the right camera sees both effects in its own colour: left %s, right %s" % [what, i, str(l), str(r)])
			if i == 7:
				print("OBS: %s: left %s, right %s" % [what, str(l), str(r)])
				if not artifact_dir.is_empty():
					left.get_texture().get_image().save_png(artifact_dir.path_join("per-view.batched.%s.left.png" % step.replace(" ", "-")))
					right.get_texture().get_image().save_png(artifact_dir.path_join("per-view.batched.%s.right.png" % step.replace(" ", "-")))
		var batching: Dictionary = players[0]._test_draw_batching()
		print("OBS: %s: %s batches, %s members" % [what, str(batching.get("batches")), str(batching.get("members"))])
		var batches := 0 if step == "hidden" else cameras
		if int(batching.get("batches", -1)) != batches or int(batching.get("members", -1)) != 2 * batches:
			fail("%s: one batch per camera holds both effects (%d): %s batches, %s members" % [what, batches, str(batching.get("batches")), str(batching.get("members"))])
	right.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	for player in players:
		player.stop()
	for holder in holders:
		holder.queue_free()
	await process_frame


func check_model(left: SubViewport, right: SubViewport, file: String) -> void:
	var package := FileAccess.get_file_as_bytes("res://" + file)
	if package.is_empty():
		fail("compiler fixture res://%s is missing" % file)
		return
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.albedo_color = Color(1, 0, 1)
	var cube := BoxMesh.new()
	cube.material = material
	var holder := Node3D.new()
	left.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	var shader := Shader.new()
	shader.code = "shader_type spatial; render_mode unshaded; uniform vec4 Color = vec4(1.0); void fragment() { ALBEDO = vec3(1.0, 0.0, 1.0) * max(Color.r, 0.5); }"
	var bound := ShaderMaterial.new()
	bound.shader = shader
	player.set_material_binding("builtin:unlit-color", bound)
	if player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", cube) != 0 or player._play_package(package) != 0 or not player.is_playing():
		fail("%s does not play" % file)
		holder.queue_free()
		return
	player.set_process_internal(false)
	var left_camera := left.get_camera_3d()
	var right_camera := right.get_camera_3d()
	var seen := []
	var surface := file.contains("metaball") # its own lit colour, not the bound cube's
	if surface: # with no light a white surface has the background's colour (Godot's ambient light)
		holder.add_child(DirectionalLight3D.new())
	for step in 2:
		for i in range(8):
			player._advance(1.0 / 60.0)
			await process_frame
			await RenderingServer.frame_post_draw
		seen.append([cubes(left.get_texture().get_image(), surface), cubes(right.get_texture().get_image(), surface)])
		var transform := left_camera.global_transform
		left_camera.global_transform = right_camera.global_transform
		right_camera.global_transform = transform
	var stats: Dictionary = player.get_render_stats()
	print("OBS: %s: %s view copies, %s with a material of their own" % [file, stats.get("view_copies"), stats.get("view_copy_materials")])
	if not file.contains("gpu") and int(stats.get("view_copies", 0)) < 1:
		fail("%s: the second view has its copy" % file)
	# A CPU sprite's built-in material holds the texture with its draw's values and order, which are each view's own.
	var own := int(stats.get("view_copies", 0)) if file == "per-view-wrap.lfxp" else 0
	if int(stats.get("view_copy_materials", -1)) != own:
		fail("%s: %d of the views' copies draw with a material of their own, not %s" % [file, own, stats.get("view_copy_materials")])
	print("OBS: %s [left, right], then with the cameras' places changed: %s" % [file, str(seen)])
	var side := 0 if seen[0][0] > 0 else 1
	if seen[0][side] <= MIN_PIXELS or seen[0][1 - side] != 0:
		fail("%s: one view sees the cube, the other none of it: %s" % [file, str(seen)])
	if seen[1][1 - side] <= MIN_PIXELS or seen[1][side] != 0:
		fail("%s: after the cameras changed places the other view sees it: %s" % [file, str(seen)])
	player.stop()
	holder.queue_free()
	await process_frame


# Pixels of the magenta cube; of a surface in its own colour: what differs from the background (the corner).
func cubes(image: Image, surface: bool) -> int:
	var total := 0
	var empty := image.get_pixel(0, 0)
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			var c := image.get_pixel(x, y)
			if surface:
				if max(abs(c.r - empty.r), abs(c.g - empty.g), abs(c.b - empty.b)) > 0.1:
					total += 1
			elif min(c.r, c.b) - c.g > 0.4:
				total += 1
	return total


func count(image: Image) -> Dictionary:
	var counts := {"red": 0, "green": 0}
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			var c := image.get_pixel(x, y)
			# One channel well above the others: additive ribbons over the grey background are (0.3+, 1, 0.3+).
			if c.r > 0.5 and c.r - max(c.g, c.b) > 0.4:
				counts.red += 1
			elif c.g > 0.5 and c.g - max(c.r, c.b) > 0.4:
				counts.green += 1
	return counts
