extends SceneTree

# #175 box 7 visual check in Godot, same expectations as Unreal's Libera.Runtime.VisualDecalSoft and Unity's
# LiberaVisualDecalSoftVerification (docs/design/visual-checks.md). The DecalSoftVisualCheck fixture on a gray ground:
# - Top-down: a Direct Decal (2 x 0.5 m box, default material) and a flat Box model with the same footprint, both
#   turned 30 degrees about Y. The decal's footprint lies along the model's (a flipped Z shows the opposite angle) and
#   is long and narrow like it.
# - Side view: twin sprites cutting the ground, one with Depth Fade (soft) and one without (hard). Near the ground
#   the soft one is fainter than the hard one; higher up they match.
# - #219 the same with the built-in sprite material (Soft distance 0.6 m against off) at effect z = +6, seen from the
#   other side, and a built-in sprite with Camera fade (start 0, length 20 m) about 9 m away: fainter everywhere.
# Fixtures: LiberaFx.Tests --visual-check-fixtures <dir>; copy visual-check.lfxp next to this script.

const TOLERANCE_DEGREES := 8.0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	RenderingServer.set_default_clear_color(Color.BLACK)
	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(30, 30)
	ground.mesh = plane
	var gray := StandardMaterial3D.new()
	gray.albedo_color = Color(0.5, 0.5, 0.5)
	ground.material_override = gray
	root.add_child(ground)
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-90, 0, 0)
	root.add_child(light)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.make_current()
	var bytes := FileAccess.get_file_as_bytes("res://visual-check.lfxp")
	if not check(not bytes.is_empty(), "visual-check.lfxp exists"):
		return
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	if not check(player.play_package(bytes) == 0, "Play visual-check"):
		return

	# Top-down, orthographic: screen right = +X, screen up = -Z.
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 9.0
	camera.look_at_from_position(Vector3(0, 10, 0), Vector3.ZERO, Vector3(0, 0, -1))
	var top := await picture("visual-top")
	var ground_color := top.get_pixel(2, 2)
	var decal := footprint(top, 0, top.get_width() / 2, ground_color)
	var marker := footprint(top, top.get_width() / 2, top.get_width(), ground_color)
	print("OBS: ground ", ground_color, " decal ", decal, " marker ", marker)
	if not check(decal.count > 200, "The decal draws with the default material (%d pixels)" % decal.count):
		return
	if not check(marker.count > 200, "The marker model draws (%d pixels)" % marker.count):
		return
	if not check(absf(marker.angle) > 15.0 and absf(decal.angle - marker.angle) < TOLERANCE_DEGREES,
			"The decal lies along the marker (decal %.1f, marker %.1f degrees)" % [decal.angle, marker.angle]):
		return
	if not check(decal.elongation > 2.0, "The decal is long and narrow like its box (%.2f)" % decal.elongation):
		return

	# Side view: twin sprites cutting the ground. Effect z = -6 is Godot z = +6 (the effect's forward is Godot's -Z).
	camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	camera.look_at_from_position(Vector3(0, 1.2, -2), Vector3(0, 0.4, 6), Vector3.UP)
	var side := await picture("visual-side")
	var near_soft := lift(side, camera, Vector3(-1.5, 0.03, 6))
	var near_hard := lift(side, camera, Vector3(1.5, 0.03, 6))
	var high_soft := lift(side, camera, Vector3(-1.5, 0.8, 6))
	var high_hard := lift(side, camera, Vector3(1.5, 0.8, 6))
	print("OBS: sprite lift near ground soft %.3f hard %.3f; 0.8 m up soft %.3f hard %.3f" % [near_soft, near_hard, high_soft, high_hard])
	if not check(near_hard > 0.05 and high_hard > 0.05, "The hard sprite shows"):
		return
	if not check(near_soft < 0.6 * near_hard, "The soft sprite fades where it meets the ground"):
		return
	if not check(high_soft > 0.8 * high_hard, "Away from the ground the soft sprite matches the hard one"):
		return

	# #219 the built-in sprite material. Effect z = +6 is Godot z = -6.
	camera.look_at_from_position(Vector3(0, 1.2, 2), Vector3(0, 0.4, -6), Vector3.UP)
	var built_in := await picture("visual-side-builtin")
	var b_near_soft := lift(built_in, camera, Vector3(-1.5, 0.03, -6))
	var b_near_hard := lift(built_in, camera, Vector3(1.5, 0.03, -6))
	var b_high_soft := lift(built_in, camera, Vector3(-1.5, 0.8, -6))
	var b_high_hard := lift(built_in, camera, Vector3(1.5, 0.8, -6))
	var b_high_fade := lift(built_in, camera, Vector3(4.5, 0.8, -6))
	print("OBS: built-in lift near ground soft %.3f hard %.3f; 0.8 m up soft %.3f hard %.3f; camera fade %.3f" % [
		b_near_soft, b_near_hard, b_high_soft, b_high_hard, b_high_fade])
	if not check(b_near_hard > 0.05 and b_high_hard > 0.05, "The built-in hard sprite shows"):
		return
	if not check(b_near_soft < 0.6 * b_near_hard, "The built-in soft sprite fades where it meets the ground"):
		return
	if not check(b_high_soft > 0.8 * b_high_hard, "Away from the ground the built-in soft sprite matches the hard one"):
		return
	if not check(b_high_fade > 0.1 * b_high_hard and b_high_fade < 0.85 * b_high_hard,
			"The built-in camera fade sprite is fainter than the hard one but still shows"):
		return
	player.stop()
	print("VISUAL_DECAL_SOFT_SMOKE_PASS")
	quit(0)


