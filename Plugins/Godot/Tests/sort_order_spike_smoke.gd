extends SceneTree

# Draw order spike (docs/design/sort-order.md §2, §5; #130). Pure Godot API, no Libera package: each "effect" is
# drawn the way Libera's CPU sprite path draws (LiberaFxGodotRenderables.cpp makeCpuBatch: a RenderingServer
# instance whose base is a MultiMesh of one quad, an unshaded cull_disabled depth_draw_never blend_mix material).
# An effect copy is a Sort Group of two members: "smoke" (red, member 0) and "sparks" (green, member 1). The sparks
# quad sits 0.3 BEHIND the smoke, so only the sort key can put it in front.
#
# Mechanism under test (Godot alpha list: priority first, then distance, far to near):
#   every member's instance transform origin = the group anchor (geometry placed by the MultiMesh element transform
#   relative to it), RenderingServer.instance_set_pivot_data(instance, member * EPS, false)
#   (= VisualInstance3D.sorting_offset / sorting_use_aabb_center = false), Global Order = material render_priority.
#
# Every scenario renders into a SubViewport and compares each sampled pixel with the colour the expected draw order
# composites (quads projected with Camera3D.unproject_position; pixels within 2 px of a quad edge are skipped).
# Controls render the same scene with other sort setups and must match Godot's predicted (wrong) order, which proves
# the pixels discriminate. Needs a real window; LIBERAFX_PIXEL_ARTIFACTS keeps the captures.
const SIZE := Vector2i(320, 240)
const EPS := 0.001
const ALPHA := 0.5
const SMOKE := Color(1, 0, 0)
const SPARKS := Color(0, 1, 0)
const TOLERANCE := 0.07
const MIN_SAMPLED := 40
# Samples (every second pixel in x and y) whose expected colour differs from an alternative order's.
const MIN_DISCRIMINATING := 15
const SHADER := """shader_type spatial;
render_mode unshaded, cull_disabled, shadows_disabled, depth_draw_never, blend_mix;
uniform vec4 tint;
void fragment() {
	ALBEDO = tint.rgb;
	ALPHA = tint.a;
}
"""
var artifact_dir := ""
var failures := 0
var shader: Shader


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	artifact_dir = OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
	if DisplayServer.get_name() == "headless":
		push_error("A real display backend is required")
		quit(1)
		return
	print("OBS Godot ", Engine.get_version_info().string, " renderer ", RenderingServer.get_current_rendering_method(),
			" driver ", RenderingServer.get_current_rendering_driver_name())
	shader = Shader.new()
	shader.code = SHADER

	var front := {"name": "front", "position": Vector3(0, 0.6, 10), "target": Vector3(0.3, 0.6, -0.5)}
	var oblique := {"name": "oblique", "position": Vector3(6, 4, 8), "target": Vector3(0.3, 0.6, -0.5)}
	var oblique_low := {"name": "oblique-low", "position": Vector3(-5, -2, 9), "target": Vector3(0.3, 0.6, -0.5)}
	var ortho := {"name": "ortho", "position": Vector3(2, 1.6, 10), "target": Vector3(0.3, 0.6, -0.5), "ortho": true}
	var cameras := [front, oblique, oblique_low, ortho]

	for camera in cameras:
		var single := copy("A", Vector3.ZERO, 0, camera)
		var side := copy("L", along(camera, -1.2, 0.0), 0, camera) + copy("R", along(camera, 1.2, 0.0), 0, camera)
		var row := copy("near", Vector3.ZERO, 0, camera) + copy("far", along(camera, 0.8, 1.5), 0, camera)
		var row_close := copy("near", Vector3.ZERO, 0, camera) + copy("far", along(camera, 0.8, 0.02), 0, camera)
		var row_priority := copy("near", Vector3.ZERO, 0, camera) + copy("far", along(camera, 0.8, 1.5), 1, camera)
		# Checks 1-3: the mechanism.
		await scenario("check1-single", single, "shared", camera, ["default"])
		await scenario("check1-side-by-side", side, "shared", camera, ["default"])
		await scenario("check2-row", row, "shared", camera, ["member_priority"])
		await scenario("check2-row-20eps", row_close, "shared", camera, ["member_priority"])
		await scenario("check3-global-order", row_priority, "shared", camera, ["no_global"])
		# Controls (perspective): the pixels tell the orders apart, and the wrong setups really fail.
		if not camera.get("ortho", false):
			await control("control-aabb-center", single, "default", camera)
			await control("control-origin-at-geometry", single, "own_origin", camera)
			await control("control-member-priority", row, "member_priority", camera)
	# Check 4: culling uses the true bounds, not the sort point.
	await culling(front)

	if failures == 0:
		print("PASS: Godot keeps the stack order inside a Sort Group with a shared sort point and sorting offsets")
		quit(0)
	else:
		push_error("FAIL: %d sort-order checks failed" % failures)
		quit(1)


