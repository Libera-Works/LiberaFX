extends "res://fluid_2d_gpu_smoke.gd"

const GpuParticles := preload("res://gpu_particles.generated.gd")


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	var owner := Node3D.new()
	root.add_child(owner)
	var player: Variant = load_player(owner)
	player.set_process_internal(false)
	for mode: String in ["generated-fields", "generated-mask"]:
		if not check(player._play_package(FileAccess.get_file_as_bytes("res://" + mode + ".lfxp")) == 0, mode + " package loads: " + player.get_gpu_error()):
			return
		# The producer plane spans 100 units (fixture sizeScale): the consumer's position (0, -30, 0)
		# samples uv (0.5, 0.2) and velocity is scaled by the plane size.
		for frame in range(120):
			if not check(player._advance(1.0 / 60.0) == 0, mode + " field consumer advances: " + player.get_gpu_error()):
				return
			await process_frame # a frame for each step: see fluid_2d_place_smoke.gd
		var fields: Dictionary = player._test_read_fluid_fields()
		var particles: Dictionary = player._test_read_gpu_particles(0)
		if not check(fields.get("result", -1) == 0 and particles.get("result", -1) == 0, "Test-only field and particle readbacks succeed"):
			return
		var state: PackedByteArray = (particles.state as PackedFloat32Array).to_byte_array()
		if mode == "generated-fields":
			var expected := Vector2(sample(fields.velocity, .5, .2, 0), sample(fields.velocity, .5, .2, 1)) * 100
			var velocity := GpuParticles.velocity(state, 0)
			var actual := Vector2(velocity.x, velocity.y)
			if not check((actual - expected).length() < .02 and absf(velocity.z) < .00001, "Particle samples same-frame raw velocity and applies plane draw scale: " + str([expected, actual])):
				return
			# Color x, y: Field Inside at the particle and 1000 m beside it. Rotation: the F-Curve table at y -30.
			var color := GpuParticles.color(state, 0)
			if not check(color.x == 1 and color.y == 0, "Field Inside is true in the plane and false beside it: " + str(color)):
				return
			if not check(absf(GpuParticles.rotation(state, 0) - .5) < .001, "The F-Curve table gives 0.5 at the particle: " + str(GpuParticles.rotation(state, 0))):
				return
		else:
			var density := sample(fields.dye, .5, .2, 3)
			if not check(GpuParticles.alive(state, 0) == (density > .01), "Particle Alive matches the raw density threshold mask: " + str(density)):
				return
		player.stop()
		if not check(player._play_package(FileAccess.get_file_as_bytes("res://" + mode + ".lfxp")) == 0 and player._advance(0.0) == 0, "Field consumer restarts cleanly"):
			return
		var restarted: Dictionary = player._test_read_gpu_particles(0)
		if not check(not GpuParticles.alive((restarted.state as PackedFloat32Array).to_byte_array(), 0), "Restart clears particle storage"):
			return
		player.stop()
		print("PASS same-scope generated field consumer: ", mode)
	# Local Field: B (spawned by A, spawned by the root) samples the root fluid and A's fluid,
	# found by walking the parent instance ids. A missing producer fails B's spawn.
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://local-field-nested.lfxp")) == 0, "Nested Local Field package loads: " + player.get_gpu_error()):
		return
	for frame in range(30):
		if not check(player._advance(1.0 / 60.0) == 0, "Nested Local Field advances: " + player.get_gpu_error()):
			return
		await process_frame # a frame for each step: see fluid_2d_place_smoke.gd
	var nested: Dictionary = player._test_read_gpu_particles(0)
	if not check(nested.get("result", -1) == 0, "B's GPU particle runs with both ancestor fields: " + str(nested.get("result", -1))):
		return
	player.stop()
	print("PASS local field: grandchild GPU particle samples root and parent fluids")
	quit(0)


func sample(values: PackedFloat32Array, u: float, v: float, lane: int) -> float:
	var x := clampf(u * 24 - .5, 0, 23)
	var y := clampf(v * 40 - .5, 0, 39)
	var x0 := int(floor(x))
	var y0 := int(floor(y))
	var x1 := mini(x0 + 1, 23)
	var y1 := mini(y0 + 1, 39)
	return lerpf(lerpf(values[(y0 * 24 + x0) * 4 + lane], values[(y0 * 24 + x1) * 4 + lane], x - x0), lerpf(values[(y1 * 24 + x0) * 4 + lane], values[(y1 * 24 + x1) * 4 + lane], x - x0), y - y0)
