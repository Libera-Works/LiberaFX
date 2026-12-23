extends SceneTree

# #175 CPU scene-depth collision in Godot, the same expectations as Unreal's Libera.Runtime.CpuSceneDepth: the
# The sparks of CollideFixtures.SceneDepth burst from 1.2 m and must stay on the floor y = 0 that the scene depth shows.
# Default: the depth image is injected through a test hook (a camera 10 m above, looking down, about 127 degrees).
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
	if not capture:
		player.call("_test_set_cpu_scene_depth", PackedFloat32Array(), 0, 0, PackedFloat64Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]), 1.0, 1.0)
	print("PASS: Godot CPU particles collide with the scene depth")
	quit(0)


func wants_capture() -> bool:
	return OS.get_cmdline_user_args().has("--capture")


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
