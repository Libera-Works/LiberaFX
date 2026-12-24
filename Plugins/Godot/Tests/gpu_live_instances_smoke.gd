extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #295 (docs/design/gpu-children.md §9): a GPU Sprite / Model renderer draws only its live instances. The MultiMesh's
# indirect command holds the count the GPU made from this frame's particles. Checked against one instance per slot
# (_test_set_gpu_live_draw(false)), effects stepped by hand at 1/60 s:
# - the same pixels on the first frames, with every particle alive and after the ring wrapped (dead slots between live);
# - the command's count = the particles alive in the same frame, its rows all drawn and every row past them zero;
# - two cameras on opposite sides of a draw sorted by View Depth (#285): each sees the same pixels as without the live
#   draw, and its copy draws the live instances only, far to near for that camera (two different orders);
# - a model mesh changed in place gets new commands; a mesh with LODs keeps one instance per slot, is counted
#   in the statistics and, from a million vertices per draw, warned about once per mesh (#386).
const STEPS := [1, 2, 3, 40, 130, 200, 290]
var failures := 0


class Warnings extends Logger:
	var lines := PackedStringArray()

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor: bool, _type: int, _backtraces: Array[ScriptBacktrace]) -> void:
		if (code + rationale).contains("Generate LODs"):
			lines.append(code + rationale)


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("GPU_LIVE_INSTANCES_FAIL: " + message)
		failures += 1
	return condition


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("GPU_LIVE_INSTANCES_FAIL: extension library not loaded")
			quit(1)
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(2, 1, 9)
	camera.make_current()
	var light := DirectionalLight3D.new()
	root.add_child(light)
	light.rotation_degrees = Vector3(-40, 30, 0)
	light.shadow_enabled = true
	for file in ["gpu-children-dense.lfxp", "gpu-children-sparse.lfxp"]:
		await compare(file, func(): return null)
	await compare("gpu-model.lfxp", func(): return BoxMesh.new())
	await two_cameras(camera)
	await mesh_with_lods()
	live_draw(true)
	if failures == 0:
		print("GPU_LIVE_INSTANCES_PASS")
	quit(1 if failures > 0 else 0)


func live_draw(enabled: bool) -> void:
	var probe: Variant = ClassDB.instantiate("LiberaFxEffect")
	probe.call("_test_set_gpu_live_draw", enabled)
	probe.free()


