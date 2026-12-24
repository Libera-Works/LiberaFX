extends SceneTree

# #165 bones and sockets as points (docs/design/bones.md), as Unreal's Libera.Runtime.BoneSlot and Unity's
# LiberaBoneSlotVerification: the BulletHell sample, whose particle n follows point n of the slot "Bullets", on two
# characters. One has the hands, the other a foot, a name that is missing, and the other foot; only the list differs.
# Then a bone moves, and the list changes while it plays.
# At the end the rotation and the velocity of a bone and of a node on it, with the numbers that Unreal and Unity have too.
# Then an AnimationPlayer moves the character in Godot's own frames, and every frame is compared with the bone itself.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>; copy bone-slot.lfxp, bone-slot.system.txt, bone-list.lfxp,
# bone-turn.lfxp, bone-axes.lfxp and bone-turn.system.txt next to this script.

const SLOT := "Bullets"
var system := ""


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://bone-slot.lfxp")
	system = FileAccess.get_file_as_string("res://bone-slot.system.txt").strip_edges()
	if not check(not bytes.is_empty() and not system.is_empty(), "Fixtures exist"):
		return
	var one := character(Vector3(1, 2, 3), 90.0)
	var two := character(Vector3(-4, 0, 0.5), -30.0)
	# The only skeleton next to the effect; and the one above it.
	var first: Variant = ClassDB.instantiate("LiberaFxEffect")
	one.get_parent().add_child(first)
	first.position = Vector3(0.1, 0.2, 0.3)
	# The second slot is not in the effect: a warning says so once, with the names it has.
	first.bone_slots = {SLOT: "hand_l, Hand_R", "Bulets": "hand_l"}
	var second: Variant = ClassDB.instantiate("LiberaFxEffect")
	two.add_child(second)
	second.set_bone_slot(SLOT, "foot_l, tail, foot_r")
	for player in [first, second]:
		if not check(player._play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
			return
		if not check(player._advance(0.0) == 0, "Advance"):
			return
	if not (follows(first, 0, bone(one, "hand_l"), "Hands") and follows(first, 1, bone(one, "hand_r"), "Hands")
			and hidden(first, 2) and follows(second, 0, bone(two, "foot_l"), "Feet")
			and follows(second, 2, bone(two, "foot_r"), "Feet") and hidden(second, 3)):
		return

	# The pose of this step.
	one.set_bone_pose_position(0, Vector3(0.3, 2, 0))
	if not check(first._advance(1.0 / 60) == 0, "Advance the raised pose"):
		return
	if not (follows(first, 0, bone(one, "hand_l"), "Raised") and follows(first, 1, bone(one, "hand_r"), "Raised")):
		return

	# Another list while it plays: a pattern, and a node on the skeleton.
	var sword := one.find_child("sword", true, false) as Node3D
	first.set_bone_slot(SLOT, "foot_*, sword")
	if not check(first._advance(2.0 / 60) == 0, "Advance the new list"):
		return
	if not (follows(first, 0, bone(one, "foot_l"), "Changed") and follows(first, 1, bone(one, "foot_r"), "Changed")
			and follows(first, 2, sword.global_position, "Changed")):
		return
	# Two skeletons and none named: no points. Named: its points.
	var between: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(between)
	between.set_bone_slot(SLOT, "hand_l")
	if not check(between._play_package(bytes) == 0 and between._advance(0.0) == 0, "Play between two characters"):
		return
	if not hidden(between, 0):
		return
	between.set_bone_slot(SLOT, "hand_l", between.get_path_to(two))
	if not check(between._advance(1.0 / 60) == 0, "Advance with a skeleton"):
		return
	if not follows(between, 0, bone(two, "hand_l"), "Named skeleton"):
		return
	# An effect that brings its own list, "hand_l, hand_r; foot_l, foot_r", on a node that says nothing. Then the node has a list.
	var own: Variant = ClassDB.instantiate("LiberaFxEffect")
	two.add_child(own)
	if not check(own._play_package(FileAccess.get_file_as_bytes("res://bone-list.lfxp")) == 0 and own._advance(0.0) == 0, "Play the effect's own list"):
		return
	if not (follows(own, 0, bone(two, "hand_l"), "Own list") and follows(own, 3, bone(two, "foot_r"), "Own list") and hidden(own, 4)):
		return
	own.set_bone_slot(SLOT, "foot_r")
	if not check(own._advance(1.0 / 60) == 0, "Advance the node's list"):
		return
	if not (follows(own, 0, bone(two, "foot_r"), "List of the node") and hidden(own, 1)):
		return
	await modifier(first, one)
	system = FileAccess.get_file_as_string("res://bone-turn.system.txt").strip_edges()
	if not turns("res://bone-turn.lfxp", false) or not turns("res://bone-axes.lfxp", true):
		return
	if not await animated("res://bone-turn.lfxp", false) or not await animated("res://bone-axes.lfxp", true):
		return
	for player in [first, second, between, own]:
		player.stop()
	print("PASS: Godot bone slots match Unreal")
	quit(0)


# Particle n is at point n, and then at the offset (right 0.25, up 0.5, forward 1) turned with the point, and a tenth of its
# velocity. Relative: the turn of the bone since its rest pose, for a node on it too. Absolute: the own axes of the bone or node.
func turns(package: String, absolute: bool) -> bool:
	var skeleton := character(Vector3(0, 1, -5), 60.0)
	var hand := skeleton.find_bone("hand_l")
	var rest := Basis.from_euler(Vector3(0.5, 0.7, 0.9))
	skeleton.set_bone_rest(hand, Transform3D(rest, skeleton.get_bone_rest(hand).origin))
	skeleton.set_bone_pose_rotation(hand, rest.get_rotation_quaternion())
	var blade := BoneAttachment3D.new()
	blade.name = "blade"
	skeleton.add_child(blade)
	blade.bone_name = "hand_l"
	var edge := Node3D.new()
	edge.name = "edge"
	edge.rotation_degrees = Vector3(10, 20, 30)
	blade.add_child(edge)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	skeleton.add_child(player)
	player.position = Vector3(0.1, 0.2, 0.3)
	player.set_bone_slot(SLOT, "hand_l, edge")
	if not check(player._play_package(FileAccess.get_file_as_bytes(package)) == 0 and player._advance(0.0) == 0, "Play " + package):
		return false
	var what := "Absolute" if absolute else "Relative"
	var seen := func(relative: Vector3, moved: Vector3) -> bool:
		var bones := [skeleton.global_transform * skeleton.get_bone_global_pose(hand), edge.global_transform]
		for point in 2:
			var added := relative
			if absolute:
				var axes: Vector3 = player.global_basis.inverse() * (bones[point].basis * Vector3(0.25, 0.5, -1))
				added = Vector3(axes.x, axes.y, -axes.z)
			if not follows(player, point, bones[point].origin, what, added + moved):
				return false
		return true
	if not seen.call(Vector3(0.25, 0.5, 1), Vector3.ZERO):
		return false
	# Forward goes to the right. The second step has no velocity any more.
	skeleton.set_bone_pose_rotation(hand, (Basis(Vector3.UP, -PI / 2) * rest).get_rotation_quaternion())
	if not check(player._advance(1.0 / 60) == 0 and player._advance(1.0 / 60) == 0, "Advance the turned pose"):
		return false
	if not seen.call(Vector3(1, 0.5, -0.25), Vector3.ZERO):
		return false
	# The character moves 0.6 m in a sixtieth of a second: 36 metres a second, of which a tenth is seen.
	skeleton.get_parent().position += Vector3(0.6, 0, 0)
	if not check(player._advance(1.0 / 60) == 0, "Advance the moved character"):
		return false
	var way: Vector3 = player.global_basis.inverse() * Vector3(3.6, 0, 0)
	if not seen.call(Vector3(1, 0.5, -0.25), Vector3(way.x, way.y, -way.z)):
		return false
	player.stop()
	return true


# Position, rotation and velocity of the hand, after every frame and in the pose of that very frame. The attachment on the
# hand is printed and not checked: when Godot moves it is Godot's order (docs/design/bones.md, section 5).
func animated(package: String, absolute: bool) -> bool:
	Engine.max_fps = 60
	var skeleton := character(Vector3(0, 1, 5), 60.0)
	skeleton.name = "Skeleton"
	var hand := skeleton.find_bone("hand_l")
	var rest := Basis.from_euler(Vector3(0.5, 0.7, 0.9))
	skeleton.set_bone_rest(hand, Transform3D(rest, skeleton.get_bone_rest(hand).origin))
	var blade := BoneAttachment3D.new()
	blade.name = "blade"
	skeleton.add_child(blade)
	blade.bone_name = "hand_l"
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	skeleton.add_child(player)
	player.position = Vector3(0.1, 0.2, 0.3)
	player.rotation_degrees = Vector3(0, 40, 0)
	player.set_bone_slot(SLOT, "hand_l, blade")
	if not check(player._play_package(FileAccess.get_file_as_bytes(package)) == 0, "Play animated " + package):
		return false
	# After the effect in the tree: without a rule the effect would go first.
	var animator := AnimationPlayer.new()
	skeleton.get_parent().add_child(animator)
	var library := AnimationLibrary.new()
	library.add_animation("wave", wave(String(skeleton.get_parent().get_path_to(skeleton)), rest))
	animator.add_animation_library("", library)
	animator.play("wave")
	var what := ("Absolute" if absolute else "Relative") + ", animated"
	var offset := Vector3(0.25, 0.5, -1)
	var before := Transform3D()
	var delta := 0.0
	var fastest := 0.0
	var sharpest := 0.0
	var attached_same := 0.0
	var attached_late := 0.0
	for frame in 50:
		await process_frame
		# The frame before is over: its pose, its particles and its delta. The next one has not moved anything yet.
		var now := skeleton.global_transform * skeleton.get_bone_global_pose(hand)
		if frame > 5:
			var velocity := (now.origin - before.origin) / delta
			# In the world: the turn of the bone since its rest pose, or its own axes.
			var space := skeleton.global_basis
			var since := space * (skeleton.get_bone_global_pose(hand).basis * rest.inverse()) * space.inverse()
			var turned: Vector3 = now.basis * offset if absolute else since * (player.global_basis * offset)
			var added: Vector3 = player.global_basis.inverse() * (turned + velocity * 0.1)
			if not follows(player, 0, now.origin, what + ", frame %d" % frame, Vector3(added.x, added.y, -added.z)):
				return false
			fastest = maxf(fastest, velocity.length())
			sharpest = maxf(sharpest, rad_to_deg(now.basis.get_rotation_quaternion().angle_to(before.basis.get_rotation_quaternion())))
			if absolute:
				# The blade has the place and the turn of the hand, so its particle tells whose pose it got (without the velocity).
				var got := particle(player, 1)
				var place: Vector3 = player.global_transform * Vector3(got.x, got.y, -got.z)
				attached_same = maxf(attached_same, place.distance_to(now.origin + turned + velocity * 0.1))
				attached_late = maxf(attached_late, place.distance_to(before.origin + before.basis * offset + velocity * 0.1))
		before = now
		delta = root.get_process_delta_time()
	if absolute:
		print("OBS: attachment on an animated bone: largest distance to the pose of this frame ", attached_same,
				" m, of the frame before ", attached_late, " m (its velocity is one frame off then)")
	player.stop()
	return check(fastest > 0.5 and sharpest > 1.0, "The animation moves the hand: %f m/s, %f degrees a frame" % [fastest, sharpest])


# The root sways and the hand on it goes up and down and turns, once a second.
func wave(path: String, rest: Basis) -> Animation:
	var result := Animation.new()
	result.length = 1.0
	result.loop_mode = Animation.LOOP_LINEAR
	var sway := result.add_track(Animation.TYPE_ROTATION_3D)
	result.track_set_path(sway, path + ":root")
	var turn := result.add_track(Animation.TYPE_ROTATION_3D)
	result.track_set_path(turn, path + ":hand_l")
	var lift := result.add_track(Animation.TYPE_POSITION_3D)
	result.track_set_path(lift, path + ":hand_l")
	for key in 5:
		var angle := key * PI / 2
		result.rotation_track_insert_key(sway, key * 0.25, Quaternion(Vector3.UP, 0.6 * sin(angle)))
		result.rotation_track_insert_key(turn, key * 0.25, Quaternion(Vector3.RIGHT, 0.8 * sin(angle)) * rest.get_rotation_quaternion())
		result.position_track_insert_key(lift, key * 0.25, Vector3(-0.5, 1.0 + 0.4 * sin(angle), 0.05))
	return result


# What a SkeletonModifier3D (inverse kinematics) does to a bone, as the effect sees it in Godot's own frames: printed, not
# checked, because it is Godot's order and may change (docs/design/bones.md, section 5).
func modifier(player: Variant, skeleton: Skeleton3D) -> void:
	var lift := Lift.new()
	skeleton.add_child(lift)
	var attachment := BoneAttachment3D.new()
	attachment.name = "attached"
	skeleton.add_child(attachment)
	attachment.bone_name = "hand_l"
	player.set_bone_slot(SLOT, "hand_l, attached")
	for _frame in 5:
		await process_frame
	var bone_point := particle(player, 0)
	var attached_point := particle(player, 1)
	print("OBS: modifier lifts hand_l by 5: bone point y ", bone_point.y, ", attachment point y ", attached_point.y,
			", bone in the script y ", (player.global_transform.affine_inverse() * bone(skeleton, "hand_l")).y,
			", attachment in the script y ", (player.global_transform.affine_inverse() * attachment.global_position).y)


class Lift extends SkeletonModifier3D:
	func _process_modification() -> void:
		var skeleton := get_skeleton()
		var index := skeleton.find_bone("hand_l")
		skeleton.set_bone_pose_position(index, skeleton.get_bone_pose_position(index) + Vector3(0, 5, 0))


func character(place: Vector3, turn: float) -> Skeleton3D:
	var holder := Node3D.new()
	root.add_child(holder)
	holder.position = place
	holder.rotation_degrees = Vector3(0, turn, 0)
	var skeleton := Skeleton3D.new()
	holder.add_child(skeleton)
	var places := {"root": Vector3.ZERO, "hand_l": Vector3(-0.5, 1, 0.05), "hand_r": Vector3(0.5, 1, 0.05),
			"foot_r": Vector3(0.2, 0.01, 0), "foot_l": Vector3(-0.2, 0.01, 0)}
	for name in places:
		var index := skeleton.add_bone(name)
		if index > 0:
			skeleton.set_bone_parent(index, 0)
		skeleton.set_bone_rest(index, Transform3D(Basis(), places[name]))
		skeleton.set_bone_pose_position(index, places[name])
	var hand := Node3D.new()
	hand.name = "holder"
	skeleton.add_child(hand)
	var sword := Node3D.new()
	sword.name = "sword"
	sword.position = Vector3(0.7, 0.8, 0.9)
	hand.add_child(sword)
	return skeleton


func bone(skeleton: Skeleton3D, name: String) -> Vector3:
	return (skeleton.global_transform * skeleton.get_bone_global_pose(skeleton.find_bone(name))).origin


# The particle that follows `point`, in the effect's axes: xyz and its size (0 past the points), or w = -1 without one.
func particle(player: Variant, point: int) -> Vector4:
	var values: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
	for at in range(0, values.size(), 10):
		if int(values[at]) == point + 1:
			return Vector4(values[at + 1], values[at + 2], values[at + 3], values[at + 8])
	return Vector4(0, 0, 0, -1)


func follows(player: Variant, point: int, place: Vector3, what: String, added := Vector3.ZERO) -> bool:
	var got := particle(player, point)
	var local: Vector3 = player.global_transform.affine_inverse() * place
	# Core gives the effect's axes: Z is forward there and back in Godot.
	var expected := Vector3(local.x, local.y, -local.z) + added
	return check(got.w > 0.0 and Vector3(got.x, got.y, got.z).distance_to(expected) < 0.001,
			"%s: point %d is at %s, not %s" % [what, point, expected, got])


func hidden(player: Variant, point: int) -> bool:
	return check(particle(player, point).w == 0.0, "No particle is drawn for point %d" % point)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
