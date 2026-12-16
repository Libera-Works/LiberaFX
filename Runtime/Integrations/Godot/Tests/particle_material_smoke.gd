extends SceneTree

func _initialize() -> void:
	run.call_deferred()

func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error(message)
		quit(1)
	return condition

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
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	viewport.add_child(player)
	if not check(player.play_package(FileAccess.get_file_as_bytes("res://TwoParticles.lfxp")) == 0, "Particle package failed: " + player.get_gpu_error()):
		return
	player.set_process(false)
	var advanced: int = player.advance(0.1)
	if not check(advanced == 0, "Particle advance failed (%d): " % advanced + player.get_gpu_error()):
		return
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(image, "image")
	var gpu := OS.get_environment("LIBERAFX_PARTICLE_MATERIAL_GPU") == "1"
	var left := 0.0
	var right := 0.0
	for y in range(256):
		for x in range(256):
			if x < 128:
				left += image.get_pixel(x, y).r
			else:
				right += image.get_pixel(x, y).r
	image.save_png("res://particle-material.png")
	var gpu_pair := OS.get_environment("LIBERAFX_PARTICLE_MATERIAL_GPU_PAIR") == "1"
	if gpu and not gpu_pair:
		var center := image.get_pixel(128, 128).r
		if not check(center > 0.1 and center < 0.9, "GPU Custom2 mapping failed: %f" % center):
			return
	elif not check(left > 10.0 and right > left * 2.0, "Named per-particle values did not reach a single batch: left=%f right=%f" % [left, right]):
		return
	player.stop()
	await process_frame
	await RenderingServer.frame_post_draw
	var stopped := viewport.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(stopped, "stopped")
	if not check(stopped.get_pixel(128 if gpu and not gpu_pair else 166, 128).r < 0.01, "Stopped particle batch remained visible"):
		return
	print("PASS particle material: distinct values in one GPU batch, real Vulkan framebuffer, stop disappearance" if gpu_pair else "PASS particle material: mapped Custom2, real Vulkan framebuffer, stop disappearance" if gpu else "PASS particle material: distinct scalar values in one CPU batch, real Vulkan framebuffer, stop disappearance")
	quit(0)
