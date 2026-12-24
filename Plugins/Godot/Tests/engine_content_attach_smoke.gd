extends SceneTree

# #164 engine content, as Unreal's Libera.Runtime.EngineContent.SocketAttach: attach.lfxp of CommentImageSmokeTests
# --engine-content-fixtures <dir> holds three one-particle systems pinned to (1, 0, 0), (0, 2, 0) and (0, 0, 3) m of
# their owner (Owner Matrix -> Draw Matrix, 2 cm sprites, Auto bounds without padding). The player sits under a
# BoneAttachment3D on the bone "Hand" of a Skeleton3D, so its owner (the nearest Node3D ancestor) is the attachment.
# While it plays, the character moves, turns and has scale 2 and the bone moves and turns. Each pin's CPU draw box must
# be centred on the attachment's global transform applied to its local point (Godot basis: effect (x, y, z) is Godot
# (x, y, -z), 1 unit per metre). Needs a real window.
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	if DisplayServer.get_name() == "headless":
		push_error("FAIL: a real display backend is required")
		quit(1)
		return
	var frames := 0
	var pins := []
	for line in FileAccess.get_file_as_string("res://attach.txt").strip_edges().split("\n"):
		var parts: PackedStringArray = line.strip_edges().split(" ")
		match parts[0]:
			"frames": frames = parts[1].to_int()
			"pin": pins.append(Vector3(parts[1].to_float(), parts[2].to_float(), parts[3].to_float()))
	if frames <= 0 or pins.size() != 3:
		push_error("FAIL: attach.txt names the frames and three pins")
		quit(1)
		return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 3, 15)
	camera.make_current()
	var character := Node3D.new()
	root.add_child(character)
	var skeleton := Skeleton3D.new()
	character.add_child(skeleton)
	var bone := skeleton.add_bone("Hand")
	skeleton.set_bone_rest(bone, Transform3D.IDENTITY)
	var attachment := BoneAttachment3D.new()
	skeleton.add_child(attachment)
	attachment.bone_name = "Hand"
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	attachment.add_child(player)
	var pose := func(frame: int) -> void:
		var t := frame / 60.0
		character.transform = Transform3D(Basis(Vector3.UP, deg_to_rad(30 + 90 * t)).scaled(Vector3.ONE * 2), Vector3(-1 + 3 * t, 0.5, -2))
		skeleton.set_bone_pose_position(bone, Vector3(0, 1 + 0.6 * t, 0.25))
		skeleton.set_bone_pose_rotation(bone, Quaternion.from_euler(Vector3(deg_to_rad(20 + 40 * t), 0, deg_to_rad(10))))
	pose.call(0)
	await process_frame
	var bytes := FileAccess.get_file_as_bytes("res://attach.lfxp")
	if bytes.is_empty() or player._play_package(bytes) != 0 or not player.is_playing():
		push_error("FAIL: attach.lfxp does not play")
		quit(1)
		return
	player.set_process_internal(false)
	for frame in range(1, frames + 1):
		pose.call(frame)
		await process_frame # the skeleton and the attachment take the new pose
		player._advance(1.0 / 60.0)
		await process_frame
	await process_frame
	var placed: Transform3D = attachment.global_transform # the Owner Matrix: the nearest Node3D ancestor
	var bone_global: Transform3D = skeleton.global_transform * skeleton.get_bone_global_pose(bone)
	print("OBS player ", placed, " bone ", bone_global)
	check(placed.origin.distance_to(bone_global.origin) < 1e-4 and placed.basis.is_equal_approx(bone_global.basis),
			"the attachment (the player's owner) sits on the bone")
	check(absf(placed.basis.get_scale().x - 2) < 1e-4, "the owner has the character's scale 2")
	var centres := []
	for entry in player.get_render_stats().get("draw_bounds", []):
		if entry.kind == "cpu":
			centres.append((entry.transform * entry.aabb).get_center())
	check(centres.size() == 3, "three CPU draw boxes (%d)" % centres.size())
	for pin in pins:
		var expected: Vector3 = placed * Vector3(pin.x, pin.y, -pin.z)
		var nearest := INF
		for centre in centres:
			nearest = minf(nearest, centre.distance_to(expected))
		print("OBS pin ", pin, " expected ", expected, " nearest box centre ", nearest, " m away")
		check(nearest < 0.01, "pin %s m is drawn on the bone, turned and scaled with it" % pin)
	player.stop()
	if failures == 0:
		print("PASS: Godot effects on a bone follow it, its rotation and the character's scale every frame")
		quit(0)
	else:
		push_error("FAIL: %d attach checks failed" % failures)
		quit(1)


func check(condition: bool, label: String) -> void:
	if condition:
		print("PASS ", label)
	else:
		failures += 1
		push_error("FAIL " + label)
