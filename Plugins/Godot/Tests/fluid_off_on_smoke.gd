extends "res://fluid_2d_gpu_smoke.gd"

# #549: a fluid that was off begins anew, so nobody on the CPU may get what it was before, as Unreal's
# Libera.Runtime.FluidOffAndOn. "fluid-stop-grid.lfxp" has a Fluid 2D and a Fluid 3D whose grids a Field reads,
# "fluid-stop-points.lfxp" a Fluid 3D whose dense cells World Fields collect; in both the fluids are off on Low. They are
# off for one step only, while downloads of the steps before are still on their way. What the first step after that asks
# for comes two frames later at the earliest, so nothing may come until then. "particles-stop-points.lfxp" and
# "particles-stop-grid.lfxp" are the same for GPU particles that World Fields collect and that a Particle Field gathers; they
# are born once, so the CPU may read nothing of them from the moment they are off. Fixtures: CommentImageSmokeTests
# --world-field-fixtures <dir>. Requires LIBERAFX_GODOT_TEST_HOOKS.

const ROUNDS := 5

var player: Variant


func set_tier(tier: int) -> void:
	ClassDB.class_call_static("LiberaFxQuality", "set_tier", tier)


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	var viewport := make_viewport()
	for item in [["fluid-stop-grid", "deliveries", 2], ["fluid-stop-points", "points", 1], ["particles-stop-points", "points", 1],
			["particles-stop-grid", "grids", 1]]:
		player = load_player(viewport)
		set_tier(2)
		if not check(player._play_package(FileAccess.get_file_as_bytes("res://%s.lfxp" % item[0])) == 0,
				"%s plays: %s" % [item[0], player.get_gpu_error()]):
			return
		player.set_process_internal(false)
		for turn in range(ROUNDS):
			var first := received(item[1])
			if not await step(2, 30):
				return
			var on := received(item[1])
			if not check(on.size() == item[2], "%s: %d fluids are read (%s)" % [item[0], item[2], on]):
				return
			for index in range(on.size()):
				if not check(on[index] > (first[index] if first.size() == on.size() else 0), "%s: it is read back while it is on (%s, %s)" % [item[0], first, on]):
					return
			if not await step(0, 1) or not await step(2, 1):
				return
			var early := received(item[1])
			print("%s, round %d: %s received while on, %s when it was off and on again" % [item[0], turn, on, early])
			if not check(early == on, "%s: nothing of what it was before comes back (%s, then %s)" % [item[0], on, early]):
				return
		player.stop()
		player.queue_free()
	# The Crystal counts itself and the one point of the GPU particles; the reader of the Particle Field is inside them.
	if not await seen(viewport, "particles-stop-points", 1.0) or not await seen(viewport, "particles-stop-grid", 0.0):
		return
	set_tier(-1)
	print("PASS: a Godot fluid that is off and on again gives the CPU nothing old")
	quit(0)


# What a particle of the CPU reads: more than `without` while the GPU particles are on, `without` while they are off and after
# that, as none is born again.
func seen(viewport: Variant, name: String, without: float) -> bool:
	player = load_player(viewport)
	set_tier(2)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://%s.lfxp" % name)) == 0, "%s plays: %s" % [name, player.get_gpu_error()]):
		return false
	player.set_process_internal(false)
	if not await step(2, 30) or not check(cpu_reads(name) > without + 0.01, "%s: the CPU reads the GPU particles (%s)" % [name, cpu_reads(name)]):
		return false
	if not await step(0, 2) or not check(cpu_reads(name) == without, "%s: it reads none while they are off (%s)" % [name, cpu_reads(name)]):
		return false
	for frame in range(20):
		if not await step(2, 1) or not check(cpu_reads(name) == without, "%s: it reads none when they are on again (%s)" % [name, cpu_reads(name)]):
			return false
	player.stop()
	player.queue_free()
	return true


func cpu_reads(name: String) -> float:
	var id := FileAccess.get_file_as_string("res://%s.txt" % name).strip_edges()
	var values: PackedFloat64Array = player.call("_test_read_cpu_particles", id)
	return values[7] if values.size() >= 10 else -1.0


func step(tier: int, frames: int) -> bool:
	set_tier(tier)
	for frame in range(frames):
		if not check(player._advance(1.0 / 60.0) == 0, "Advances: " + str(player.get_gpu_error())):
			return false
		await process_frame
	return true


# What each fluid and each GPU Particle that is read has received so far.
func received(what: String) -> Array:
	var counts := []
	for field: Dictionary in player._test_fluid_fields() + player._test_particle_fields():
		if field.has(what):
			counts.append(int(field[what]))
	return counts
