extends SceneTree

# A Procedural Material reads the CPU sprite's flipbook (sprite-materials.md, Sprite Flipbook UV / Sprite Time):
# the fixture SpriteFlipbook.lfxp (ParticleMaterialTests) draws one sprite at the origin whose color is
# (current cell u, frame count * 0.25, 0.25, 1); the left cell plays for 1 s, then the right one.

func _initialize() -> void:
	run.call_deferred()

func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error(message)
		quit(1)
	return condition

func centre(viewport: SubViewport) -> Color:
	return load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), "viewport").get_pixel(128, 128)

func run() -> void:
	if not GDExtensionManager.is_extension_loaded("res://liberafx.gdextension"):
		if not check(GDExtensionManager.load_extension("res://liberafx.gdextension") == GDExtensionManager.LOAD_STATUS_OK, "Extension load failed"):
			return
	if not check(RenderingServer.get_rendering_device() != null, "Real graphics device required"):
		return
	RenderingServer.set_default_clear_color(Color.BLACK)
	var viewport := SubViewport.new()
	viewport.size = Vector2i(256, 256)
	viewport.own_world_3d = true
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var camera := Camera3D.new()
	viewport.add_child(camera)
	camera.position = Vector3(0, 0, 4)
	camera.look_at(Vector3.ZERO)
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 4.0
	camera.current = true
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(player)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://SpriteFlipbook.lfxp")) == 0, "Sprite flipbook package failed: " + player.get_gpu_error()):
		return
	player.set_process_internal(false)
	if not check(player._advance(0.5) == 0, "Advance failed: " + player.get_gpu_error()):
		return
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	var first := centre(viewport)
	if not check(player._advance(1.0) == 0, "Advance failed: " + player.get_gpu_error()):
		return
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	var second := centre(viewport)
	load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), "viewport").save_png("res://sprite-flipbook-material.png")
	if not check(first.r > 0.05 and second.r > first.r + 0.2, "The material did not follow the flipbook cell: %s then %s" % [first, second]):
		return
	if not check(first.g > 0.1 and absf(first.g - second.g) < 0.05, "Sprite Time frame count did not reach the material: %s" % first):
		return
	print("PASS sprite flipbook material: cell UV %.3f -> %.3f, frame count channel %.3f" % [first.r, second.r, first.g])
	quit(0)
