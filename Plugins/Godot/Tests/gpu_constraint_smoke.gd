extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Constraint System on GPU particles (#108, #193, docs/design/constraints.md; links from the particle's Topology Graph), same expectations as Unreal's
# Libera.Runtime.GpuConstraints and the managed twin Converter/Gpu.Tests/ConstraintTests.cs. Fixtures:
# CommentImageSmokeTests --gpu-constraint-fixtures <dir>; copy gpu-constraint-rope.lfxp, gpu-constraint-cloth.lfxp
# gpu-constraint-break.lfxp, gpu-constraint-rules.lfxp, gpu-constraint-ball.lfxp and
# gpu-constraint-two.lfxp next to this script. Every particle spawns in one burst (slot = spawn id); the player steps manually at 1/60 s and the particle buffer (simulation = effect space) is read back.
#   rope:  4 strands of 8 along +X (0.1 apart, strands 0.5 apart in Z), the first of each pinned; after 120 steps
#          the pins stay put, the free ends hang below -0.3, links stay within 8% of 0.1 and strands do not join.
#   cloth: 8 x 8 Custom Topology grid in XY, top row pinned; after 120 steps links stay within 12% of 0.1 (the pinned
#          row's vertical links included: every engine spawns on Play, #224).
#   break: 4 pairs, linked from their birth, the second of each pushed +X from step 3; after
#          11 steps the pushed particle is at x = 1.0.
#   rules: a rope of 4 pinned at particle 0 with 4 substeps (links within 8%), and particle 4 without a live link
#          (InvMass 0, drifting +X at 1 m/s, Damping 0.5): after 30 steps its velocity is still (1, 0, 0).
#   ball:  a rope of 8 pinned at particle 0 falls over a Sphere shape at (0.2, -0.3, 0), radius 0.15, Collide radius 0.02:
#          after 120 steps it lies on it (nearest particle 0.17 from the middle) and links stay within 8%.
#   two:   the rope of ball with a second Topology and Constraint below the first, whose Plane shape is a floor at y = -0.4:
#          after 120 steps the end lies on it and links stay within 10%.
# Needs LIBERAFX_GODOT_TEST_HOOKS and a real RenderingDevice (not headless).

const STEP := 1.0 / 60.0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	if not check(RenderingServer.get_rendering_device() != null, "GPU particles need a RenderingDevice"):
		return
	var rope: PackedFloat32Array = await play("gpu-constraint-rope.lfxp", 120, 32)
	if rope.is_empty() or not check_rope(rope):
		return
	var cloth: PackedFloat32Array = await play("gpu-constraint-cloth.lfxp", 120, 64)
	if cloth.is_empty() or not check_cloth(cloth):
		return
	var pairs: PackedFloat32Array = await play("gpu-constraint-break.lfxp", 11, 8)
	if pairs.is_empty() or not check_break(pairs):
		return
	var rules: PackedFloat32Array = await play("gpu-constraint-rules.lfxp", 30, 5)
	if rules.is_empty() or not check_rules(rules):
		return
	var ball: PackedFloat32Array = await play("gpu-constraint-ball.lfxp", 120, 8)
	if ball.is_empty() or not check_ball(ball):
		return
	var two: PackedFloat32Array = await play("gpu-constraint-two.lfxp", 120, 8)
	if two.is_empty() or not check_two(two):
		return
	print("PASS: Godot GPU constraints match Unreal")
	quit(0)


# Plays a fixture for `steps` manual steps and returns the particle state (20 floats a particle);
# empty on failure. The first `count` slots must be alive.
func play(file: String, steps: int, count: int) -> PackedFloat32Array:
	var bytes := FileAccess.get_file_as_bytes("res://" + file)
	if not check(not bytes.is_empty(), "Fixture exists: " + file):
		return PackedFloat32Array()
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var holder := Node3D.new()
	root.add_child(holder)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 5)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play " + file + ": " + player.get_gpu_error()):
		return PackedFloat32Array()
	player.set_process_internal(false)
	for step in steps:
		if not check(player._advance(STEP) == 0, "Step %d of %s: %s" % [step, file, player.get_gpu_error()]):
			return PackedFloat32Array()
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return PackedFloat32Array()
	var state: PackedFloat32Array = gpu["state"]
	var state_bytes := state.to_byte_array()
	if not check(int(gpu["capacity"]) >= count, "%s capacity holds %d particles" % [file, count]):
		return PackedFloat32Array()
	for index in count:
		if not check(GpuParticles.alive(state_bytes, index), "%s particle %d is alive" % [file, index]):
			return PackedFloat32Array()
	player.stop()
	holder.queue_free()
	camera.queue_free()
	await process_frame
	return state


func position(state: PackedFloat32Array, index: int) -> Vector3:
	return GpuParticles.position(state.to_byte_array(), index)


