extends SceneTree

# #413 (docs/design/bounds.md, "What the preview measures"): where GPU renderers draw, against their Bounds. The fixtures of
# CommentImageSmokeTests --bounds-fixtures <dir> (RendererBoxTests.WriteFixtures): bounds-draw-sprite and bounds-draw-model draw
# every particle at (7, 0, 0) of the world, bounds-draw-inside at its origin, bounds-draw-ribbon is a trail of moving particles.
# bounds-draw-grows is a flat Procedural Model at (7, 0, 0) that gets 2 m deep in the first second, -grows-cpu the same as a Direct Draw.
# The owner is moved and turned, so its space (that of the Bounds) differs from the world. Checked:
#   - a game (no preview) measures nothing;
#   - each box is around the place where the particles are, in the space of the Bounds, and the preview's message carries it;
#   - the box of a model that grows while it plays grows too, also the one that Godot culls a Direct Draw with (#574);
#   - a new program starts with nothing.
# Needs a real window (GPU particles).
const OWNER_POSITION := Vector3(3, 0, -2)
const OWNER_TURN := PI / 2
var failures := 0
var names: Dictionary
var owner: Node3D
var player: Variant


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, label: String) -> void:
	if condition:
		print("PASS ", label)
	else:
		failures += 1
		push_error("FAIL " + label)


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
	names = JSON.parse_string(FileAccess.get_file_as_string("res://bounds-draw.json"))
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.look_at_from_position(Vector3(3, 3, 30), Vector3(3, 0, 0))
	camera.make_current()
	owner = Node3D.new()
	owner.position = OWNER_POSITION
	owner.rotation = Vector3(0, OWNER_TURN, 0)
	root.add_child(owner)
	player = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)

	await play("sprite", false)
	check(player._get_draw_boxes().is_empty(), "a game measures nothing")
	for name: String in ["sprite", "model", "grows", "inside"]:
		await play(name, true)
		var box := measured(name)
		if box.is_empty():
			continue
		# The Bounds' space: the owner's, with Libera's Z (x, y, -z of Godot).
		var place := owner.global_transform.affine_inverse() * Vector3(0.0 if name == "inside" else 7.0, 0, 0)
		var expected := Vector3(place.x, place.y, -place.z)
		var low := vector(box["min"])
		var high := vector(box["max"])
		var size := high - low
		check(((low + high) / 2).distance_to(expected) < 0.01 and size.length() > 0.01 and size.length() < 4,
				"%s: drawn around %s: %s to %s" % [name, expected, low, high])
		if name == "grows":
			check(maxf(size.x, maxf(size.y, size.z)) > 1.8, "grows: the box is as deep as the model has become: %s" % size)
		var eye := camera.global_position
		var near := (vector(box["near_min"]) + vector(box["near_max"])) / 2
		var seen_from := owner.global_transform.affine_inverse() * eye
		check(near.distance_to(expected - Vector3(seen_from.x, seen_from.y, -seen_from.z)) < 0.01, "%s: and seen from the camera: %s" % [name, near])
	await play("grows-cpu", false, 1)
	var first := cull_box()
	for index in range(59):
		player._advance(1.0 / 60.0)
		await process_frame
	var last := cull_box()
	# A cube around the sphere that holds the model at any turn: 1 x 1 x 0 m has the radius sqrt(0.5), 1 x 1 x 2 m sqrt(1.5). Auto adds the same padding to both.
	var more := 2 * (sqrt(1.5) - sqrt(0.5))
	check(first.x > 1 and absf(last.x - first.x - more) < 0.02, "grows-cpu: the box to cull with grows with the model by %s m: %s to %s" % [more, first, last])
	await play("ribbon", true)
	var ribbon := measured("ribbon")
	if not ribbon.is_empty():
		var size := vector(ribbon["max"]) - vector(ribbon["min"])
		check(size.x > 0.5 and size.y > 0.5 and size.z > 0.5 and size.length() < 100, "ribbon: a box around the trails: %s to %s" % [ribbon["min"], ribbon["max"]])

	var message: Variant = JSON.parse_string(load("res://liberafx_test_preview_link.gd").statistics_message(player, 7))
	check(message is Dictionary and message.get("boxes", []).any(func(item: Dictionary) -> bool:
			return item["renderer"] == names["ribbon"]["renderer"] and item["node"] == names["ribbon"]["node"] and item.size() == 7),
			"the preview's message carries the boxes: %s" % [message])
	player._set_measure_draw_boxes(true)
	check(player._get_draw_boxes().is_empty(), "a new measuring starts with nothing")
	player._set_measure_draw_boxes(false)
	player.stop()
	owner.queue_free()
	if failures == 0:
		print("PASS: draw boxes")
	quit(0 if failures == 0 else 1)


func vector(values: PackedFloat64Array) -> Vector3:
	return Vector3(values[0], values[1], values[2])


# The size of the box that Godot culls the one CPU draw with.
func cull_box() -> Vector3:
	var boxes: Array = player.get_render_stats().get("draw_bounds", [])
	check(boxes.size() == 1, "one draw has a box to cull with: %s" % [boxes])
	return boxes[0].aabb.size if boxes.size() == 1 else Vector3.ZERO


func play(name: String, measure: bool, frames := 60) -> void:
	player._set_measure_draw_boxes(measure)
	if player._play_package(FileAccess.get_file_as_bytes("res://bounds-draw-%s.lfxp" % name)) != 0:
		check(false, name + " plays: " + str(player.get_gpu_error()))
		return
	player.set_process_internal(false)
	for index in range(frames):
		player._advance(1.0 / 60.0)
		await process_frame
	for index in range(200):
		if not measure or arrived(name):
			break
		player._advance(1.0 / 60.0)
		await process_frame


# The numbers come a few frames after the picture, more of them on a loaded machine: a first box may be that of a model that still grows.
func arrived(name: String) -> bool:
	var box := measured(name, false)
	if box.is_empty() or name != "grows":
		return not box.is_empty()
	var size := vector(box["max"]) - vector(box["min"])
	return maxf(size.x, maxf(size.y, size.z)) > 1.8


func measured(name: String, report := true) -> Dictionary:
	for box: Dictionary in player._get_draw_boxes():
		if box["node"] == names[name]["node"] and box["renderer"] == names[name]["renderer"] and not box["camera"]:
			return box
	if report:
		check(false, "%s is measured: %s, %s" % [name, player._get_draw_boxes(), player.get_gpu_error()])
	return {}