# A point `right` to the side of the origin and `back` further from the camera, in the camera's frame, so every
# camera sees the same layout.
func along(view: Dictionary, right: float, back: float) -> Vector3:
	var forward: Vector3 = (view.target - view.position).normalized()
	return forward.cross(Vector3.UP).normalized() * right + forward * back


# One Sort Group: the anchor is the copy's base; the geometry sits 0.6 above it, the sparks 0.3 further from the camera.
func copy(name: String, base: Vector3, global_order: int, view: Dictionary) -> Array:
	var back: Vector3 = (view.target - view.position).normalized() * 0.3
	return [
		{"name": name + ".smoke", "group": name, "member": 0, "anchor": base, "center": base + Vector3(0, 0.6, 0),
			"size": 1.6, "color": SMOKE, "global": global_order},
		{"name": name + ".sparks", "group": name, "member": 1, "anchor": base, "center": base + Vector3(0, 0.6, 0) + back,
			"size": 0.7, "color": SPARKS, "global": global_order},
	]


# --- Sort setups -------------------------------------------------------------------------------------------------
# shared:          origin = anchor, offset = member * EPS, origin sorting, priority = Global Order (the mechanism)
# default:         origin = anchor, Godot defaults (AABB centre sorting, offset 0)
# own_origin:      origin = the quad's own position (geometry not re-expressed relative to the anchor), offsets as shared
# member_priority: origin = anchor, origin sorting, offset 0, priority = member index (local order mapped on priority)
# no_global:       shared, but Global Order ignored (prediction only)
func origin_of(quad: Dictionary, mode: String) -> Vector3:
	return quad.center if mode == "own_origin" else quad.anchor


func sort_point(quad: Dictionary, mode: String) -> Vector3:
	return quad.center if mode == "default" or mode == "own_origin" else quad.anchor


func offset_of(quad: Dictionary, mode: String) -> float:
	return quad.member * EPS if mode == "shared" or mode == "own_origin" or mode == "no_global" else 0.0


func priority_of(quad: Dictionary, mode: String) -> int:
	if mode == "member_priority":
		return quad.member
	if mode == "no_global":
		return 0
	return quad.global


# Godot's alpha order (render_forward_clustered.cpp _fill_render_list / SortByReverseDepthAndPriority): priority
# ascending, then depth descending; depth = distance(camera, point) - offset (perspective) or distance from the near
# plane (orthographic). With AABB-centre sorting the point is the AABB centre (perspective only here).
func predicted_order(quads: Array, mode: String, camera: Camera3D) -> Array:
	var keyed := []
	for quad in quads:
		keyed.append({"quad": quad, "priority": priority_of(quad, mode),
				"depth": view_depth(camera, sort_point(quad, mode)) - offset_of(quad, mode)})
	keyed.sort_custom(func(a, b): return a.priority < b.priority if a.priority != b.priority else a.depth > b.depth)
	return keyed.map(func(k): return k.quad)


