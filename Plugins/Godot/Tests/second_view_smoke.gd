extends SceneTree

# #386: a draw is built while any viewport that shows its world sees it, not only the viewport the effect sits in. Two
# SubViewports share a world; the effect sits in the first. Per package (CPU sprites, CPU model, GPU model, GPU ribbon):
#   - the first camera has seen the effect and then looks away, the second one sees it: it keeps being built;
#   - an effect that starts while the first camera looks away and the second one sees it is built, and is in its picture;
#   - what does not draw does not count: the second viewport not updating, in a hidden container, with 3D disabled, showing
#     another world, a hidden window, or
#     its camera looking away as well: the draw is skipped as with one viewport. (A GPU ribbon
#     card is never skipped, the particles behind it are.)
# A GPU draw that reads the camera evaluates its Render Graph once for each camera that draws it, not more (#303).
# A Camera box holds the place of every view's camera (#571).
const PACKAGES := ["draw-order", "engine-fountain-sim-1k", "direct-model", "gpu-procedural-model", "per-view-gpu-ribbon"]
const AT := Vector3(0, 1, 10)
var failures := 0
var views := []
var container: SubViewportContainer
var window: Window


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> void:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var world := World3D.new()
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.background_color = Color.BLACK
	container = SubViewportContainer.new()
	root.add_child(container)
	for index in 2:
		var viewport := SubViewport.new()
		viewport.size = Vector2i(160, 120)
		viewport.world_3d = world
		(container if index == 1 else root).add_child(viewport)
		viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
		var camera := Camera3D.new()
		viewport.add_child(camera)
		camera.make_current()
		views.append(viewport)
	root.gui_embed_subwindows = true
	window = Window.new()
	window.size = Vector2i(160, 120)
	window.world_3d = world
	window.hide()
	root.add_child(window)
	var window_camera := Camera3D.new()
	window.add_child(window_camera)
	window_camera.make_current()
	window_camera.look_at_from_position(AT, Vector3.ZERO)
	for name: String in PACKAGES:
		await package(name, world)
	await camera_box()
	await graphs_of_cameras()
	if failures == 0:
		print("PASS: Godot builds what any drawing viewport of its world sees: ", ", ".join(PACKAGES))
	quit(1 if failures else 0)


# #571: a Camera box around a draw that both views share. The effect's own camera is 40 m away, the second one is near.
func camera_box() -> void:
	views[0].get_camera_3d().look_at_from_position(Vector3(0, 1, 40), Vector3.ZERO)
	look(1, true)
	var player: Variant = play("per-view-camera-box")
	await frames(player, 10)
	await RenderingServer.frame_post_draw
	var lit := lit_pixels(views[1])
	print("OBS: a Camera box, two views: ", lit, " lit pixels in the near one")
	check(lit > 4, "a Camera box: the second view shows what is near it (%d)" % lit)
	end(player)
	await process_frame


# #303: the further cameras run before the draw's own, whose rows stay; so its Render Graph does not run again for them.
func graphs_of_cameras() -> void:
	for name: String in ["per-view-gpu", "per-view-gpu-model"]:
		look(0, true)
		look(1, true)
		for cameras in [1, 2]:
			views[1].render_target_update_mode = SubViewport.UPDATE_ALWAYS if cameras == 2 else SubViewport.UPDATE_DISABLED
			var player: Variant = play(name)
			await frames(player, 40)
			player.call("_test_gpu_dispatch_counts")
			await frames(player, 10)
			var graphs := int(player.call("_test_gpu_dispatch_counts").graphs)
			print("OBS: ", name, ", ", cameras, " camera(s): ", graphs, " Render Graphs in 10 frames")
			check(graphs == 10 * cameras, "%s, %d camera(s): one Render Graph for each, not %d in 10 frames" % [name, cameras, graphs])
			end(player)
			await process_frame
	views[1].render_target_update_mode = SubViewport.UPDATE_ALWAYS


