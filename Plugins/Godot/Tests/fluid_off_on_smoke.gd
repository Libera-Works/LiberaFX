extends "res://fluid_2d_gpu_smoke.gd"

# #549: a fluid that was off begins anew, so nobody on the CPU may get what it was before, as Unreal's
# Libera.Runtime.FluidOffAndOn. "fluid-stop-grid.lfxp" has a Fluid 2D and a Fluid 3D whose grids a Field reads,
# "fluid-stop-points.lfxp" a Fluid 3D whose dense cells World Fields collect; in both the fluids are off on Low. They are
# off for one step only, while downloads of the steps before are still on their way. What the first step after that asks
# for comes two frames later at the earliest, so nothing may come until then. "particles-stop-points.lfxp" and
# "particles-stop-grid.lfxp" are the same for GPU particles that World Fields collect and that a Particle Field gathers; they
# are born once, so the CPU may read nothing of them from the moment they are off. "particles-stop-sets.lfxp" is
# the same for the Point Sets that they publish. Fixtures: CommentImageSmokeTests --world-field-fixtures <dir>. Requires LIBERAFX_GODOT_TEST_HOOKS.

const GpuParticles := preload("res://gpu_particles.generated.gd")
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
	if not await paused(viewport, "fluid-stop-grid", "deliveries") or not await paused(viewport, "fluid-stop-points", "points"):
		return
	if not await late(viewport):
		return
	if not await placed(viewport, 2) or not await placed(viewport, 0) or not await growing(viewport):
		return
	# The Crystal counts itself and the one point of the GPU particles; the reader of the Particle Field is inside them.
	if not await seen(viewport, "particles-stop-points", 1.0) or not await seen(viewport, "particles-stop-grid", 0.0):
		return
	var briefly: bool = await sets(viewport, 1)
	var longer: bool = await sets(viewport, 10)
	if not check(briefly and longer, "particles-stop-sets: nothing of what it was before comes back"):
		return
	set_tier(-1)
	print("PASS: a Godot fluid that is off and on again gives the CPU nothing old")
	quit(0)


# While no time passes, a fluid asks for nothing: only what was on its way arrives.
func paused(viewport: Variant, name: String, what: String) -> bool:
	player = load_player(viewport)
	set_tier(2)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://%s.lfxp" % name)) == 0, "%s plays: %s" % [name, player.get_gpu_error()]):
		return false
	player.set_process_internal(false)
	if not await step(2, 30) or not await step(2, 5, 0.0):
		return false
	var before := received(what)
	if not await step(2, 10, 0.0):
		return false
	var after := received(what)
	if not await step(2, 30):
		return false
	var again := received(what)
	print("%s: %s received before, %s after a pause, %s later" % [name, before, after, again])
	player.stop()
	player.queue_free()
	if not check(after == before and not before.is_empty(), "%s: nothing is read back while the effect is paused" % name):
		return false
	for index in range(again.size()):
		if not check(again[index] > after[index], "%s: it goes on after the pause" % name):
			return false
	return true


# A fluid that is born between two frames steps the rest of its first frame, not all of it.
func late(viewport: Variant) -> bool:
	player = load_player(viewport)
	set_tier(2)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://fluid-late.lfxp")) == 0, "fluid-late plays: %s" % player.get_gpu_error()):
		return false
	player.set_process_internal(false)
	if not await step(2, 20):
		return false
	var times: Array = player._test_fluid_times()
	print("fluid-late: the fluids have simulated %s s" % [times])
	player.stop()
	player.queue_free()
	return check(times.size() == 2 and times.all(func(time: float) -> bool: return absf(time - (20.0 / 60.0 - 0.108)) < 0.001),
		"fluid-late: they simulate from their birth on (%s)" % [times])


