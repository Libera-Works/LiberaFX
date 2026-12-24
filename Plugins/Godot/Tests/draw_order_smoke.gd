extends SceneTree

# Draw order (docs/design/sort-order.md, #130) through real packages: the compiler fixtures of
# CommentImageSmokeTests --draw-order-fixtures <dir> (DrawOrderTests.WriteFixtures). Each package is one scope with
# two Direct Draw sprites placed by the Owner Matrix: "Near", a red 1 m quad 1 m in front of the owner (Godot +Z),
# first in the Draw Stack, and "Far", a green 1 m quad 1 m behind the owner, second. Only the draw order puts the
# green quad over the red one; Godot's own distance sort would put red on top. draw-order-front.lfxp is the same
# with Global Order 1 on its Sort Group, drawing blue (Near) and yellow (Far).
#
# Scenarios (each from several cameras): one copy; two copies one behind the other (they must not interleave); the
# farther copy with Global Order 1 (drawn on top of the nearer one). Every second pixel covered by two or more quads
# is compared with the quad the expected order draws last (alpha 1: the last draw covers the others); pixels within
# 2 px of a quad edge are skipped. The views must also tell the expected order from Godot's distance order (and from
# ignoring Global Order), or the pass proves nothing. Needs a real window; LIBERAFX_PIXEL_ARTIFACTS keeps the captures.
const SIZE := Vector2i(320, 240)
# Near and Far colours per package (draw-order-front.lfxp draws blue and yellow, so its copy is told apart).
const COLORS := {"draw-order": [Color(1, 0, 0), Color(0, 1, 0)], "draw-order-front": [Color(0, 0, 1), Color(1, 1, 0)]}
const MIN_SAMPLED := 40
const MIN_DISCRIMINATING := 15
var artifact_dir := ""
var failures := 0
var packages_cache := {}


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	artifact_dir = OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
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
	for name in ["draw-order", "draw-order-front"]:
		packages_cache[name] = FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
		if packages_cache[name].is_empty():
			push_error("FAIL: compiler fixture res://%s.lfxp is missing" % name)
			quit(1)
			return
	var cameras := [
		{"name": "front", "position": Vector3(0, 0.3, 10), "target": Vector3(0, 0, -1.5)},
		{"name": "oblique", "position": Vector3(2.5, 1.5, 10), "target": Vector3(0, 0, -1.5)},
		{"name": "oblique-low", "position": Vector3(-2, -1.2, 10), "target": Vector3(0, 0, -1.5)},
	]
	for view in cameras:
		await scenario("single", [copy("A", "draw-order", Vector3.ZERO, 0)], view, ["distance"])
		var behind := along(view, 0.45, 3.0)
		await scenario("row", [copy("near", "draw-order", Vector3.ZERO, 0), copy("far", "draw-order", behind, 0)],
				view, ["distance"])
		await scenario("global-order", [copy("near", "draw-order", Vector3.ZERO, 0),
				copy("far", "draw-order-front", behind, 1)], view, ["distance", "no_global"])
	if failures == 0:
		print("PASS: Godot draws each scope in its Draw Stack order from the owner's position, copies whole, Global Order in front")
		quit(0)
	else:
		push_error("FAIL: %d draw-order checks failed" % failures)
		quit(1)


# A point `right` to the side of the origin and `back` further from the camera, in the camera's frame.
func along(view: Dictionary, right: float, back: float) -> Vector3:
	var forward: Vector3 = (view.target - view.position).normalized()
	return forward.cross(Vector3.UP).normalized() * right + forward * back


# One effect copy: its owner at base; Near (stack 0) 1 m toward +Z, Far (stack 1) 1 m toward -Z.
func copy(name: String, package: String, base: Vector3, global_order: int) -> Dictionary:
	return {"name": name, "package": package, "base": base, "quads": [
		{"name": name + ".near", "member": 0, "anchor": base, "center": base + Vector3(0, 0, 1), "color": COLORS[package][0],
			"global": global_order},
		{"name": name + ".far", "member": 1, "anchor": base, "center": base + Vector3(0, 0, -1), "color": COLORS[package][1],
			"global": global_order},
	]}


# --- Orders ----------------------------------------------------------------------------------------------------------
# The contract (sort-order.md §2): Global Order ascending, then anchor distance far to near, then the stack order.
func contract_order(quads: Array, camera: Camera3D, use_global := true) -> Array:
	var ordered := quads.duplicate()
	ordered.sort_custom(func(a, b):
		if use_global and a.global != b.global:
			return a.global < b.global
		var da := camera.global_position.distance_to(a.anchor)
		var db := camera.global_position.distance_to(b.anchor)
		if not is_equal_approx(da, db):
			return da > db
		return a.member < b.member)
	return ordered


# Godot's own order without draw order: every quad by its own distance, far to near.
func distance_order(quads: Array, camera: Camera3D) -> Array:
	var ordered := quads.duplicate()
	ordered.sort_custom(func(a, b):
		return camera.global_position.distance_to(a.center) > camera.global_position.distance_to(b.center))
	return ordered