# The Libera contract (§2): groups by Global Order, then by anchor distance far to near; members in stack order.
func contract_order(quads: Array, camera: Camera3D) -> Array:
	var ordered := quads.duplicate()
	ordered.sort_custom(func(a, b):
		if a.global != b.global:
			return a.global < b.global
		var da := view_depth(camera, a.anchor)
		var db := view_depth(camera, b.anchor)
		if not is_equal_approx(da, db):
			return da > db
		return a.member < b.member)
	return ordered


func view_depth(camera: Camera3D, point: Vector3) -> float:
	if camera.projection == Camera3D.PROJECTION_ORTHOGONAL:
		return (point - camera.global_position).dot(-camera.global_basis.z)
	return camera.global_position.distance_to(point)


# --- Scene ---------------------------------------------------------------------------------------------------------
func build(quads: Array, mode: String, view: Dictionary) -> Dictionary:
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
	if view.get("ortho", false):
		camera.projection = Camera3D.PROJECTION_ORTHOGONAL
		camera.size = 5.0
	else:
		camera.fov = 30.0
	camera.far = 100.0
	viewport.add_child(camera)
	camera.look_at_from_position(view.position, view.target)
	camera.make_current()
	var server := RenderingServer
	var keep := []
	var rids := []
	for quad in quads:
		var mesh := QuadMesh.new()
		mesh.size = Vector2(quad.size, quad.size)
		var material := ShaderMaterial.new()
		material.shader = shader
		material.set_shader_parameter("tint", Color(quad.color.r, quad.color.g, quad.color.b, ALPHA))
		material.render_priority = priority_of(quad, mode)
		mesh.material = material
		keep.append_array([mesh, material])
		var origin := origin_of(quad, mode)
		var local: Vector3 = quad.center - origin
		var half := Vector3(quad.size * 0.5, quad.size * 0.5, 0.0)
		var multimesh := server.multimesh_create()
		server.multimesh_allocate_data(multimesh, 1, RenderingServer.MULTIMESH_TRANSFORM_3D, false, true)
		server.multimesh_set_mesh(multimesh, mesh.get_rid())
		server.multimesh_instance_set_transform(multimesh, 0, Transform3D(Basis(), local))
		server.multimesh_instance_set_custom_data(multimesh, 0, Color(1, 1, 1, 1))
		server.multimesh_set_visible_instances(multimesh, 1)
		# True bounds, as Libera's updateCpuBounds: the geometry, not the sort point.
		server.multimesh_set_custom_aabb(multimesh, AABB(local - half, half * 2.0))
		var instance := server.instance_create()
		server.instance_set_base(instance, multimesh)
		server.instance_set_scenario(instance, viewport.world_3d.scenario)
		server.instance_set_transform(instance, Transform3D(Basis(), origin))
		server.instance_geometry_set_cast_shadows_setting(instance, RenderingServer.SHADOW_CASTING_SETTING_OFF)
		if mode == "default" or mode == "member_priority":
			server.instance_set_pivot_data(instance, 0.0, mode == "default")
		else:
			server.instance_set_pivot_data(instance, offset_of(quad, mode), false)
		rids.append_array([instance, multimesh])
	return {"viewport": viewport, "camera": camera, "keep": keep, "rids": rids}


func capture(scene: Dictionary) -> Image:
	for i in range(3):
		await process_frame
	await RenderingServer.frame_post_draw
	return load("res://liberafx_test_capture.gd").save(scene.viewport.get_texture().get_image(), "scene-viewport")


func release(scene: Dictionary) -> void:
	for rid in scene.rids:
		RenderingServer.free_rid(rid)
	scene.viewport.queue_free()


# --- Pixel model ---------------------------------------------------------------------------------------------------
# 1 inside, 0 outside, -1 within 2 px of an edge.
func coverage(camera: Camera3D, quad: Dictionary, pixel: Vector2) -> int:
	var h: float = quad.size * 0.5
	var corners := []
	for c in [Vector3(-h, -h, 0), Vector3(h, -h, 0), Vector3(h, h, 0), Vector3(-h, h, 0)]:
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