# #574: Inside in the first steps, before any grid came back, and on Low without one: 1 in each fluid, 0 at the origin. The
# first step takes no time.
func placed(viewport: Variant, tier: int) -> bool:
	const NAME := "fluid-placed"
	player = load_player(viewport)
	set_tier(tier)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://%s.lfxp" % NAME)) == 0, "%s plays: %s" % [NAME, player.get_gpu_error()]):
		return false
	player.set_process_internal(false)
	var readers := FileAccess.get_file_as_string("res://%s.txt" % NAME).strip_edges().split(" ")
	for frame in range(6):
		if not await step(tier, 1, 0.0 if frame == 0 else 1.0 / 60.0):
			return false
		if frame == 0:
			continue
		var inside := []
		for reader in readers:
			var values: PackedFloat64Array = player.call("_test_read_cpu_particles", reader)
			inside.append(values[7] if values.size() >= 10 else -1.0)
		print("%s, tier %d, step %d: inside %s" % [NAME, tier, frame, inside])
		if not check(inside == [1.0, 1.0, 0.0], "%s: step %d on tier %d finds the flat fluid, the volume, and nothing at the origin (%s)" % [NAME, frame, tier, inside]):
			return false
	player.stop()
	player.queue_free()
	return true


# #590: a Fluid 3D with the size of its owner, which grows from scale 0, shrinks to 0 and grows again. The effect goes on, and so does the fluid.
func growing(viewport: Variant) -> bool:
	const NAME := "fluid-growing"
	player = load_player(viewport)
	set_tier(2)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://%s.lfxp" % NAME)) == 0, "%s plays: %s" % [NAME, player.get_gpu_error()]):
		return false
	player.set_process_internal(false)
	for frame in range(1, 94):
		# 0 until 0.25 s, 1 around 0.5 s, 0 from 0.75 to 1.25 s, 1 around 1.5 s.
		player.transform.basis = Basis.from_scale(Vector3.ONE * clampf(-4.0 * cos(TAU * frame / 60.0), 0.0, 1.0))
		if not await step(2, 1):
			return false
		if frame not in [12, 33, 63, 93]: # 0.2, 0.55, 1.05 and 1.55 s
			continue
		var inside := cpu_reads(NAME)
		var times: Array = player._test_fluid_times()
		print("%s, step %d: inside %s, simulated %s s" % [NAME, frame, inside, times])
		if not check(inside == (1.0 if frame in [33, 93] else 0.0), "%s: a Field finds the fluid only while it has a volume (step %d: %s)" % [NAME, frame, inside]):
			return false
		if not check(times.size() == 1 and absf(times[0] - frame / 60.0) < 0.001, "%s: the fluid is simulated on while it has none (step %d: %s)" % [NAME, frame, times]):
			return false
	player.stop()
	player.queue_free()
	return true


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


# The points, the lines and the events that GPU particles publish as Point Sets, as a particle of the CPU and one of the GPU
# count them: 16 of each while they are on, none from the moment they are off (the CPU: one frame later).
func sets(viewport: Variant, frames: int) -> bool:
	const NAME := "particles-stop-sets"
	player = load_player(viewport)
	set_tier(2)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://%s.lfxp" % NAME)) == 0, "%s plays: %s" % [NAME, player.get_gpu_error()]):
		return false
	player.set_process_internal(false)
	if not await step(2, 30):
		return false
	var before := set_counts(NAME)
	if not await step(2, 1): # asks for the download that is late
		return false
	var off: Array[String] = []
	var on: Array[String] = []
	var gone := true
	for frame in range(frames + 20):
		if not await step(0 if frame < frames else 2, 1):
			return false
		var counts := set_counts(NAME)
		(off if frame < frames else on).append(counts)
		gone = gone and (counts.ends_with("/ 0 0 0") if frame == 0 else counts == "0 0 0 / 0 0 0")
	print("%s, the points, lines and events of the CPU / the GPU: on %s; off %s; on again %s" % [NAME, before, ", ".join(off), ", ".join(on)])
	player.stop()
	player.queue_free()
	return check(before == "16 16 16 / 16 16 16", "%s: all are read while they are on (%s)" % [NAME, before]) and gone


func set_counts(name: String) -> String:
	var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", FileAccess.get_file_as_string("res://%s.txt" % name).strip_edges())
	for index in 2:
		var gpu: Dictionary = player.call("_test_read_gpu_particles", index)
		if gpu.get("result", -1) == 0 and gpu["capacity"] == 1 and cpu.size() >= 10:
			var color := GpuParticles.color(gpu["state"].to_byte_array(), 0)
			return "%d %d %d / %d %d %d" % [cpu[4], cpu[5], cpu[6], color.x, color.y, color.z]
	return "not read"


func step(tier: int, frames: int, delta := 1.0 / 60.0) -> bool:
	set_tier(tier)
	for frame in range(frames):
		if not check(player._advance(delta) == 0, "Advances: " + str(player.get_gpu_error())):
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
