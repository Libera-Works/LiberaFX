extends SceneTree

# #274 (docs/design/gpu-children.md): many instances of one Spawnable template that holds a GPU Particle.
# gpu-children.lfxp of CommentImageSmokeTests --draw-order-fixtures <dir> (DrawOrderTests.GpuChildren.cs) starts one
# more instance of "Child" at the position of every firing of the valued signal "Child" (gpu-children-sparse.lfxp: 16,384
# particles a child, about 100 alive). With 1, 4, 16 and 64 children (sparse: 60):
# the compute lists, simulation dispatches and uploads per frame (test hooks) and the wall-clock ms per frame (steady
# state after the 2 s particle life). The milliseconds count only from a run under the measure lock.
const FRAMES := 120
const WARMUP := 150
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED) # wall-clock ms per frame, not the display rate
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(7, 4, 20)
	for file in ["gpu-children.lfxp", "gpu-children-sparse.lfxp"]:
		var bytes := FileAccess.get_file_as_bytes("res://" + file)
		if not check(not bytes.is_empty(), file + " is staged"):
			quit(1)
			return
		var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
		root.add_child(player)
		# 64 children of one template (the defaults hold 32 and 4 MiB a template).
		var profile := FileAccess.open("user://gpu_children_smoke.lfxprofile", FileAccess.WRITE)
		profile.store_string("[limits]\nmaxActivePerTemplate = 64\nmemoryPerTemplateKiB = 262144\n")
		profile.close()
		player.runtime_profile = "user://gpu_children_smoke.lfxprofile"
		if not check(player.play_package(bytes) == 0, file + " plays"):
			quit(1)
			return
		var children := 0
		# Sparse: 60, not 64, children: 64 x 16,384 slots is over Godot's active GPU capacity (1,000,000 particles).
		for count in ([1, 4, 16, 60] if file.contains("sparse") else [1, 4, 16, 64]):
			while children < count:
				# At most 8 new instances a frame (the game's hits arrive over frames, too).
				for burst in mini(8, count - children):
					var fired: int = player.fire_game_signal_at("Child", Vector3(children % 8 * 2.0, 0, -(children / 8) * 2.0))
					check(fired == 0, "Child %d fires (result %d)" % [children, fired])
					children += 1
				await process_frame
			for frame in WARMUP:
				await process_frame
			player.call("_test_gpu_dispatch_counts")
			var start := Time.get_ticks_usec()
			for frame in FRAMES:
				await process_frame
			var ms := (Time.get_ticks_usec() - start) / 1000.0 / FRAMES
			var counts: Dictionary = player.call("_test_gpu_dispatch_counts")
			print("gpu_children_smoke: %s, %d children, per frame %.1f compute lists, %.1f simulation dispatches, %.1f uploads; %.3f ms per frame" %
				[file, count, float(counts.lists) / FRAMES, float(counts.dispatches) / FRAMES, float(counts.uploads) / FRAMES, ms])
			check(int(counts.dispatches) >= count * FRAMES, "%d children simulate on the GPU (%d dispatches)" % [count, int(counts.dispatches)])
		player.queue_free()
		await process_frame
	quit(1 if failures > 0 else 0)