# Composite over black in linear space (Forward+ / Mobile) and in sRGB space (Compatibility blends in its 8-bit
# buffer); both returned as sRGB, the colour the viewport image holds.
func composite(order: Array, covered: Dictionary) -> Array:
	var linear := Color(0, 0, 0)
	var encoded := Color(0, 0, 0)
	for quad in order:
		if covered.has(quad.name):
			linear = linear.lerp(quad.color, ALPHA)
			encoded = encoded.lerp(quad.color.linear_to_srgb(), ALPHA)
	return [linear.linear_to_srgb(), encoded]


func close_to(actual: Color, expected: Array) -> bool:
	for color in expected:
		if absf(actual.r - color.r) < TOLERANCE and absf(actual.g - color.g) < TOLERANCE and absf(actual.b - color.b) < TOLERANCE:
			return true
	return false


func differs(a: Array, b: Array) -> bool:
	for i in range(a.size()):
		var x: Color = a[i]
		var y: Color = b[i]
		if maxf(absf(x.r - y.r), maxf(absf(x.g - y.g), absf(x.b - y.b))) < 0.15:
			return false
	return true


# Compares the image with `order`; counts pixels that also tell `order` apart from each alternative order.
func evaluate(image: Image, camera: Camera3D, quads: Array, order: Array, alternatives: Dictionary) -> Dictionary:
	var sampled := 0
	var mismatched := 0
	var first_mismatch := ""
	var discriminating := {}
	for key in alternatives:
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
			var expected := composite(order, covered)
			var actual := image.get_pixel(x, y)
			if not close_to(actual, expected):
				mismatched += 1
				if first_mismatch.is_empty():
					first_mismatch = "(%d,%d) actual %s expected %s covered %s" % [x, y, fmt(actual), fmt(expected[0]), covered.keys()]
			for key in alternatives:
				if differs(expected, composite(alternatives[key], covered)):
					discriminating[key] += 1
	return {"sampled": sampled, "mismatched": mismatched, "first_mismatch": first_mismatch, "discriminating": discriminating}


# The pixel under each sparks centre: actual against expected (and the alternatives), for the report.
func probes(image: Image, camera: Camera3D, quads: Array, order: Array, alternatives: Dictionary) -> String:
	var text := ""
	for quad in quads:
		if quad.member != 1:
			continue
		var p := camera.unproject_position(quad.center)
		var x := clampi(int(p.x), 0, SIZE.x - 1)
		var y := clampi(int(p.y), 0, SIZE.y - 1)
		var covered := {}
		for other in quads:
			if coverage(camera, other, Vector2(x + 0.5, y + 0.5)) == 1:
				covered[other.name] = true
		text += " | %s@(%d,%d) actual %s expected %s" % [quad.name, x, y, fmt(image.get_pixel(x, y)), fmt(composite(order, covered)[0])]
		for key in alternatives:
			text += " %s %s" % [key, fmt(composite(alternatives[key], covered)[0])]
	return text


func fmt(c: Color) -> String:
	return "(%.3f,%.3f,%.3f)" % [c.r, c.g, c.b]


func save(image: Image, label: String) -> void:
	if not artifact_dir.is_empty():
		image.save_png(artifact_dir.path_join(RenderingServer.get_current_rendering_method() + "." + label + ".png"))


