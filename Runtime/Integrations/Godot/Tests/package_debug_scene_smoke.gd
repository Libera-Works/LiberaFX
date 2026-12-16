extends SceneTree


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension loaded"):
			return
	var player: Variant = ClassDB.instantiate("LiberaFxDebugPlayer")
	root.add_child(player)
	var package := FileAccess.get_file_as_bytes("res://adapter.lfxp")
	var ids: Variant = JSON.parse_string(FileAccess.get_file_as_string("res://adapter.ids.json"))
	if not check(ids is Dictionary and not package.is_empty(), "Direct Draw model fixture exists"):
		return
	if not check(player.load_package(package) != 0 and player.get_child_count() == 0,
			"Missing mesh binding fails without leaving a partial scene"):
		return
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.albedo_color = Color(0.9, 0.1, 0.1)
	var mesh := BoxMesh.new()
	mesh.material = material
	if not check(player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", mesh) == 0
			and player.load_package(package) == 0, "Explicit debug mesh binding loads"):
		return
	if not check(player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", mesh) != 0,
			"Bindings cannot mutate an active debug session"):
		return
	if not check(player.advance(0.0) == 0, "Initial worker submitted"):
		return
	var status := await completed(player)
	if not check(status["result"] == 0 and status["visual_preview"]
			and status["render_result"] == 0, "Initial worker publishes the scene: %s" % status):
		return
	var root_scope := player.get_node_or_null("LiberaFxRootScope") as Node3D
	# The root Cube is a Direct Draw: one MultiMesh of the bound mesh, submitted through the RenderingServer.
	var stats: Dictionary = player.get_render_stats()
	if not check(root_scope != null and stats.get("cpu_multimesh_batches") == 1
			and stats.get("render_server_instances") == 1 and root_scope.get_child_count() == 0,
			"Root Direct Draw renders the explicitly bound mesh without scene nodes: %s" % stats):
		return
	if not check(player.dispatch_signal(str(ids["rootSignalNodeId"])) == 0, "Spawn signal submitted"):
		return
	status = await completed(player)
	if not check(status["result"] == 0, "Spawn worker publishes child scene: %s" % status):
		return
	var spawn := find_event(player, 1)
	if not check(spawn.get("has_event", false)
			and spawn["container_id"] == ids["spawnableContainerId"],
			"Rendering preserves the child-selection Spawn event"):
		return
	var child_path := "%s_%d" % [spawn["container_id"], spawn["instance_id"]]
	stats = player.get_render_stats()
	if not check(root_scope.get_node_or_null(child_path) != null and stats.get("cpu_multimesh_batches") == 2,
			"Spawn created a separate child scope with its own Direct Draw"):
		return
	var uploads: int = stats.get("cpu_multimesh_buffer_uploads", 0)
	if not check(player.advance(0.25) == 0 and
			player.get_render_stats().get("cpu_multimesh_buffer_uploads") == uploads,
			"Submitting work does not update the scene before completion is acquired"):
		return
	var busy_value: Dictionary = player.read_package_value(ids["timeNodeId"],
		spawn["container_id"], spawn["instance_id"])
	if not check(busy_value["result"] != 0, "Unacquired worker values are inaccessible"):
		return
	status = await completed(player)
	var position: Dictionary = player.read_package_value(ids["vectorNodeId"],
		spawn["container_id"], spawn["instance_id"])
	var values: Array = position.get("values", [])
	if not check(status["result"] == 0 and player.get_render_stats().get("cpu_multimesh_buffer_uploads") > uploads
			and position.get("result", -1) == 0 and values.size() >= 3 and values[0] > 0.0
			and is_equal_approx(values[0], values[1]) and is_equal_approx(values[1], values[2]),
			"Idle completion applies the child runtime Time-driven position: %s" % position):
		return
	uploads = player.get_render_stats().get("cpu_multimesh_buffer_uploads")
	for _poll in range(4):
		player.poll()
	if not check(player.get_render_stats().get("cpu_multimesh_buffer_uploads") == uploads,
			"Idle polling does not advance the last frame"):
		return
	if OS.get_cmdline_user_args().has("--pixels"):
		var camera := Camera3D.new()
		camera.projection = Camera3D.PROJECTION_ORTHOGONAL
		camera.size = 4.0
		camera.position = Vector3(0, 0, 6)
		camera.environment = Environment.new()
		camera.environment.background_mode = Environment.BG_COLOR
		camera.environment.background_color = Color.BLACK
		root.add_child(camera)
		camera.make_current()
		await RenderingServer.frame_post_draw
		await RenderingServer.frame_post_draw
		var pixels := root.get_texture().get_image()
		load("res://liberafx_test_capture.gd").save(pixels, "pixels")
		var center := pixels.get_pixel(pixels.get_width() / 2, pixels.get_height() / 2)
		if not check(center.r > 0.5 and center.r > center.g * 2.0,
				"Completed CPU debug frame produced red center pixels: %s" % center):
			return
	if not check(player.force_terminate(spawn["container_id"], spawn["instance_id"]) == 0
			and root_scope.get_node_or_null(child_path) == null
			and player.get_render_stats().get("cpu_multimesh_batches") == 1,
			"Idle force termination removes the child scene immediately"):
		return
	var retired := find_event(player, 5)
	if not check(retired.get("has_event", false)
			and retired["instance_id"] == spawn["instance_id"],
			"Retirement remains visible to the debugger event consumer"):
		return
	player.close()
	status = player.poll()
	if not check(status.get("closed", false) and player.get_child_count() == 0,
			"Closing an idle debug player removes all owned scene scopes"):
		return
	print("PASS: Godot debug root/child scene, acquire boundary, event preservation and cleanup")
	quit(0)


func find_event(player: Node, kind: int) -> Dictionary:
	for _index in range(128):
		var event: Dictionary = player.next_package_event()
		if not event.get("has_event", false) or event["kind"] == kind:
			return event
	return {}


func completed(player: Node) -> Dictionary:
	var deadline := Time.get_ticks_msec() + 10000
	var status: Dictionary = player.poll()
	while status["busy"] and Time.get_ticks_msec() < deadline:
		await process_frame
		status = player.poll()
	return status


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
