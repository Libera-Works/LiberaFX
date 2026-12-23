extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Spray of a Fluid 3D's water (#399, docs/design/fluid-spray.md): fluid-spray.lfxp pours water into a pool in a box of 2 m; the
# points that its surface throws ("Spray", Event Points) spawn two GPU "Drops" each, which keep the place and the velocity of
# their birth. fluid-spray-still.lfxp is the same pool without the source: no point, from the first frame on.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>. Needs a real RenderingDevice (not headless) and test hooks.

const CAPACITY := 8192
const PER_POINT := 2
const FROM_SPEED := 1.0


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
	if not check(pour["events"] > 50 and pour["births"] == pour["events"] * PER_POINT and pour["dropped"] == 0,
			"Every point spawns two drops, none dropped"):
		return
	if not check(pour["alive"] == pour["births"], "Every drop lives"):
		return
	if not check(pour["outside"] == 0, "Drops start in the box"):
		return
	if not check(pour["slow"] == 0, "Drops start faster than From speed"):
		return
	if not check(pour["places"] == pour["events"], "Every point is at a place of its own"):
		return
	camera.queue_free()
	await process_frame
	print("PASS: Godot makes spray from the water of a Fluid 3D")
	quit(0)


# Plays the effect for 90 frames and sums up its "Drops".
func drops(path: String) -> Dictionary:
	var bytes := FileAccess.get_file_as_bytes(path)
	if not check(not bytes.is_empty(), "Fixture exists: " + path):
		return {}
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
		return {}
	for frame in 90:
		await process_frame
	var state: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(state.get("result", -1) == 0 and state["capacity"] == CAPACITY, "Drops are a GPU system: " + str(player.get_gpu_error())):
		return {}
	var words: PackedByteArray = state["spawn_state"]
	if not check(words.size() == 64, "Drops keep a SpawnState"):
		return {}
	var particles: PackedByteArray = (state["state"] as PackedFloat32Array).to_byte_array()
	var out := {"births": words.decode_u32(12), "takes": words.decode_u32(16), "dropped": words.decode_u32(20),
		"events": words.decode_u32(32), "alive": 0, "outside": 0, "slow": 0, "places": 0}
	var places := {}
	var box := AABB(Vector3.ZERO, Vector3(2, 2, 2)).grow(1e-4)
	for slot in CAPACITY:
		if not GpuParticles.alive(particles, slot):
			continue
		out["alive"] += 1
		var at := GpuParticles.position(particles, slot)
		places[at] = true
		if not box.has_point(at):
			out["outside"] += 1
		if GpuParticles.velocity(particles, slot).length() < FROM_SPEED:
			out["slow"] += 1
	out["places"] = places.size()
	player.stop()
	holder.queue_free()
	await process_frame
	return out


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		quit(1)
	return condition
