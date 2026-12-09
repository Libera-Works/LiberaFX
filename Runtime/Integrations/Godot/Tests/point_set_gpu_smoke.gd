extends SceneTree

# Point Sets on GPU particles (#103), same expectations as Unreal's Libera.Runtime.PointSetGpu:
# 64 GPU particles spawn on the procedural unit Sphere of the Attribute Graph and write
# Color = (Normal, triangle count). Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>;
# copy gpu-point-set.lfxp and gpu-point-set-weighted.lfxp (Point Set Weight: upper half only) next to this script. Needs a real RenderingDevice (not headless).


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	if not await run_fixture("gpu-point-set.lfxp", false):
		return
	if not await run_fixture("gpu-point-set-weighted.lfxp", true):
		return
	print("PASS: Godot GPU Point Sets match Unreal")
	quit(0)


func run_fixture(file: String, weighted: bool) -> bool:
	var bytes := FileAccess.get_file_as_bytes("res://" + file)
	if not check(not bytes.is_empty(), "Fixture exists"):
		return false
	bytes[24] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var holder := Node3D.new()
	root.add_child(holder)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	holder.add_child(player)
	if not check(player.play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
		return false
	var start := Time.get_ticks_msec()
	while Time.get_ticks_msec() - start < 500:
		await process_frame
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return false
	var state: PackedFloat32Array = gpu["state"]
	var state_bytes := state.to_byte_array()
	var alive := 0
	var on_sphere := 0
	var outward := 0
	var triangles := 0
	var lowest := 1e9
	var highest := -1e9
	for index in int(gpu["capacity"]):
		if state_bytes.decode_u32(index * 80 + 68) == 0:
			continue
		alive += 1
		var base := index * 20
		var position := Vector3(state[base], state[base + 1], state[base + 2])
		var normal := Vector3(state[base + 8], state[base + 9], state[base + 10])
		var radius := position.length()
		if radius > 0.95 and radius < 1.001:
			on_sphere += 1
		if absf(normal.length() - 1.0) < 1e-3 and position.dot(normal) > 0.9 * radius:
			outward += 1
		if state[base + 11] > 100:
			triangles += 1
		lowest = minf(lowest, position.y)
		highest = maxf(highest, position.y)
		if alive == 1:
			print("OBS: particle ", position, ", normal ", normal, ", triangles ", state[base + 11])
	print("OBS: alive ", alive, ", on sphere ", on_sphere, ", outward ", outward, ", y ", lowest, " .. ", highest)
	if not check(alive == 64, "Every particle is alive"):
		return false
	if not check(on_sphere == 64, "Every particle lies on the unit Sphere"):
		return false
	if not check(outward == 64, "Every normal is unit length and points outward"):
		return false
	if not check(triangles == 64, "Point Set Info counts the Sphere's triangles"):
		return false
	if weighted:
		# Point Set Weight (Position.y masked at 0.01): only the upper half emits.
		if not check(lowest >= -1e-3 and highest > 0.3, "Weighted particles stay on the upper half"):
			return false
	elif not check(lowest < -0.3 and highest > 0.3, "Particles spread over the Sphere"):
		return false
	player.stop()
	holder.queue_free()
	camera.queue_free()
	await process_frame
	return true


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
