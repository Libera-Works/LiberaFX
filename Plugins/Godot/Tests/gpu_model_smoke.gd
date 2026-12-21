extends SceneTree

# GPU Model Renderer in Godot: the program's Render Graph runs on the GPU and the shader SDK's
# gpu-model-instances kernel writes each particle slot straight into the model MultiMesh's GPU
# buffer (Transform3D + the colour as custom data); there is no readback in playback. The test reads
# that buffer back and checks: live particles became instances of the bound Cube with the default
# Render Graph's unit axes and scale, finite positions near the emitter and a visible colour; dead
# slots stay all zero. Same contract as Unreal's Libera.Editor.GpuModel.
# Fixture: dotnet run --project Tests -- --gpu-model-fixture <dir>/gpu-model.lfxp (next to this script).
# Needs a RenderingDevice: run windowed (not --headless).


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://gpu-model.lfxp")
	if not check(not bytes.is_empty(), "GPU model fixture exists"):
		return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	if not check(player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", BoxMesh.new()) == 0, "Cube binds"):
		return
	if not check(player.play_package(bytes) == 0, "Play the GPU model package: " + player.get_gpu_error()):
		return
	for frame in 30:
		await process_frame
	var instances: Array = []
	find_multimeshes(player, instances)
	if not check(instances.size() == 1, "One GPU model MultiMesh (found %d)" % instances.size()):
		return
	var multimesh: MultiMesh = instances[0].multimesh
	if not check(multimesh.mesh is BoxMesh and multimesh.use_custom_data and
			multimesh.transform_format == MultiMesh.TRANSFORM_3D, "The MultiMesh draws the Cube with custom data"):
		return
	var data := RenderingServer.multimesh_get_buffer(multimesh.get_rid())
	if not check(data.size() == multimesh.instance_count * 16, "Buffer holds 16 floats per slot (%d)" % data.size()):
		return
	var live := 0
	for i in multimesh.instance_count:
		var o := i * 16
		var zero := true
		for k in 12:
			if data[o + k] != 0.0:
				zero = false
		if zero:
			continue
		live += 1
		# Default Render Graph: unit axes and scale, conjugated by the basis: the identity.
		var basis_ok := absf(data[o] - 1) < 1e-4 and absf(data[o + 5] - 1) < 1e-4 and absf(data[o + 10] - 1) < 1e-4 \
				and absf(data[o + 1]) < 1e-4 and absf(data[o + 2]) < 1e-4 and absf(data[o + 4]) < 1e-4 \
				and absf(data[o + 6]) < 1e-4 and absf(data[o + 8]) < 1e-4 and absf(data[o + 9]) < 1e-4
		var origin := Vector3(data[o + 3], data[o + 7], data[o + 11])
		var color := Color(data[o + 12], data[o + 13], data[o + 14], data[o + 15])
		if not check(basis_ok, "Instance %d has the identity basis" % i) or \
				not check(origin.is_finite() and origin.length() < 100, "Instance %d is near the emitter: %s" % [i, origin]) or \
				not check(color.a > 0 and color.r + color.g + color.b > 0, "Instance %d is coloured: %s" % [i, color]):
			return
	if not check(live > 0 and live < multimesh.instance_count, "Live particles are instances (%d of %d)" % [live, multimesh.instance_count]):
		return
	print("GPU_MODEL_SMOKE_PASS live=%d" % live)
	quit(0)


func find_multimeshes(node: Node, out: Array) -> void:
	for child in node.get_children():
		if child is MultiMeshInstance3D and child.multimesh and child.multimesh.mesh is BoxMesh:
			out.append(child)
		find_multimeshes(child, out)


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("GPU_MODEL_SMOKE_FAIL: " + message)
		quit(1)
	return condition