func picture(label: String) -> Image:
	for frame in 30:
		await process_frame
	await RenderingServer.frame_post_draw
	var image := root.get_texture().get_image()
	image.save_png("res://" + label + ".png")
	return image


# Pixels in columns [x0, x1) that differ from the ground: count, principal-axis angle (degrees, screen space with y
# up) and elongation (long / short axis).
func footprint(image: Image, x0: int, x1: int, ground: Color) -> Dictionary:
	var count := 0
	var sx := 0.0
	var sy := 0.0
	var sxx := 0.0
	var syy := 0.0
	var sxy := 0.0
	for y in image.get_height():
		for x in range(x0, x1):
			var color := image.get_pixel(x, y)
			if absf(color.r - ground.r) + absf(color.g - ground.g) + absf(color.b - ground.b) < 0.15:
				continue
			var fx := float(x)
			var fy := float(-y)
			count += 1
			sx += fx
			sy += fy
			sxx += fx * fx
			syy += fy * fy
			sxy += fx * fy
	if count == 0:
		return {"count": 0, "angle": 0.0, "elongation": 0.0}
	var mx := sx / count
	var my := sy / count
	var cxx := sxx / count - mx * mx
	var cyy := syy / count - my * my
	var cxy := sxy / count - mx * my
	var angle := rad_to_deg(0.5 * atan2(2.0 * cxy, cxx - cyy))
	var spread := sqrt(maxf((cxx - cyy) * (cxx - cyy) / 4.0 + cxy * cxy, 0.0))
	var long := (cxx + cyy) / 2.0 + spread
	var short := maxf((cxx + cyy) / 2.0 - spread, 1e-6)
	return {"count": count, "angle": angle, "elongation": sqrt(long / short)}


# How much brighter the pixel at a world point is than the ground at the same height in the middle (x = 0).
func lift(image: Image, camera: Camera3D, point: Vector3) -> float:
	var at := camera.unproject_position(point)
	var middle := camera.unproject_position(Vector3(0, point.y, point.z))
	var value := image.get_pixelv(Vector2i(at)).get_luminance()
	var ground := image.get_pixelv(Vector2i(middle)).get_luminance()
	return value - ground


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("VISUAL_DECAL_SOFT_SMOKE_FAIL: " + message)
		quit(1)
	return condition