func make_player(file: String, mesh: Mesh) -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	if mesh != null:
		check(player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", mesh) == 0, "the mesh binds")
	check(player._play_package(FileAccess.get_file_as_bytes("res://" + file)) == 0, file + " plays: " + player.get_gpu_error())
	player.set_process_internal(false)
	check(player._advance(1.0 / 60.0) == 0, "first frame")
	if mesh == null:
		for child in 3:
			check(player.send_signal("Child", Vector3(child * 1.5, 0, 0)) == 0, "Child %d fires" % child)
	return player


func compare(file: String, make_mesh: Callable) -> void:
	var pictures := []
	var compared := 0
	# The first pass only warms up: Godot draws with its general shader until the specialized pipelines are compiled in
	# the background, and on Mobile the two differ by 1/255 in some pixels.
	for pass_index in 3:
		var live := pass_index != 1
		live_draw(live)
		var mesh: Mesh = make_mesh.call()
		var player: Variant = make_player(file, mesh)
		var shots := []
		for step in range(1, STEPS.back() + 1):
			if not check(player._advance(1.0 / 60.0) == 0, "%s step %d: %s" % [file, step, player.get_gpu_error()]):
				return
			if step == 250 and mesh is BoxMesh:
				mesh.subdivide_width = 3 # in place: more indices per instance from here on
				mesh.size = Vector3(1.5, 0.5, 1)
			if not step in STEPS:
				continue
			await RenderingServer.frame_post_draw
			shots.append(root.get_texture().get_image())
			if pass_index == 2:
				compared += counts(player, file, step)
		if pass_index > 0:
			pictures.append(shots)
		else:
			await create_timer(0.5).timeout
		player.queue_free()
		await process_frame
	check(compared > 0, "%s: live draws were counted" % file)
	var lit := false
	for index in STEPS.size():
		var before: Image = pictures[0][index]
		var after: Image = pictures[1][index]
		var folder := OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
		if not check(before.get_data() == after.get_data(), "%s step %d: the same pixels as one instance per slot" % [file, STEPS[index]]) and not folder.is_empty():
			before.save_png("%s/%s-%d-slots.png" % [folder, file, STEPS[index]])
			after.save_png("%s/%s-%d-live.png" % [folder, file, STEPS[index]])
		lit = lit or not before.get_data() == pictures[0][0].get_data()
	check(lit, file + ": the effect shows in the pictures")


# The indirect counts of every draw of player against its particles and instance rows.
func counts(player: Variant, file: String, step: int) -> int:
	var device := RenderingServer.get_rendering_device()
	var nodes := []
	find(player, nodes)
	var alive := []
	for index in 8:
		var read: Dictionary = player.call("_test_read_gpu_particles", index)
		if int(read.result) != 0:
			break
		var bytes: PackedByteArray = read.state.to_byte_array()
		var live := 0
		for slot in GpuParticles.count(bytes):
			live += 1 if GpuParticles.alive(bytes, slot) else 0
		alive.append(live)
	var drawn := []
	for node in nodes:
		var multimesh: MultiMesh = node.multimesh
		var commands := RenderingServer.multimesh_get_command_buffer_rd_rid(multimesh.get_rid())
		if not check(commands.is_valid(), file + ": the MultiMesh draws indirectly"):
			return 0
		var words := device.buffer_get_data(commands).to_int32_array()
		check(words.size() == multimesh.mesh.get_surface_count() * 5, "%s: one command per surface" % file)
		check(words[0] == multimesh.mesh.surface_get_arrays(0)[Mesh.ARRAY_INDEX].size(), "%s step %d: %d indices for the mesh as it is now" % [file, step, words[0]])
		drawn.append(words[1])
		var rows := RenderingServer.multimesh_get_buffer(multimesh.get_rid())
		for i in mini(multimesh.instance_count, words[1] + 2000):
			var zero := rows[i * 16] == 0.0 and rows[i * 16 + 1] == 0.0 and rows[i * 16 + 2] == 0.0
			if not check(zero == (i >= words[1]), "%s step %d: row %d of %d live" % [file, step, i, words[1]]):
				break
	alive.sort()
	drawn.sort()
	check(alive == drawn, "%s step %d: draws %s instances for %s live particles" % [file, step, drawn, alive])
	print("gpu_live_instances_smoke: %s step %d draws %s of %d slots" % [file, step, drawn, nodes[0].multimesh.instance_count if nodes.size() > 0 else 0])
	return nodes.size()


func two_cameras(front: Camera3D) -> void:
	const FILE := "gpu-children-sorted.lfxp"
	var viewport := SubViewport.new()
	viewport.size = root.size
	viewport.world_3d = root.world_3d
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var back := Camera3D.new()
	viewport.add_child(back)
	back.look_at_from_position(Vector3(1, 1, -9), Vector3(1.5, 1, 0))
	back.make_current()
	await process_frame
	var pictures := []
	for pass_index in 3: # the first warms up, as in compare
		live_draw(pass_index != 1)
		var player: Variant = make_player(FILE, null)
		var shots := []
		for step in range(1, 201):
			if not check(player._advance(1.0 / 60.0) == 0, "%s step %d: %s" % [FILE, step, player.get_gpu_error()]):
				return
			if not step in [3, 40, 200]:
				continue
			await RenderingServer.frame_post_draw
			shots.append([root.get_texture().get_image(), viewport.get_texture().get_image()])
			if pass_index == 2:
				camera_orders(player, [front, back], step)
		if pass_index > 0:
			pictures.append(shots)
		else:
			await create_timer(0.5).timeout
		player.queue_free()
		await process_frame
	for index in pictures[0].size():
		for view in 2:
			check(pictures[0][index][view].get_data() == pictures[1][index][view].get_data(),
				"%s picture %d: camera %d sees the same pixels as one instance per slot" % [FILE, index, view])
	for view in 2:
		check(pictures[1][0][view].get_data() != pictures[1][2][view].get_data(), "%s: camera %d sees the effect" % [FILE, view])
	viewport.queue_free()
	await process_frame


# Every draw has one copy per camera, with one count, and its rows go from far to near for that camera.
func camera_orders(player: Variant, cameras: Array, step: int) -> void:
	var device := RenderingServer.get_rendering_device()
	var nodes := []
	find(player, nodes)
	var counted := [[], []]
	for node in nodes:
		var views := []
		for view in 2:
			if node.layers & cameras[view].cull_mask != 0:
				views.append(view)
		if not check(views.size() == 1, "step %d: a copy shows to one camera (%s)" % [step, views]):
			return
		var view: int = views[0]
		var commands := RenderingServer.multimesh_get_command_buffer_rd_rid(node.multimesh.get_rid())
		if not check(commands.is_valid(), "step %d: camera %d's copy draws indirectly" % [step, view]):
			return
		var live: int = device.buffer_get_data(commands).to_int32_array()[1]
		counted[view].append(live)
		var rows := RenderingServer.multimesh_get_buffer(node.multimesh.get_rid())
		var to_view: Transform3D = cameras[view].global_transform.affine_inverse() * node.global_transform
		var last := INF
		for i in live:
			var depth := -(to_view * Vector3(rows[i * 16 + 3], rows[i * 16 + 7], rows[i * 16 + 11])).z
			if not check(depth <= last + 0.001, "step %d: camera %d draws far to near (row %d of %d: %f after %f)" % [step, view, i, live, depth, last]):
				break
			last = depth
		check(rows[live * 16] == 0.0 and rows[live * 16 + 1] == 0.0, "step %d: nothing past the live rows" % step)
	counted[0].sort()
	counted[1].sort()
	check(counted[0].size() == 3 and counted[0] == counted[1], "step %d: both cameras draw the same live counts: %s" % [step, counted])
	print("gpu_live_instances_smoke: two cameras step %d draw %s" % [step, counted])


func mesh_with_lods() -> void:
	live_draw(true)
	var warnings := Warnings.new()
	OS.add_logger(warnings)
	var small := lod_sphere(12, 6)
	var large := lod_sphere(64, 32)
	if small == null or large == null:
		return
	for step in [[BoxMesh.new(), 0, 0], [small, 1, 0], [large, 1, 1], [large, 1, 1]]:
		var other: Variant = make_player("gpu-model.lfxp", step[0])
		check(int(other.get_statistics().lod_models_drawing_capacity) == step[1], "%s: %d draw counted" % [step[0].resource_name, step[1]])
		check(warnings.lines.size() == step[2], "%s: %d warnings: %s" % [step[0].resource_name, step[2], warnings.lines])
		other.queue_free()
		await process_frame
	OS.remove_logger(warnings)
	check(warnings.lines.size() == 1 and warnings.lines[0].contains("sphere 64"), "the warning names the mesh: %s" % warnings.lines)
	print("gpu_live_instances_smoke: ", warnings.lines)
	var player: Variant = make_player("gpu-model.lfxp", large)
	for step in 20:
		check(player._advance(1.0 / 60.0) == 0, "LOD mesh step %d" % step)
	await process_frame
	var nodes := []
	find(player, nodes)
	check(nodes.size() == 1, "one model draw")
	for node in nodes:
		check(not RenderingServer.multimesh_get_command_buffer_rd_rid(node.multimesh.get_rid()).is_valid(), "a mesh with LODs draws directly")
	player.queue_free()
	await process_frame


func lod_sphere(segments: int, rings: int) -> ArrayMesh:
	var sphere := SphereMesh.new()
	sphere.radial_segments = segments
	sphere.rings = rings
	var importer := ImporterMesh.new()
	importer.add_surface(Mesh.PRIMITIVE_TRIANGLES, sphere.get_mesh_arrays())
	importer.generate_lods(60.0, 25.0, [])
	if not check(importer.get_surface_lod_count(0) > 0, "the sphere with %d segments has LODs" % segments):
		return null
	var mesh := importer.get_mesh()
	mesh.resource_name = "sphere %d" % segments
	return mesh


func find(node: Node, out: Array) -> void:
	for child in node.get_children():
		if child is MultiMeshInstance3D and child.multimesh:
			out.append(child)
		find(child, out)
