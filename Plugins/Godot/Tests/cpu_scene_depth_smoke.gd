extends SceneTree

# #175 CPU scene-depth collision in Godot, the same expectations as Unreal's Libera.Runtime.CpuSceneDepth: the
# The sparks of CollideFixtures.SceneDepth burst from 1.2 m and must stay on the floor y = 0 that the scene depth shows.
# Default: the depth image is injected through a test hook (a camera 10 m above, looking down, about 127 degrees).
# Then the same without perspective (#627): the camera stands 10 m above (8, 8) with a view 40 m wide, and a step .5 m high fills the
# quarter where x and z are above 0. The sparks there stay on the step, and those in the opposite quarter on the floor.
# cpu_scene_depth_capture_smoke.gd (or `-- --capture`): the depth comes from the real camera instead: a floor quad seen from 10 m above, read back
# by LiberaSceneDepthEffect's small copy (added to the camera automatically) one or two frames late.
# Fixtures: CommentImageSmokeTests --scene-depth-fixtures <dir> (cpu-scene-depth.lfxp and its .node.txt).
# Requires LIBERAFX_GODOT_TEST_HOOKS and a real RenderingDevice (not headless).


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://cpu-scene-depth.lfxp")
	var system := FileAccess.get_file_as_string("res://cpu-scene-depth.node.txt").strip_edges()
	if not check(not bytes.is_empty() and not system.is_empty(), "Fixtures exist"):
		return
	var capture := wants_capture()
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 10, 0)
	camera.rotation = Vector3(-PI / 2, 0, 0) # look down -y
	camera.fov = 120 # the sparks spread up to about 10 m
	camera.far = 100
	if capture:
		var floor := MeshInstance3D.new()
		var mesh := PlaneMesh.new()
		mesh.size = Vector2(40, 40)
		floor.mesh = mesh
		root.add_child(floor)
	camera.make_current()
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not capture:
		# Libera view axes in Godot coordinates: Right +x, Up -z, Forward -y, at (0, 10, 0).
		var depth := PackedFloat32Array()
		depth.resize(64 * 64)
		depth.fill(10.0)
		var injected: bool = player.call("_test_set_cpu_scene_depth", depth, 64, 64,
			PackedFloat64Array([1, 0, 0, 0, 0, 0, -1, 10, 0, -1, 0, 0, 0, 0, 0, 1]), 0.5, 0.5) # about 127 degrees: +-20 m
		if not check(injected, "Inject the scene depth"):
			return
	else:
		# Let the capture effect run and the first copy come back before the burst.
		for i in range(10):
			await process_frame
	if not check(player._play_package(bytes) == 0, "Play"):
		return
	var lowest := 1e9
	var most := 0
	# 2500 ms of 1/60 s frames (the runner's --fixed-fps 60).
	for _frame in 150:
		await process_frame
		var particles: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
		most = maxi(most, particles.size() / 10)
		for i in range(particles.size() / 10):
			# Only what is on screen collides: a spark that slid out of the view (about +-20 m) may sink.
			if absf(particles[i * 10 + 1]) < 15 and absf(particles[i * 10 + 3]) < 15:
				lowest = minf(lowest, particles[i * 10 + 2])
	print("OBS: %d sparks, lowest y %f (%s)" % [most, lowest, "captured" if capture else "injected"])
	if not check(most == 160, "The burst played"):
		return
	if not check(lowest > 0.018 - (0.03 if capture else 0.0), "No spark fell through the floor the scene depth shows"):
		return
	if not await without_perspective(player, bytes, system, camera, capture):
		return
	if not capture:
		player.call("_test_set_cpu_scene_depth", PackedFloat32Array(), 0, 0, PackedFloat64Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]), 1.0, 1.0)
	print("PASS: Godot CPU particles collide with the scene depth")
	quit(0)


func without_perspective(player: Variant, bytes: PackedByteArray, system: String, camera: Camera3D, capture: bool) -> bool:
	player.stop()
	camera.position = Vector3(8, 10, 8)
	camera.set_orthogonal(40, 0.05, 100)
	if capture:
		var step := MeshInstance3D.new()
		var mesh := BoxMesh.new()
		mesh.size = Vector3(20, 0.5, 20)
		step.mesh = mesh
		step.position = Vector3(10, 0.25, 10)
		root.add_child(step)
		for i in range(10):
			await process_frame
	else:
		var depth := PackedFloat32Array()
		for row in 64:
			for column in 64: # row 0 is the smallest z
				depth.append(9.5 if column * 0.625 - 11.6875 > 0 and row * 0.625 - 11.6875 > 0 else 10.0)
		if not check(player.call("_test_set_cpu_scene_depth", depth, 64, 64,
				PackedFloat64Array([1, 0, 0, 8, 0, 0, -1, 10, 0, -1, 0, 8, 0, 0, 0, 1]), -0.05, -0.05), "Inject the scene depth without perspective"):
			return false
	if not check(player._play_package(bytes) == 0, "Play again"):
		return false
	# The particles are in effect space, whose z is Godot's -z.
	var on_step := 1e9
	var opposite := 1e9
	for _frame in 150:
		await process_frame
		var particles: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
		for i in range(particles.size() / 10):
			if particles[i * 10 + 1] > 1.5 and particles[i * 10 + 3] < -1.5:
				on_step = minf(on_step, particles[i * 10 + 2])
			if particles[i * 10 + 1] < -1.5 and particles[i * 10 + 3] > 1.5:
				opposite = minf(opposite, particles[i * 10 + 2])
	print("OBS: without perspective: on the step %f, in the opposite quarter %f" % [on_step, opposite])
	return check(on_step > 0.488 and on_step < 0.8 and opposite > -0.012 and opposite < 0.3, "Without perspective the sparks rest where the camera sees the ground")


func wants_capture() -> bool:
	return OS.get_cmdline_user_args().has("--capture")


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
