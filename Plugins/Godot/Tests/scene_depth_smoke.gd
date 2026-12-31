extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Scene Depth (world-layers.md W7c) in Godot: the depth that LiberaSceneDepthEffect, added to the camera automatically, takes from
# the camera. Sixteen GPU particles fall from effect z = 2 under gravity and Collide with a quad at z = 0 seen from Godot z = -5
# (the Godot basis flips z). Particles that meet a depth given by the test are Tests/Engines/scene_depth.py.
# Then the same with a camera without perspective (#627), which stands beside them, with a step .5 m high where they fall.
# Fixtures: CommentImageSmokeTests --scene-depth-fixtures <dir>; copy gpu-scene-depth.lfxp next to this script.
# Requires LIBERAFX_GODOT_TEST_HOOKS and a real RenderingDevice (not headless).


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
	var camera := Camera3D.new()
	root.add_child(camera)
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
	if not await falls(bytes, holder, 0.0):
		return
	camera.set_orthogonal(12, 0.05, 100)
	camera.position.x = 4
	var step := MeshInstance3D.new()
	var box := BoxMesh.new()
	box.size = Vector3(4, 4, 0.5)
	step.mesh = box
	step.position.z = -0.25
	root.add_child(step)
	for _frame in 5:
		await process_frame
	if not await falls(bytes, holder, 0.5):
		return
	print("PASS: Godot particles collide with the depth of the camera")
	quit(0)


# The particles fall onto the ground at this height.
func falls(bytes: PackedByteArray, holder: Node3D, ground: float) -> bool:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
		return false
	# 1500 ms of 1/60 s frames (the runner's --fixed-fps 60).
	for _frame in 90:
		await process_frame
	print("OBS: captured depth ", player.call("_test_scene_depth_info"))
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return false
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
		distances = distances and absf(gpu_color.x + ground - gpu_position.z) < 1e-3
		if alive == 1:
			print("OBS: particle z ", gpu_position.z, ", distance ", gpu_color.x, ", inside ", gpu_color.y, ", hit ", gpu_color.z)
	print("OBS: alive ", alive, ", z ", lowest, " .. ", highest)
	if not check(alive == 16, "Every particle is alive"):
		return false
	if not check(lowest > ground, "No particle fell through the plane"):
		return false
	if not check(highest < ground + 1.0, "The particles fell onto the plane"):
		return false
	if not check(distances, "Distance is the height above the plane"):
		return false
	player.stop()
	player.queue_free()
	return true


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