# --- Scene -----------------------------------------------------------------------------------------------------------
func build(copies: Array, view: Dictionary) -> Dictionary:
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	viewport.world_3d.environment = environment
	var camera := Camera3D.new()
	camera.fov = 30.0
	camera.far = 100.0
	viewport.add_child(camera)
	camera.look_at_from_position(view.position, view.target)
	camera.make_current()
	var players := []
	for item in copies:
		var owner := Node3D.new()
		owner.position = item.base
		viewport.add_child(owner)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		owner.add_child(player)
		if player._play_package(packages_cache[item.package]) != 0 or not player.is_playing():
			push_error("FAIL %s: package %s does not play" % [item.name, item.package])
			failures += 1
		player.set_process_internal(false)
		players.append(player)
	return {"viewport": viewport, "camera": camera, "players": players}



func capture(scene: Dictionary) -> Image:
	for i in range(4):
		for player in scene.players:
			player._advance(1.0 / 60.0)
		await process_frame
	await RenderingServer.frame_post_draw
	return load("res://liberafx_test_capture.gd").save(scene.viewport.get_texture().get_image(), "scene-viewport")


func release(scene: Dictionary) -> void:
	for player in scene.players:
		player.stop()
	scene.viewport.queue_free()
	await process_frame


# --- Pixel model -----------------------------------------------------------------------------------------------------
# 1 inside, 0 outside, -1 within 2 px of an edge. The sprites face the camera: their plane is the camera's right/up.
func coverage(camera: Camera3D, quad: Dictionary, pixel: Vector2) -> int:
	var right: Vector3 = camera.global_basis.x * 0.5
	var up: Vector3 = camera.global_basis.y * 0.5
	var corners := []
	for c in [-right - up, right - up, right + up, -right + up]:
		corners.append(camera.unproject_position(quad.center + c))
	var area := 0.0
	for i in range(4):
		area += corners[i].cross(corners[(i + 1) % 4])
	var sign := 1.0 if area > 0.0 else -1.0
	var nearest := INF
	for i in range(4):
		var a: Vector2 = corners[i]
		var b: Vector2 = corners[(i + 1) % 4]
		var edge := b - a
		if edge.length() < 0.001:
			return -1
		nearest = minf(nearest, sign * edge.cross(pixel - a) / edge.length())
	if nearest >= 2.0:
		return 1
	if nearest <= -2.0:
		return 0
	return -1


# The colour of the last quad in `order` that covers the pixel (alpha 1).
func top(order: Array, covered: Dictionary) -> Color:
	var color := Color(0, 0, 0)
	for quad in order:
		if covered.has(quad.name):
			color = quad.color
	return color


func matches(actual: Color, expected: Color) -> bool:
	return absf(actual.r - expected.r) < 0.25 and absf(actual.g - expected.g) < 0.25 and absf(actual.b - expected.b) < 0.25


func scenario(label: String, copies: Array, view: Dictionary, alternatives: Array) -> void:
	var name := label + "." + str(view.name)
	var scene := build(copies, view)
	var image: Image = await capture(scene)
	var camera: Camera3D = scene.camera
	var quads := []
	for item in copies:
		quads.append_array(item.quads)
	var order := contract_order(quads, camera)
	var others := {}
	for key in alternatives:
		others[key] = distance_order(quads, camera) if key == "distance" else contract_order(quads, camera, false)
	var sampled := 0
	var mismatched := 0
	var first := ""
	var discriminating := {}
	for key in others:
		discriminating[key] = 0
	for y in range(1, SIZE.y, 2):
		for x in range(1, SIZE.x, 2):
			var pixel := Vector2(x + 0.5, y + 0.5)
			var covered := {}
			var skip := false
			for quad in quads:
				var c := coverage(camera, quad, pixel)
				if c < 0:
					skip = true
					break
				if c == 1:
					covered[quad.name] = true
			if skip or covered.size() < 2:
				continue
			sampled += 1
			var expected := top(order, covered)
			var actual := image.get_pixel(x, y)
			if not matches(actual, expected):
				mismatched += 1
				if first.is_empty():
					first = "(%d,%d) actual %s expected %s covered %s" % [x, y, actual, expected, covered.keys()]
			for key in others:
				if top(others[key], covered) != expected:
					discriminating[key] += 1
	if not artifact_dir.is_empty():
		image.save_png(artifact_dir.path_join(RenderingServer.get_current_rendering_method() + "." + name + ".png"))
	print("OBS ", name, ": order ", order.map(func(q): return q.name), " sampled ", sampled, " mismatched ", mismatched,
			" discriminating ", discriminating)
	var ok: bool = sampled >= MIN_SAMPLED and mismatched <= sampled / 100
	for key in discriminating:
		if discriminating[key] < MIN_DISCRIMINATING:
			ok = false
			push_error("%s: only %d pixels tell the order from %s" % [name, discriminating[key], key])
	if ok:
		print("PASS ", name)
	else:
		failures += 1
		push_error("FAIL %s: %d of %d pixels differ from the Draw Stack order; first %s" % [name, mismatched, sampled, first])
	await release(scene)
