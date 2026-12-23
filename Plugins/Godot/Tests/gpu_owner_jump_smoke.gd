extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #404 Owner Discontinuity (#128) in a GPU particle, same expectations as Unity's LiberaGpuOwnerJumpVerification: the particle
# keeps Color = (jumps so far, Kind, Distance, 1), Velocity = Offset and Position = the point (1, 2, 3) moved by the Delta Matrix.
# The expected values are worked out here from the two transforms; Godot (x, y, z) is effect (x, y, -z). Inside an effect every
# position counts from where the owner stood when it began (docs/site/large-worlds.md), so the Delta Matrix moves such a point.
# A jump comes from report_owner_discontinuity, from report_owner_jump and from a new parent; an ordinary move is none.
# Fixtures: LiberaFx.Tests --emitter-delta-fixtures <dir>; owner-jump.lfxp next to this script. Requires LIBERAFX_GODOT_TEST_HOOKS.

const REATTACH := -1
var player: Variant
var jumps := 0
var begin := Vector3() # the owner's place when the effect began


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://owner-jump.lfxp")
	if not check(not bytes.is_empty(), "owner-jump.lfxp exists"):
		return
	# Root GPU particles need a manually ended root, as in the other package smokes.
	bytes[28] = 0
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 20)
	camera.make_current()
	var holder := Node3D.new()
	holder.transform = Transform3D(Basis(Vector3.UP, 0.3), Vector3(1, 0.5, -1))
	root.add_child(holder)
	begin = holder.position
	player = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play owner-jump: " + player.get_gpu_error()):
		return
	await frames(4)
	if not says("before any jump", 0, Transform3D(), Transform3D()):
		return

	var from := Transform3D(Basis(Vector3(1, 2, 3).normalized(), 0.7), Vector3(2, -1, 4))
	var to := Transform3D(Basis(Vector3(-1, 1, 0.5).normalized(), -1.1), Vector3(-3, 0.5, 1))
	player.report_owner_discontinuity(from, to, 7)
	jumps += 1
	await frames(4)
	if not says("report_owner_discontinuity", 7, from, to):
		return

	# An ordinary move is no jump, and what the last one said stays.
	holder.position += Vector3(0.25, 0, 0)
	await frames(4)
	if not says("an ordinary move", 7, from, to):
		return

	var before: Transform3D = player.global_transform
	holder.transform = Transform3D(Basis(Vector3.RIGHT, 0.9), Vector3(0, 3, -2))
	player.report_owner_jump(3)
	jumps += 1
	await frames(4)
	if not says("report_owner_jump", 3, before, player.global_transform):
		return

	before = player.global_transform
	var other := Node3D.new()
	other.transform = Transform3D(Basis(Vector3.BACK, -0.4), Vector3(-1, 1, 1))
	root.add_child(other)
	player.reparent(other, false)
	jumps += 1
	await frames(4)
	if not says("a new parent", REATTACH, before, player.global_transform):
		return
	print("PASS: Godot GPU particles read Owner Discontinuity: reported, a jump since the last frame, a new parent, no ordinary move")
	quit(0)


func says(label: String, kind: int, from: Transform3D, to: Transform3D) -> bool:
	var read: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(read.get("result", -1) == 0 and player.get_gpu_error() == "", label + ": readback: " + str(read.get("error", "")) + player.get_gpu_error()):
		return false
	var state: PackedByteArray = (read["state"] as PackedFloat32Array).to_byte_array()
	for index in int(read["capacity"]):
		if not GpuParticles.alive(state, index):
			continue
		var color := GpuParticles.color(state, index)
		var offset := GpuParticles.velocity(state, index)
		var moved := GpuParticles.position(state, index)
		var wanted_offset := effect_space(to.origin - from.origin)
		var wanted_moved := effect_space(to * (from.affine_inverse() * (begin + effect_space(Vector3(1, 2, 3)))) - begin)
		print("OBS: ", label, ": color ", color, " offset ", offset, " / ", wanted_offset, " moved ", moved, " / ", wanted_moved)
		return (check(color.x == jumps, "%s: %d jumps, not %s" % [label, jumps, color.x])
			and check(color.y == kind, "%s: kind %d, not %s" % [label, kind, color.y])
			and check(absf(color.z - wanted_offset.length()) < 1e-3, "%s: distance %s, not %s" % [label, wanted_offset.length(), color.z])
			and check((offset - wanted_offset).length() < 1e-3, "%s: offset %s, not %s" % [label, wanted_offset, offset])
			and check((moved - wanted_moved).length() < 1e-3, "%s: the Delta Matrix should move the point to %s, not to %s" % [label, wanted_moved, moved]))
	return check(false, label + ": a GPU particle is alive")


func effect_space(value: Vector3) -> Vector3:
	return Vector3(value.x, value.y, -value.z)


func frames(count: int) -> void:
	for _frame in count:
		await process_frame


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		quit(1)
	return condition
