extends SceneTree

# Direct Draw with a CPU Model Renderer: one cube at the Draw Matrix, placed and coloured by the
# model's Render Graph. Fixture: CommentImageSmokeTests --direct-draw-fixture res://direct-model.lfxp model.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var package := FileAccess.get_file_as_bytes("res://direct-model.lfxp")
	if not check(not package.is_empty(), "Direct Draw model fixture is available"):
		return
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	if not check(player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", BoxMesh.new()) == 0, "Cube binds"):
		return
	if not check(player._play_package(package) == 0, "Direct Draw model package loads"):
		return
	player.set_process_internal(false)
	for seconds in [0.0, 0.5, 10.0, 60.0]:
		if not check(player._advance(seconds) == 0, "Direct Draw model advances"):
			return
		var stats: Dictionary = player.get_render_stats()
		if not check(stats.get("cpu_multimesh_batches", 0) == 1 and stats.get("cpu_multimesh_buffer_uploads", 0) > 0 and
				stats.get("cpu_particle_active_records", 0) == stats.get("cpu_multimesh_buffer_uploads", 0),
				"One drawn model after %.1f s: %s" % [seconds, stats]):
			return
	player.stop()
	player.free()
	print("PASS: Godot draws a Direct Draw model for as long as the effect plays")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
