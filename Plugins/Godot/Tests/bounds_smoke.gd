extends SceneTree

# Bounds per renderer (docs/design/bounds.md, #133) through compiled packages: the fixtures of
# CommentImageSmokeTests --bounds-fixtures <dir> (BoundsTests.WriteFixtures). The owner sits at (3, 0, -2), turned
# 90 degrees about Y, so a box in the owner's space differs from one in world or draw space.
#   - bounds-cpu-fixed / bounds-direct-fixed / bounds-gpu-fixed: a Fixed box, centre (1, 2, 3), half size (2, 2, 4),
#     padding 0.25 (effect metres, the owner's space). The instance's custom AABB, taken to world, must be that box
#     (converted with the Godot basis, placed by the owner) grown by 0.25 m. The Direct Draw sits at (1, 2, 3) by its
#     Draw Matrix: its box must not follow it. CPU boxes come from get_render_stats().draw_bounds; the GPU box is the
#     draw node's MultiMesh custom AABB.
#   - bounds-cpu-auto: Auto with 2 m padding. The world box shrunk by 2 m must still hold every particle centre, and
#     no more than the particles' reach beyond them.
# Needs a real window (GPU particles).
const OWNER_POSITION := Vector3(3, 0, -2)
const OWNER_TURN := PI / 2
const CENTER := Vector3(1, 2, -3) # (1, 2, 3) in effect space, Godot basis (x, y, -z)
const EXTENT := Vector3(2, 2, 4)
const PADDING := 0.25
const AUTO_PADDING := 2.0
const EPSILON := 0.002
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
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.look_at_from_position(Vector3(0, 4, 20), Vector3.ZERO)
	camera.make_current()
	await fixed("bounds-cpu-fixed", "cpu")
	await fixed("bounds-direct-fixed", "cpu")
	await fixed("bounds-gpu-fixed", "gpu")
	await auto_padding()
	if failures == 0:
		print("PASS: Godot culls each renderer with its package bounds (Fixed box in the owner's space, Auto padding)")
		quit(0)
	else:
		push_error("FAIL: %d bounds checks failed" % failures)
		quit(1)


func check(condition: bool, label: String) -> void:
	if condition:
		print("PASS ", label)
	else:
		failures += 1
		push_error("FAIL " + label)


func play(name: String) -> Dictionary:
	var owner := Node3D.new()
	owner.position = OWNER_POSITION
	owner.rotation = Vector3(0, OWNER_TURN, 0)
	root.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	var bytes := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
	if bytes.is_empty() or player._play_package(bytes) != 0 or not player.is_playing():
		check(false, name + " plays")
		return {}
	player.set_process_internal(false)
	return {"owner": owner, "player": player}


func advance(scene: Dictionary, frames: int) -> void:
	for i in range(frames):
		scene.player._advance(1.0 / 60.0)
		await process_frame


func release(scene: Dictionary) -> void:
	scene.player.stop()
	scene.owner.queue_free()
	await process_frame


func same(a: AABB, b: AABB) -> bool:
	return a.position.distance_to(b.position) < EPSILON and a.end.distance_to(b.end) < EPSILON


# The world boxes Godot culls this scene's draws with.
func world_boxes(scene: Dictionary, kind: String) -> Array:
	var out := []
	if kind == "gpu":
		for node in scene.player.find_children("*", "MultiMeshInstance3D", true, false):
			if node.multimesh:
				out.append(node.global_transform * node.multimesh.custom_aabb)
		return out
	for entry in scene.player.get_render_stats().get("draw_bounds", []):
		if entry.kind == kind:
			out.append(entry.transform * entry.aabb)
	return out


func fixed(name: String, kind: String) -> void:
	var scene := play(name)
	if scene.is_empty():
		return
	var expected: AABB = (scene.owner.global_transform * AABB(CENTER - EXTENT, EXTENT * 2)).grow(PADDING)
	var boxes := []
	for attempt in range(60):
		await advance(scene, 1)
		boxes = world_boxes(scene, kind)
		if not boxes.is_empty() and boxes.all(func(box): return same(box, expected)):
			break
	print("OBS ", name, ": expected ", expected, " got ", boxes)
	check(not boxes.is_empty() and boxes.all(func(box): return same(box, expected)),
			name + ": the instance AABB is the Fixed box in the owner's space, grown by its padding")
	await release(scene)


func auto_padding() -> void:
	var system := FileAccess.get_file_as_string("res://bounds-cpu-system.txt").strip_edges()
	var scene := play("bounds-cpu-auto")
	if scene.is_empty():
		return
	await advance(scene, 30)
	var boxes := world_boxes(scene, "cpu")
	var values: PackedFloat64Array = scene.player.call("_test_read_cpu_particles", system)
	var centres := []
	var reach := 0.0
	# #144 stage 5: particle positions are relative to the instance origin O (Godot coordinates, get_effect_origin).
	var origin_values: PackedFloat64Array = scene.player.get_effect_origin()
	var origin := Vector3(origin_values[0], origin_values[1], origin_values[2]) if origin_values.size() >= 3 else Vector3.ZERO
	for i in range(0, values.size(), 10):
		centres.append(origin + Vector3(values[i + 1], values[i + 2], -values[i + 3])) # Godot basis (x, y, -z)
		reach = maxf(reach, Vector2(values[i + 8], values[i + 9]).length())
	if boxes.size() != 1 or centres.is_empty():
		check(false, "bounds-cpu-auto: one CPU box (%d) and its particles (%d)" % [boxes.size(), centres.size()])
		await release(scene)
		return
	var box: AABB = boxes[0]
	var inner := box.grow(-AUTO_PADDING + EPSILON)
	var spread := AABB(centres[0], Vector3.ZERO)
	for centre in centres:
		spread = spread.expand(centre)
	print("OBS bounds-cpu-auto: box ", box, " particle centres ", spread, " reach ", reach)
	check(centres.all(func(centre): return inner.has_point(centre)),
			"bounds-cpu-auto: the box shrunk by its 2 m padding still holds every particle")
	check(spread.grow(AUTO_PADDING + reach + EPSILON).encloses(box),
			"bounds-cpu-auto: the box is the particles' reach plus 2 m, not more")
	await release(scene)
