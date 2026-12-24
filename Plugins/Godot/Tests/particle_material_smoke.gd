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
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(player)
	# The CPU batch, GPU Custom2, twenty GPU named values, and GPU named values of four types. GpuTyped also adds an attribute that nothing writes
	# (#225): the particle has no word for it, so the values are right only when it reads 0.
	for package: String in ["TwoParticles", "GpuRendererLinked", "GpuDynamic", "GpuTyped"]:
		if not await verify(player, viewport, package):
			return
	print("PASS particle material: distinct values in one CPU and two GPU batches, GPU Custom2, an unwritten value reads 0, real framebuffer, stop disappearance")
	quit(0)

func verify(player: Variant, viewport: SubViewport, package: String) -> bool:
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://%s.lfxp" % package)) == 0, "%s failed: " % package + player.get_gpu_error()):
		return false
	player.set_process_internal(false)
	var advanced: int = player._advance(0.1)
	if not check(advanced == 0, "%s: advance failed (%d): " % [package, advanced] + player.get_gpu_error()):
		return false
	await process_frame
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(image, package)
	var left := 0.0
	var right := 0.0
	for y in range(256):
		for x in range(256):
			if x < 128:
				left += image.get_pixel(x, y).r
			else:
				right += image.get_pixel(x, y).r
	var single := package == "GpuRendererLinked"
	if single:
		var center := image.get_pixel(128, 128).r
		if not check(center > 0.1 and center < 0.9, "GPU Custom2 mapping failed: %f" % center):
			return false
	elif not check(left > 10.0 and right > left * 2.0, "%s: named per-particle values did not reach a single batch: left=%f right=%f" % [package, left, right]):
		return false
	player.stop()
	await process_frame
	await RenderingServer.frame_post_draw
	var stopped := viewport.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(stopped, package + "-stopped")
	return check(stopped.get_pixel(128 if single else 166, 128).r < 0.01, "%s: the stopped particle batch remained visible" % package)
