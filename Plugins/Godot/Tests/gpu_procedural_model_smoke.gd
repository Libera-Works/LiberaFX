extends SceneTree

# #181: a GPU Model Renderer with a Procedural Model on its Model pin. The model MultiMesh instances the scope's
# procedural mesh (no mesh binding), drawn with the procedural model shader as its material override, and the GPU
# writes live particles into its buffer as for an engine model. The picture must show the white boxes.
# Fixture: CommentImageSmokeTests --gpu-procedural-model-fixture <dir>/gpu-procedural-model.lfxp.
# Needs a RenderingDevice: run windowed (not --headless).


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://gpu-procedural-model.lfxp")
	if not check(not bytes.is_empty(), "GPU procedural model fixture exists"):
		return
	RenderingServer.set_default_clear_color(Color.BLACK) # lit pixels are the effect's
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	if not check(player.play_package(bytes) == 0, "Play the GPU procedural model package: " + player.get_gpu_error()):
		return
	for frame in 60:
		await process_frame
	await RenderingServer.frame_post_draw
	var instances: Array = []
	find_multimeshes(player, instances)
	if not check(instances.size() == 1, "One GPU model MultiMesh (found %d)" % instances.size()):
		return
	var node: MultiMeshInstance3D = instances[0]
	if not check(node.multimesh.mesh != null and node.material_override is ShaderMaterial,
			"The MultiMesh draws the scope's procedural mesh with the procedural model material"):
		return
	var data := RenderingServer.multimesh_get_buffer(node.multimesh.get_rid())
	var live := 0
	for i in node.multimesh.instance_count:
		for k in 12:
			if data[i * 16 + k] != 0.0:
				live += 1
				break
	var picture := root.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(picture, "picture")
	picture.save_png("res://gpu-procedural-model.png")
	var lit := 0
	for y in picture.get_height():
		for x in picture.get_width():
			var color := picture.get_pixel(x, y)
			if color.r + color.g + color.b > 0.12:
				lit += 1
	print("OBS: live=", live, " lit=", lit)
	if not check(live > 0, "Live particles are instances (%d)" % live) or \
			not check(lit > 50, "The procedural boxes are visible (%d pixels)" % lit) or \
			not check(player.get_gpu_error() == "", "No GPU error: " + player.get_gpu_error()):
		return
	print("GPU_PROCEDURAL_MODEL_SMOKE_PASS live=%d" % live)
	quit(0)


func find_multimeshes(node: Node, out: Array) -> void:
	for child in node.get_children():
		if child is MultiMeshInstance3D and child.multimesh:
			out.append(child)
		find_multimeshes(child, out)


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("GPU_PROCEDURAL_MODEL_SMOKE_FAIL: " + message)
		quit(1)
	return condition
