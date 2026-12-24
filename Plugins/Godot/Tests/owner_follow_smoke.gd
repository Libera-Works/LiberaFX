extends SceneTree

# #283 (docs/design/time-determinism.md, "Attached effects"), the same check as Unreal's Libera.Runtime.OwnerFollow and
# Unity's LiberaOwnerFollowVerification. Fixture owner-follow.lfxp (LiberaFx.Tests --fixed-step-fixtures <dir>): a
# 30 Hz effect whose "cpu" sprites draw at Owner Matrix x Translate(0, 2, 0) and whose "gpu" sprites draw at Owner
# Matrix; "world" emits at the owner and draws in the world. The player's parent moves 20 m/s and turns 90 deg/s at
# 144 fps, so most frames run no step. With render interpolation on, the Draw Matrices the renderers read are the
# parent's present pose (times the offset) every frame; with it off they lag behind on the frames without a step. The
# world system's particles are the same either way. Needs LIBERAFX_GODOT_TEST_HOOKS and a real RenderingDevice.

const FPS := 144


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
	var groups := []
	var world_id := ""
	for line in FileAccess.get_file_as_string("res://owner-follow.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 5 and words[0] == "draw":
			groups.append(words.slice(1))
		elif words.size() == 2 and words[0] == "world":
			world_id = words[1]
	if not check(groups.size() == 2 and world_id != "", "owner-follow.txt names the two Draw Matrices and the world system"):
		return
	var bytes := FileAccess.get_file_as_bytes("res://owner-follow.lfxp")
	if not check(not bytes.is_empty(), "owner-follow.lfxp exists"):
		return
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 5)
	camera.make_current()
	var following: Variant = play(bytes, groups, world_id, true)
	if following == null:
		return
	var lagging: Variant = play(bytes, groups, world_id, false)
	if lagging == null:
		return
	print("OBS: interpolating farthest %.6f m; not interpolating farthest %.4f m, %d of %d frames over 5 cm" %
		[following["worst"], lagging["worst"], lagging["lagging"], FPS / 2])
	if not check(following["worst"] < 1e-3, "Interpolating, the attached Draw Matrices are the parent's present pose every frame (1 mm)"):
		return
	if not check(lagging["lagging"] > 0, "Not interpolating, they lag the parent on the frames without a step"):
		return
	if not check(not following["world"].is_empty() and following["world"] == lagging["world"],
			"The simulation is the same either way (the world system's particles, bit for bit)"):
		return
	print("PASS: Godot draws owner-attached Draw Matrices at the owner's present pose between fixed steps")
	quit(0)


func owner_at(t: float) -> Transform3D:
	return Transform3D(Basis(Vector3(0, 0, 1), deg_to_rad(90.0 * t)), Vector3(100 + 20 * t, 50, 3))


# Half a second at 144 fps with the parent moving. Returns {worst, lagging, world: id -> position bits}.
func play(bytes: PackedByteArray, groups: Array, world_id: String, interpolate: bool) -> Variant:
	var holder := Node3D.new()
	root.add_child(holder)
	holder.transform = owner_at(0)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	# Effect space = Godot space (axes x y z, one unit a metre), so the rows compare with the parent directly.
	if not check(player.set_coordinate_basis(1, 2, 3, 1.0) == 0, "identity coordinate basis"):
		return null
	if not check(player.set_render_interpolation(interpolate) == 0, "render interpolation %s" % interpolate):
		return null
	if not check(player._play_package(bytes) == 0, "play owner-follow: %s" % player.get_gpu_error()):
		return null
	player.set_process_internal(false)
	var local := [Vector3(0, 2, 0), Vector3.ZERO]
	var worst := 0.0
	var lagging := 0
	var elapsed := 0.0
	for frame in FPS / 2:
		elapsed += 1.0 / FPS
		holder.transform = owner_at(elapsed)
		if not check(player._advance(1.0 / FPS) == 0, "frame %d: %s" % [frame, player.get_gpu_error()]):
			return null
		var origin: PackedFloat64Array = player.get_effect_origin()
		var at := Vector3(origin[0], origin[1], origin[2])
		var owner := holder.global_transform
		var farthest := 0.0
		for group in groups.size():
			var m := PackedFloat64Array()
			for row in 4:
				var value: PackedFloat64Array = player._read_value(groups[group][row])
				if not check(value.size() >= 4, "read Draw Matrix row %d of group %d" % [row, group]):
					return null
				m.append_array(value.slice(0, 4))
			var drawn_point := Vector3(m[3], m[7], m[11]) + at
			var drawn_x := Vector3(m[0], m[4], m[8])
			var drawn_y := Vector3(m[1], m[5], m[9])
			farthest = max(farthest, drawn_point.distance_to(owner * local[group]))
			farthest = max(farthest, drawn_x.distance_to(owner.basis * Vector3(1, 0, 0)))
			farthest = max(farthest, drawn_y.distance_to(owner.basis * Vector3(0, 1, 0)))
		worst = max(worst, farthest)
		if farthest > 0.05:
			lagging += 1
	# The world system's particles as simulated (interpolation off: the reads give the last step).
	if not check(player.set_render_interpolation(false) == 0, "render interpolation off"):
		return null
	var values: PackedFloat64Array = player.call("_test_read_cpu_particles", world_id)
	var world := {}
	for index in values.size() / 10:
		var position := PackedFloat64Array([values[index * 10 + 1], values[index * 10 + 2], values[index * 10 + 3]])
		world[values[index * 10]] = position.to_byte_array()
	player.stop()
	holder.queue_free()
	return {"worst": worst, "lagging": lagging, "world": world}


func check(condition: bool, message: String) -> bool:
	if condition:
		return true
	push_error("FAIL: " + message)
	print("FAIL: " + message)
	quit(1)
	return false