# --- Scenarios -----------------------------------------------------------------------------------------------------
func scenario(label: String, quads: Array, mode: String, view: Dictionary, alternative_modes: Array) -> void:
	var scene := build(quads, mode, view)
	var image: Image = await capture(scene)
	var camera: Camera3D = scene.camera
	var order := contract_order(quads, camera)
	var alternatives := {}
	for alt in alternative_modes:
		alternatives[alt] = predicted_order(quads, alt, camera)
	var result := evaluate(image, camera, quads, order, alternatives)
	var name: String = label + "." + view.name
	save(image, name)
	print("OBS ", name, ": order ", order.map(func(q): return q.name), " sampled ", result.sampled, " mismatched ",
			result.mismatched, " discriminating ", result.discriminating, probes(image, camera, quads, order, alternatives))
	var ok: bool = result.sampled >= MIN_SAMPLED and result.mismatched <= result.sampled / 200
	for key in result.discriminating:
		# The view must tell the stack order from the alternative, or the pass proves nothing.
		if result.discriminating[key] < MIN_DISCRIMINATING:
			ok = false
			push_error("%s: only %d pixels tell the order from %s" % [name, result.discriminating[key], key])
	if not ok:
		failures += 1
		push_error("FAIL %s: %d of %d pixels differ from the stack order; first %s" % [name, result.mismatched, result.sampled, result.first_mismatch])
	else:
		print("PASS ", name)
	release(scene)


func control(label: String, quads: Array, mode: String, view: Dictionary) -> void:
	var scene := build(quads, mode, view)
	var image: Image = await capture(scene)
	var camera: Camera3D = scene.camera
	var predicted := predicted_order(quads, mode, camera)
	var contract := contract_order(quads, camera)
	var result := evaluate(image, camera, quads, predicted, {"contract": contract})
	var name: String = label + "." + view.name
	save(image, name)
	print("OBS ", name, ": predicted ", predicted.map(func(q): return q.name), " sampled ", result.sampled,
			" mismatched ", result.mismatched, " pixels that break the stack order ", result.discriminating.contract,
			probes(image, camera, quads, predicted, {"contract": contract}))
	if result.mismatched > result.sampled / 200 or result.discriminating.contract < MIN_DISCRIMINATING:
		failures += 1
		push_error("FAIL %s: the control does not render Godot's predicted order (%d of %d mismatched; %d discriminating); first %s" % [name, result.mismatched, result.sampled, result.discriminating.contract, result.first_mismatch])
	else:
		print("PASS ", name, " (renders the predicted wrong order)")
	release(scene)


# Check 4: frustum culling follows the true bounds. The sort point (instance origin = anchor) may lie anywhere.
func culling(view: Dictionary) -> void:
	var cases := [
		{"label": "anchor-and-geometry-in-view", "anchor": Vector3(0, 0, 0), "geometry": Vector3(0, 0, 0), "drawn": true},
		{"label": "anchor-in-view-geometry-out", "anchor": Vector3(0, 0, 0), "geometry": Vector3(40, 0, 0), "drawn": false},
		{"label": "anchor-out-geometry-in-view", "anchor": Vector3(-40, 0, 0), "geometry": Vector3(0, 0, 0), "drawn": true},
	]
	for entry in cases:
		var quads := copy("A", entry.geometry, 0, view)
		for quad in quads:
			quad.anchor = entry.anchor
		var scene := build(quads, "shared", view)
		var image: Image = await capture(scene)
		var objects: int = scene.viewport.get_render_info(Viewport.RENDER_INFO_TYPE_VISIBLE, Viewport.RENDER_INFO_OBJECTS_IN_FRAME)
		var lit := 0
		for y in range(image.get_height()):
			for x in range(image.get_width()):
				var color := image.get_pixel(x, y)
				if maxf(color.r, maxf(color.g, color.b)) > 0.02:
					lit += 1
		var camera: Camera3D = scene.camera
		var order := contract_order(quads, camera)
		var result := evaluate(image, camera, quads, order, {})
		var name := "check4-culling-" + str(entry.label)
		save(image, name)
		print("OBS ", name, ": visible objects ", objects, " lit pixels ", lit, " order mismatched ", result.mismatched,
				" of ", result.sampled)
		var ok: bool
		if entry.drawn:
			ok = objects == 2 and lit > 500 and result.sampled > MIN_SAMPLED and result.mismatched <= result.sampled / 200
		else:
			ok = objects == 0 and lit == 0
		if ok:
			print("PASS ", name)
		else:
			failures += 1
			push_error("FAIL %s: visible objects %d, lit pixels %d" % [name, objects, lit])
		release(scene)
