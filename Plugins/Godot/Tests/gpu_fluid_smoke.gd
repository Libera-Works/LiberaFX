extends SceneTree

# #455 (docs/design/fluid-fields.md): GPU particles read a fluid by a copy on the GPU. Each fixture has a Fluid 2D and two systems of
# GPU particles, "Near" of the fluid's own effect and "Far" of an effect placed in it; each stands at (3, 0, 0) + the velocity that it
# reads, and a CPU particle at the origin sees how far away that is. In "gpu-only" nothing on the CPU reads the fluid, so no grid may
# come back; in "with-cpu" the particle Leaf reads the same place on the CPU; in "by-wire" Near reads a fire through a wire, and its density and
# temperature too, and both stand at (0, 3, 0) + the velocity; in "pushed" the fluid has no flow of its own, a Fluid 3D pushes it;
# in "flow-map" each effect has a Flow Map Field instead, and the particles stand at (3, 3, 0) + the first texel of its texture.
# Same expectations as Unreal's Libera.Runtime.GpuFluid.
# Fixtures: CommentImageSmokeTests --world-field-fixtures <dir> (gpu-fluid.txt). Requires LIBERAFX_GODOT_TEST_HOOKS.

const FRAMES := 150
const FLOW_MAP := "/Game/FX/T_FlowMapFixture.T_FlowMapFixture"


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 10)
	camera.make_current()
	var lines := FileAccess.get_file_as_string("res://gpu-fluid.txt").strip_edges().split("\n")
	if not check(lines.size() == 5, "Five fixtures of GPU readers"):
		return
	for line in lines:
		var parts := line.strip_edges().split(" ", false)
		var upright := await play(parts, Basis.IDENTITY)
		if upright.is_empty():
			return
		if parts[0] == "flow-map":
			# It lies in the space of the effect and does not follow the owner. (3, 3) + (.5, -.75); a turned texture gives 4.95, 3.54, 4.51.
			print("OBS: flow-map %s" % str(upright))
			for seen: float in [upright.near, upright.far]:
				if not check(absf(seen - Vector2(3.5, 2.25).length()) < 0.02, "The particles read the first texel of the Flow Map: %f" % seen):
					return
			if not check(upright.deliveries == 0, "Nothing is read back when only the GPU reads"):
				return
			continue
		# Turned about an axis that is none of the fluid's: the particles see the same, if the velocity turns too.
		var turned := await play(parts, Basis(Vector3(1, 2, 3).normalized(), 1.1))
		if turned.is_empty():
			return
		print("OBS: %s upright %s turned %s" % [parts[0], str(upright), str(turned)])
		if not check(absf(upright.near - 3) > 0.05, "The GPU particles read a flow"):
			return
		for seen: float in [upright.far, turned.near, turned.far]:
			if not check(absf(seen - upright.near) < 0.02, "The reader of the other effect and the turned fluid agree: %f, %f" % [seen, upright.near]):
				return
		if parts[0] == "with-cpu":
			if not check(upright.deliveries > 0, "The fluid is read back for the CPU reader"):
				return
			var expected: float = (Vector3(3, 0, 0) + upright.leaf).length()
			if not check(absf(upright.near - expected) < 0.02, "GPU and CPU read the same flow: %f, %f" % [upright.near, expected]):
				return
		elif not check(upright.deliveries == 0 and turned.deliveries == 0, "Nothing is read back when only the GPU reads"):
			return
	print("PASS: Godot GPU particles read a fluid without the CPU")
	quit(0)


func play(parts: PackedStringArray, basis: Basis) -> Dictionary:
	var holder := Node3D.new()
	holder.basis = basis
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	var package := FileAccess.get_file_as_bytes("res://" + parts[1])
	if parts[0] == "flow-map":
		if not check(player._play_package(package) != 0 and FLOW_MAP in player.get_gpu_error(), "A Flow Map names the texture that is missing: " + player.get_gpu_error()):
			return {}
		var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBAF)
		for index in 4:
			image.set_pixel(index % 2, index / 2, Color(0.25 if index % 2 else 0.75, 0.875 if index > 1 else 0.125, 0, 1))
		player.set_texture_binding(FLOW_MAP, ImageTexture.create_from_image(image))
	if not check(player._play_package(package) == 0, "Play %s: %s" % [parts[0], player.get_gpu_error()]):
		return {}
	player.set_process_internal(false)
	for frame in FRAMES:
		player._advance(1.0 / 60.0)
		await process_frame
	var near: PackedFloat64Array = player._test_read_cpu_particles(parts[2])
	var far: PackedFloat64Array = player._test_read_cpu_particles(parts[3])
	var fields: Array = player._test_fluid_fields()
	if not check(player.get_gpu_error() == "", "No GPU error: " + player.get_gpu_error()):
		return {}
	if not check(fields.size() == (2 if parts[0] in ["pushed", "flow-map"] else 1) and fields.all(func(field): return int(field.grids) > 0), "The fluid makes its grid on the GPU: " + str(fields)):
		return {}
	if not check(near.size() >= 8 and far.size() >= 8 and near[7] == 1 and far[7] == 1, "Both systems are seen: %s, %s" % [str(near), str(far)]):
		return {}
	var result := {near = near[6], far = far[6], deliveries = fields.reduce(func(sum, field): return sum + int(field.deliveries), 0)}
	if parts.size() > 6:
		var leaf: PackedFloat64Array = player._test_read_cpu_particles(parts[6])
		result.leaf = Vector3(leaf[4], leaf[5], leaf[6])
	player.stop()
	holder.queue_free()
	await process_frame
	return result


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
