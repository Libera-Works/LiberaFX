extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Spray of a Fluid 3D's water (#399, docs/design/fluid-spray.md): fluid-spray.lfxp pours water into a pool in a box of 2 m; the
# points that its surface throws ("Spray", Event Points) spawn two GPU "Drops" each, which keep the place and the velocity of
# their birth. fluid-spray-still.lfxp is the same pool without the source: no point, from the first frame on. The water of
# fluid-spray-stop.lfxp is off on Low.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>. Needs a real RenderingDevice (not headless) and test hooks.

const CAPACITY := 8192
const PER_POINT := 2
const FROM_SPEED := 1.25
# The jet leaves its source at 1.6 m and meets the pool, 0.6 m deep, around the box's middle.
const HIGHEST := 0.85
const WIDEST := 0.4


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(1, 1, 5)
	camera.make_current()
	var still := await drops("res://fluid-spray-still.lfxp")
	if still.is_empty():
		return
	print("OBS: still water: ", still)
	if not check(still["takes"] > 0 and still["events"] == 0 and still["alive"] == 0, "Still water throws nothing"):
		return
	var pour := await drops("res://fluid-spray.lfxp")
	if pour.is_empty():
		return
	print("OBS: poured water: ", pour)
	if not check(pour["events"] > 20 and pour["births"] == pour["events"] * PER_POINT and pour["dropped"] == 0,
			"Every point spawns two drops, none dropped"):
		return
	if not check(pour["alive"] == pour["births"], "Every drop lives"):
		return
	if not check(pour["outside"] == 0, "Drops start in the box"):
		return
	if not check(pour["slow"] == 0, "Drops start faster than From speed"):
		return
	if not check(pour["elsewhere"] == 0, "Drops start where the jet hits the pool, not at its source or its free tip"):
		return
	if not check(pour["down"] == 0, "Drops are thrown up"):
		return
	if not check(pour["places"] == pour["events"], "Every point is at a place of its own"):
		return
	if not check(still["counted"] == 0 and pour["counted"] == 0, "With room for all, the statistics count nothing"):
		return
	var again := await drops("res://fluid-spray.lfxp")
	if again.is_empty():
		return
	if not check(again["bytes"] == pour["bytes"], "A second play throws the same drops, to the bit"):
		return
	# The same water with room for one drop: the rest is not born, and the statistics tell it a few frames later.
	var full := await drops("res://fluid-spray-full.lfxp", 1)
	if full.is_empty():
		return
	print("OBS: no room: ", full)
	if not check(full["dropped"] > 20 and full["counted"] > 0 and full["counted"] <= full["dropped"],
			"The statistics count the drops that had no room"):
		return
	# Water that is switched off throws nothing, and begins anew when it is on again.
	var thrown := await while_off()
	print("OBS: points while on, off and on again: ", thrown)
	if not check(thrown.size() == 3 and thrown[0] > 20 and thrown[1] == thrown[0] and thrown[2] > thrown[1],
			"Water that is off throws no spray"):
		return
	camera.queue_free()
	await process_frame
	print("PASS: Godot makes spray from the water of a Fluid 3D")
	quit(0)


# Plays the effect for 150 frames (2.5 s; the jet meets the pool after about 35) and sums up its "Drops".
func drops(path: String, capacity := CAPACITY) -> Dictionary:
	var bytes := FileAccess.get_file_as_bytes(path)
	if not check(not bytes.is_empty(), "Fixture exists: " + path):
		return {}
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
		return {}
	for frame in 150:
		await process_frame
	var state: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(state.get("result", -1) == 0 and state["capacity"] == capacity, "Drops are a GPU system: " + str(player.get_gpu_error())):
		return {}
	var words: PackedByteArray = state["spawn_state"]
	if not check(words.size() == 64, "Drops keep a SpawnState"):
		return {}
	var particles: PackedByteArray = (state["state"] as PackedFloat32Array).to_byte_array()
	var out := {"births": words.decode_u32(12), "takes": words.decode_u32(16), "dropped": words.decode_u32(20),
		"events": words.decode_u32(32), "alive": 0, "bytes": hash(particles), "outside": 0, "slow": 0, "elsewhere": 0, "down": 0, "highest": 0.0, "places": 0}
	var places := {}
	var box := AABB(Vector3.ZERO, Vector3(2, 2, 2)).grow(1e-4)
	for slot in capacity:
		if not GpuParticles.alive(particles, slot):
			continue
		out["alive"] += 1
		var at := GpuParticles.position(particles, slot)
		places[at] = true
		if not box.has_point(at):
			out["outside"] += 1
		if GpuParticles.velocity(particles, slot).length() < FROM_SPEED:
			out["slow"] += 1
		if at.y > HIGHEST or Vector2(at.x - 1, at.z - 1).length() > WIDEST:
			out["elsewhere"] += 1
		if GpuParticles.velocity(particles, slot).y <= 0:
			out["down"] += 1
		out["highest"] = maxf(out["highest"], at.y)
	out["places"] = places.size()
	out["counted"] = int(player.get_statistics().counters.gpuEventSpawns.value)
	player.stop()
	holder.queue_free()
	await process_frame
	return out


# The points that the drops were born from so far: after 90 frames, after 30 more with the water off, and after 90 more with it on.
func while_off() -> Array:
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	var out := []
	ClassDB.class_call_static("LiberaFxQuality", "set_tier", 2)
	if player._play_package(FileAccess.get_file_as_bytes("res://fluid-spray-stop.lfxp")) == 0:
		for part in [[2, 90], [0, 30], [2, 90]]:
			ClassDB.class_call_static("LiberaFxQuality", "set_tier", part[0])
			for frame in part[1]:
				await process_frame
			var state: Dictionary = player.call("_test_read_gpu_particles", 0)
			if state.get("result", -1) == 0:
				out.append((state["spawn_state"] as PackedByteArray).decode_u32(32))
	ClassDB.class_call_static("LiberaFxQuality", "set_tier", -1)
	player.stop()
	holder.queue_free()
	await process_frame
	return out


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		quit(1)
	return condition
