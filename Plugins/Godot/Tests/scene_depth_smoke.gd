extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Scene Depth (world-layers.md W7c) in Godot, same expectations as Unreal's Libera.Runtime.SceneDepth:
# sixteen GPU particles fall from effect z = 2 under gravity and Collide with the depth of the plane
# z = 0 seen from effect z = 5 (Godot z = -5: the Godot basis flips z), injected through a test hook.
# Fixtures: CommentImageSmokeTests --scene-depth-fixtures <dir>; copy gpu-scene-depth.lfxp next to
# this script. Requires LIBERAFX_GODOT_TEST_HOOKS and a real RenderingDevice (not headless).
# With `-- --capture` the depth comes from the camera instead: a quad at z = 0 seen from Godot
# z = -5 (LiberaSceneDepthEffect, added to the camera automatically).


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://gpu-scene-depth.lfxp")
	if not check(not bytes.is_empty(), "Fixture exists"):
		return
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var holder := Node3D.new()
	root.add_child(holder)
	var capture := OS.get_cmdline_user_args().has("--capture")
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	if capture:
		camera.position = Vector3(0, 0, -5)
		camera.rotation = Vector3(0, PI, 0) # look toward +z
		var quad := MeshInstance3D.new()
		var mesh := QuadMesh.new()
		mesh.size = Vector2(40, 40)
		var material := StandardMaterial3D.new()
		material.cull_mode = BaseMaterial3D.CULL_DISABLED
		mesh.material = material
		quad.mesh = mesh
		root.add_child(quad)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	holder.add_child(player)
	# #224: Play runs the start step, which already reads the scene depth, so the test depth goes in first.
	# Godot world -> view: x = x, y = y, z = 5 + z (the plane z = 0 is 5 in front of the view).
	var depth := PackedFloat32Array()
	depth.resize(64 * 64)
	depth.fill(5.0)
	if not capture and not check(player.call("_test_set_scene_depth", depth, 64, 64,
			PackedFloat64Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 5]), 1.0, 1.0), "Inject the scene depth"):
		return
	if not check(player.play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
		return
	# 1500 ms of 1/60 s frames (the runner's --fixed-fps 60).
	for _frame in 90:
		await process_frame
	if capture:
		print("OBS: captured depth ", player.call("_test_scene_depth_info"))
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return
	var state: PackedFloat32Array = gpu["state"]
	var alive_bytes := state.to_byte_array()
	var alive := 0
	var lowest := 1e9
	var highest := -1e9
	var distances := true
	for index in int(gpu["capacity"]):
		if not GpuParticles.alive(alive_bytes, index):
			continue
		alive += 1
		var gpu_position := GpuParticles.position(alive_bytes, index)
		lowest = minf(lowest, gpu_position.z)
		highest = maxf(highest, gpu_position.z)
		var gpu_color := GpuParticles.color(alive_bytes, index)
		distances = distances and absf(gpu_color.x - gpu_position.z) < 1e-3
		if alive == 1:
			print("OBS: particle z ", gpu_position.z, ", distance ", gpu_color.x, ", inside ", gpu_color.y, ", hit ", gpu_color.z)
	print("OBS: alive ", alive, ", z ", lowest, " .. ", highest)
	if not check(alive == 16, "Every particle is alive"):
		return
	if not check(lowest > 0.0, "No particle fell through the plane"):
		return
	if not check(highest < 1.0, "The particles fell onto the plane"):
		return
	if not check(distances, "Distance is the height above the plane"):
		return
	player.stop()
	print("PASS: Godot Scene Depth collision matches Unreal" + (" (camera capture)" if capture else ""))
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