func lit_pixels(viewport: SubViewport) -> int:
	var image: Image = viewport.get_texture().get_image()
	var lit := 0
	for y in image.get_height():
		for x in image.get_width():
			lit += 1 if image.get_pixel(x, y).get_luminance() > 0.05 else 0
	return lit


func look(index: int, at_effect: bool) -> void:
	views[index].get_camera_3d().look_at_from_position(AT, Vector3.ZERO if at_effect else AT + Vector3(0, 0, 20))


func package(name: String, world: World3D) -> void:
	look(0, true)
	look(1, true)
	var player: Variant = play(name)
	await frames(player, 40)
	expect(player, name + ": both see it", false)
	look(0, false)
	await frames(player, 10)
	expect(player, name + ": seen before, only the second view sees it", false)
	look(1, false)
	await frames(player, 10)
	expect(player, name + ": both look away", true)
	look(1, true)
	await frames(player, 3)
	expect(player, name + ": the second view looks back", false)

	views[1].render_target_update_mode = SubViewport.UPDATE_DISABLED
	await frames(player, 10)
	expect(player, name + ": the second viewport does not update", true)
	views[1].render_target_update_mode = SubViewport.UPDATE_ALWAYS
	container.hide()
	await frames(player, 10)
	expect(player, name + ": the second viewport's container is hidden", true)
	container.show()
	views[1].disable_3d = true
	await frames(player, 10)
	expect(player, name + ": the second viewport has 3D disabled", true)
	views[1].render_target_update_mode = SubViewport.UPDATE_DISABLED
	views[1].disable_3d = false
	window.show()
	await frames(player, 10)
	expect(player, name + ": a window sees it", false)
	window.hide()
	await frames(player, 10)
	expect(player, name + ": the window is hidden", true)
	views[1].render_target_update_mode = SubViewport.UPDATE_ALWAYS
	views[1].world_3d = World3D.new()
	await frames(player, 10)
	expect(player, name + ": the second viewport shows another world", true)
	views[1].world_3d = world
	end(player)
	await process_frame

	player = play(name)
	await frames(player, 40)
	expect(player, name + ": never seen by the first, the second view sees it", false)
	await RenderingServer.frame_post_draw
	var lit := lit_pixels(views[1])
	print("OBS: ", name, ": ", lit, " lit pixels in the second view")
	check(lit > 4, name + ": the second view shows an effect the first has never seen (%d)" % lit)
	end(player)
	await process_frame


func play(name: String) -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	views[0].add_child(player)
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	player.set_texture_binding("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture", ImageTexture.create_from_image(image))
	var cube := BoxMesh.new()
	cube.material = StandardMaterial3D.new()
	cube.material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", cube)
	var unlit := ShaderMaterial.new()
	unlit.shader = Shader.new()
	unlit.shader.code = "shader_type spatial; render_mode unshaded; uniform vec4 Color = vec4(1.0); void fragment() { ALBEDO = Color.rgb; }"
	player.set_material_binding("builtin:unlit-color", unlit)
	check(player._play_package(FileAccess.get_file_as_bytes("res://%s.lfxp" % name)) == 0, "%s plays: %s" % [name, player.get_gpu_error()])
	player.set_process_internal(false)
	return player


func end(player: Variant) -> void:
	player.stop()
	player.free()


func frames(player: Variant, count: int) -> void:
	for index in count:
		check(player._advance(1.0 / 60.0) == 0, "advance: " + player.get_gpu_error())
		await process_frame


func expect(player: Variant, what: String, skipped: bool) -> void:
	var states := []
	for entry in player.get_draw_visibility():
		if entry.kind != "gpuRibbon":
			states.append(entry.state)
	# "unseen": the one build in eight while skipping.
	var wanted := ["skipped (not visible)", "unseen"] if skipped else ["drawn"]
	check(not states.is_empty() and states.all(func(state): return state in wanted), "%s: %s, not %s" % [what, wanted, states])
