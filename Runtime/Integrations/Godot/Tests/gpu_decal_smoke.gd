extends SceneTree

# GPU Decal Renderer (#175, docs/site/decal-renderer.md), as Unity's LiberaGpuDecalVerification and Unreal's
# Libera.Runtime.GpuDecal: the GpuDecalSplats sample's 16 GPU particles sit in a row 0.5 m apart and drift along +Z at
# 0.1 m/s; the GPU Decal Renderer's Render Graph rows are read back and placed as RenderingServer decals.
# Checks over 120 frames: rows are read back; once they arrive exactly 16 decals are active (dead slots' zero rows place
# nothing); sorted along the row they are 0.5 m apart on one line, each box 1 x 0.5 x 1 m (X, Y = projection depth, Z;
# the default Size); and the row moves along Z by about 0.1 m/s (the readback lag varies by a few frames).
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>; copy gpu-decal.lfxp next to this script.
# Needs a real RenderingDevice (not headless) and test hooks.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://gpu-decal.lfxp")
	if not check(not bytes.is_empty(), "Fixture exists"):
		return
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var holder := Node3D.new()
	root.add_child(holder)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 5, 10)
	camera.look_at(Vector3.ZERO)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	holder.add_child(player)
	if not check(player.play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
		return
	var first_z := NAN
	var first_time := 0.0
	var elapsed := 0.0
	var longest := 0.0
	var item: Dictionary = {}
	for frame in 120:
		await process_frame
		var delta := root.get_process_delta_time()
		elapsed += delta
		longest = maxf(longest, delta)
		item = player.call("_test_read_gpu_decals", 0)
		if not check(item.get("result", -1) == 0, "GPU decal readback: " + str(item.get("error", ""))):
			return
		if item["active"] == 0:
			continue
		if not check(item["active"] == 16, "Frame %d: 16 decals, not %d" % [frame, item["active"]]):
			return
		var positions: PackedVector3Array = item["positions"]
		var sizes: PackedVector3Array = item["sizes"]
		var xs := []
		for at in positions:
			xs.append(at.x)
		xs.sort()
		for i in 16:
			var at: Vector3 = positions[i]
			if not check(absf(at.y) < 1e-3 and absf(at.z - positions[0].z) < 1e-3, "Decal %d lies on the row: %s" % [i, at]):
				return
			if not check(absf(xs[i] - (i * 0.5 - 3.75)) < 1e-3, "Decal %d is 0.5 m from the next: %s" % [i, xs[i]]):
				return
			if not check(sizes[i].distance_to(Vector3(1, 0.5, 1)) < 1e-3, "Decal %d is 1 x 0.5 x 1 m: %s" % [i, sizes[i]]):
				return
		if is_nan(first_z):
			first_z = positions[0].z
			first_time = elapsed
		else:
			var moved := absf(positions[0].z - first_z)
			var expected := 0.1 * (elapsed - first_time)
			if not check(absf(moved - expected) <= 0.1 * 10.0 * longest + 0.002,
					"The row drifts along Z at 0.1 m/s: moved %f, expected %f" % [moved, expected]):
				return
	print("OBS: queued ", item["queued"], ", received ", item["received"], ", active ", item["active"], ", first z ", first_z)
	if not check(item["received"] > 0 and not is_nan(first_z), "The decal rows are read back and placed"):
		return
	player.stop()
	holder.queue_free()
	camera.queue_free()
	await process_frame
	print("PASS: Godot GPU Decal Renderer places the read-back rows")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
