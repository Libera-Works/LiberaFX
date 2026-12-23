extends SceneTree

# #404 Particle Field (#120) from GPU particles in Godot, same expectations as Unity's LiberaParticleFieldVerification: a GPU and
# a CPU system hold the same three particles. Godot gathers the GPU's in a compute pass and reads the grid back, Core gathers the
# CPU's. CPU particles read both at the same places (Color = force, influence): density, velocity, and a custom attribute with the
# velocity's values must agree. The owner is moved and turned, so its transform matters too.
# Fixtures: LiberaFx.Tests --world-field-fixtures <dir>; particle-field.lfxp and particle-field.txt next to this script.
# Requires LIBERAFX_GODOT_TEST_HOOKS.

const LIMIT_MSEC := 60000 # only stops a run whose readback never lands


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	var pairs: Array[PackedStringArray] = []
	for line in FileAccess.get_file_as_string("res://particle-field.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 3 and words[0] == "pair":
			pairs.append(words)
	var bytes := FileAccess.get_file_as_bytes("res://particle-field.lfxp")
	if not check(pairs.size() == 3 and not bytes.is_empty(), "The Particle Field fixture exists"):
		return
	# Root GPU particles need a manually ended root, as in the other package smokes.
	bytes[28] = 0
	var holder := Node3D.new()
	holder.transform = Transform3D(Basis(Vector3.UP, 0.4), Vector3(0.3, -0.2, 0.25))
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play particle-field: " + player.get_gpu_error()):
		return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(1, 0, 10)
	camera.make_current()
	# The CPU's fields are there after a frame or two, the GPU's when its first grid with the particles has come back.
	var begin := Time.get_ticks_msec()
	while influence(player, pairs[0][1]) <= 0.0 or influence(player, pairs[0][2]) <= 0.0:
		if not check(player.get_gpu_error() == "", "No GPU error: " + player.get_gpu_error()):
			return
		if not check(Time.get_ticks_msec() - begin < LIMIT_MSEC, "The GPU's grid comes back"):
			return
		await process_frame
	for _frame in 10: # every field, and all of the particles
		await process_frame
	var good := true
	for pair in pairs:
		var gpu: PackedFloat64Array = player.call("_test_read_cpu_particles", pair[1])
		var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", pair[2])
		good = check(gpu.size() == 20 and cpu.size() == 20, "Two particles read each field: %d, %d" % [gpu.size(), cpu.size()]) and good
		if not good:
			return
		for particle in [0, 10]:
			var seen := gpu.slice(particle + 4, particle + 8)
			var wanted := cpu.slice(particle + 4, particle + 8)
			print("OBS: field ", pairs.find(pair), " particle ", int(gpu[particle]), ": GPU ", seen, " CPU ", wanted)
			good = check(gpu[particle] == cpu[particle] and wanted[3] > 0.01, "The CPU's field says something: %s" % [wanted]) and good
			for lane in 4:
				good = check(absf(seen[lane] - wanted[lane]) < 1e-3 * (1.0 + absf(wanted[lane])),
					"field %d, lane %d: GPU %s, CPU %s" % [pairs.find(pair), lane, seen[lane], wanted[lane]]) and good
	if good:
		print("PASS: Godot gathers GPU particles into the same Particle Field as Core gathers CPU particles")
		quit(0)


func influence(player: Variant, system: String) -> float:
	var values: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
	return values[7] if values.size() >= 10 else 0.0


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		quit(1)
	return condition