func check_rope(state: PackedFloat32Array) -> bool:
	var worst := 0.0
	for strand in 4:
		var pin := position(state, strand * 8)
		if not check(pin.distance_to(Vector3(0, 0, strand * 0.5)) < 1e-4, "Rope pin %d stays at its spawn position (%s)" % [strand, pin]):
			return false
		var end := position(state, strand * 8 + 7)
		if not check(end.y < -0.3, "Rope end %d hangs (y %f)" % [strand, end.y]):
			return false
		for link in 7:
			var length := position(state, strand * 8 + link).distance_to(position(state, strand * 8 + link + 1))
			worst = maxf(worst, absf(length - 0.1) / 0.1)
	print("OBS: rope worst link error ", worst * 100.0, "%")
	if not check(worst < 0.08, "Rope links stay within 8%% of rest (worst %.2f%%)" % (worst * 100.0)):
		return false
	return check(absf(position(state, 7).z - position(state, 8).z) > 0.4, "Strands do not join")


func check_cloth(state: PackedFloat32Array) -> bool:
	var worst := 0.0
	for index in 64:
		var column := index % 8
		if index < 8 and not check(position(state, index).distance_to(Vector3(column * 0.1, 0, 0)) < 1e-4,
				"Cloth top row %d stays pinned (%s)" % [index, position(state, index)]):
			return false
		if column < 7:
			worst = maxf(worst, absf(position(state, index).distance_to(position(state, index + 1)) - 0.1) / 0.1)
		if index + 8 < 64:
			worst = maxf(worst, absf(position(state, index).distance_to(position(state, index + 8)) - 0.1) / 0.1)
	print("OBS: cloth worst link error ", worst * 100.0, "%")
	return check(worst < 0.12, "Cloth links stay within 12%% of rest (worst %.2f%%)" % (worst * 100.0))


func check_break(state: PackedFloat32Array) -> bool:
	for pair in 4:
		var pin := position(state, pair * 2)
		if not check(pin.distance_to(Vector3(0, 0, pair * 0.5)) < 1e-4, "Break pin %d stays put (%s)" % [pair, pin]):
			return false
		var pushed := position(state, pair * 2 + 1)
		if not check(absf(pushed.x - 1.0) < 1e-3, "Pair %d broke and moved freely (x %f)" % [pair, pushed.x]):
			return false
	return true


func check_rules(state: PackedFloat32Array) -> bool:
	var worst := 0.0
	for link in 3:
		worst = maxf(worst, absf(position(state, link).distance_to(position(state, link + 1)) - 0.1) / 0.1)
	var lone := position(state, 4)
	var velocity := GpuParticles.velocity(state.to_byte_array(), 4)
	print("OBS: rules worst link error ", worst * 100.0, "%, lone particle x ", lone.x, " v ", velocity)
	if not check(position(state, 0).distance_to(Vector3.ZERO) < 1e-4, "Rules pin stays put (%s)" % position(state, 0)):
		return false
	if not check(worst < 0.08, "Substepped rope links stay within 8%% of rest (worst %.2f%%)" % (worst * 100.0)):
		return false
	if not check(absf(velocity.x - 1.0) < 1e-4 and absf(velocity.y) < 1e-6 and absf(velocity.z) < 1e-6,
			"A particle without links keeps its Update velocity (%s)" % velocity):
		return false
	return check(lone.x > 0.45 and lone.x < 0.55, "A particle without links drifts with Update (x %f)" % lone.x)


func check_ball(state: PackedFloat32Array) -> bool:
	var nearest := INF
	var worst := 0.0
	for index in range(1, 8):
		nearest = minf(nearest, position(state, index).distance_to(Vector3(0.2, -0.3, 0)) - 0.17)
		worst = maxf(worst, absf(position(state, index).distance_to(position(state, index - 1)) - 0.1) / 0.1)
	print("OBS: ball nearest ", nearest, ", worst link error ", worst * 100.0, "%, end ", position(state, 7))
	if not check(position(state, 0).distance_to(Vector3.ZERO) < 1e-4, "Ball pin stays put (%s)" % position(state, 0)):
		return false
	if not check(nearest > -1e-3 and nearest < 1e-2, "The rope lies on the ball (nearest %f)" % nearest):
		return false
	return check(worst < 0.08, "Links over the ball stay within 8%% of rest (worst %.2f%%)" % (worst * 100.0))


func check_two(state: PackedFloat32Array) -> bool:
	var lowest := 0.0
	var worst := 0.0
	for index in range(1, 8):
		lowest = minf(lowest, position(state, index).y)
		worst = maxf(worst, absf(position(state, index).distance_to(position(state, index - 1)) - 0.1) / 0.1)
	print("OBS: two lowest ", lowest, ", worst link error ", worst * 100.0, "%, end ", position(state, 7))
	if not check(position(state, 0).distance_to(Vector3.ZERO) < 1e-4, "The pin of two Constraints stays put (%s)" % position(state, 0)):
		return false
	if not check(lowest > -0.4005 and position(state, 7).y < -0.39, "The floor of the lower Constraint holds the end (y %f, lowest %f)" % [position(state, 7).y, lowest]):
		return false
	return check(worst < 0.1, "Links of two Constraints stay within 10%% of rest (worst %.2f%%)" % (worst * 100.0))


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
