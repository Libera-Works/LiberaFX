extends SceneTree

# Fluid Field (docs/design/field-kinds.md §7.1) in Godot, as Unreal's Libera.Runtime.FluidField: one effect
# with a Fluid 2D tagged Libera.Ink and a Fluid 3D tagged Libera.Smoke, both read by its own Flow (Collect
# Libera Fluids). Each fluid reduces its coarse grid on the GPU and downloads it a few frames late.
# Fixtures: CommentImageSmokeTests --world-field-fixtures <dir>; copy fluid-fields.lfxp and fluid-field.txt
# next to this script. Requires LIBERAFX_GODOT_TEST_HOOKS.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var parts := FileAccess.get_file_as_string("res://fluid-field.txt").strip_edges().split(" ", false)
	if not check(parts.size() == 3, "One fluid field fixture"):
		return
	var bytes := FileAccess.get_file_as_bytes("res://" + parts[1])
	if not check(not bytes.is_empty(), "Fixture " + parts[1] + " exists"):
		return
	var holder := Node3D.new()
	root.add_child(holder)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 10)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	holder.add_child(player)
	if not check(player.play_package(bytes) == 0, "Play the fluids: " + str(player.get_gpu_error())):
		return
	# Rendered frames deliver the asynchronous grid downloads (2-3 frames late).
	for frame in 40:
		await process_frame
	var fields: Array = player._test_fluid_fields()
	if not check(fields.size() == 2, "Both tagged fluids are Fluid Field sources: " + str(fields)):
		return
	for field: Dictionary in fields:
		print("%s (%s): %d grids read back, newest max speed %.3f m/s" % [field.kind, field.tag, field.deliveries, field.max_speed])
		if not check(int(field.deliveries) > 0, "%s grid arrives for Collect Libera Fluids" % field.kind):
			return
		if not check(float(field.max_speed) > 1e-3, "%s grid carries its flow" % field.kind):
			return
	player.stop()
	print("PASS: Godot Fluid 2D and Fluid 3D grids reach Collect Libera Fluids")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
