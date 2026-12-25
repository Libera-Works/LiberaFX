extends SceneTree

# #175 box 7 visual check in Godot, same expectations as Unreal's Libera.Runtime.VisualDecalSoft and Unity's
# LiberaVisualDecalSoftVerification (docs/design/visual-checks.md). The DecalSoftVisualCheck fixture on a black receiver ground:
# - Top-down: a Direct Decal (2 x 0.5 m box, default material) and a flat Box model with the same footprint, both
#   turned 30 degrees about Y. The decal's footprint lies along the model's (a flipped Z shows the opposite angle) and
#   is long and narrow like it.
# - Side view: twin sprites cutting the ground, one with Depth Fade (soft) and one without (hard). Near the ground
#   the soft one is fainter than the hard one; higher up they match.
# - #219 the same with the built-in sprite material (Soft distance 0.6 m against off) at effect z = +6, seen from the
#   other side, and a built-in sprite with Camera fade (start 0, length 20 m) about 9 m away: fainter everywhere.
# - #223 top-down: two Direct Ribbon rings with the built-in ribbon material at effect z = +10, Tint (4, 2, 1) and
#   (0.5, 0.5, 0.5). Under a linear tonemap with exposure 0.2 (so the HDR ring stays below 1 on screen) the first is
#   8, 4 and 2 times the second in red, green and blue: HDR ribbon colours are not clamped to white. The Mobile
#   renderer's 3D buffer stops at 2 (an engine limit for every material), so there it is 4, 4 and 2.
# - #226 the sort row at effect y = 20, seen from effect +z: each sorted particle pair (Exact, Cells, Buckets; CPU and
#   GPU) shows its near blue sprite over the far red one, the unsorted pairs the other way round.
# - #240 the same row: CPU and GPU sprites of Size 1.5 both draw 1.5 m wide.
# Compatibility plays the same effect without its GPU sprites and its water (#391): their places are empty, and the rest is the same.
# Fixtures: LiberaFx.Tests --visual-check-fixtures <dir>; copy visual-check.lfxp next to this script.

const TOLERANCE_DEGREES := 8.0
var gpu_parts := RenderingServer.get_rendering_device() != null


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
	# #282 the scene of every engine's check, an empty black world: the ground is only a receiver (decals land on it,
	# soft sprites fade at its depth) and shows nothing itself (albedo 0, no specular); one light of energy 1 straight
	# down, no ambient light or reflections, no tonemapping.
	var gray := StandardMaterial3D.new()
	gray.albedo_color = Color.BLACK
	gray.specular_mode = BaseMaterial3D.SPECULAR_DISABLED
	gray.metallic_specular = 0.0
	ground.material_override = gray
	root.add_child(ground)
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-90, 0, 0)
	root.add_child(light)
	var plain := Environment.new()
	plain.background_mode = Environment.BG_COLOR
	plain.background_color = Color.BLACK
	plain.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	plain.ambient_light_color = Color.BLACK
	plain.ambient_light_energy = 0.0
	plain.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	plain.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	plain.tonemap_exposure = 1.0
	var camera := Camera3D.new()
	camera.environment = plain
	root.add_child(camera)
	camera.make_current()
	var bytes := FileAccess.get_file_as_bytes("res://visual-check.lfxp")
	if not check(not bytes.is_empty(), "visual-check.lfxp exists"):
		return
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	if not gpu_parts:
		# Compatibility shows a still texture from the picture that an import makes (liberafx_texture_assets.gd).
		for texture: Dictionary in ClassDB.class_call_static("LiberaTextureAssets", "constant_textures", bytes):
			player.set_texture_binding("procedural:%s:%s" % [texture["node"], texture["content"]],
				ImageTexture.create_from_image(ClassDB.class_call_static("LiberaTextureAssets", "bake", bytes, texture["node"])))
	var played: int = player._play_package(bytes)
	if not check(played == 0, "Play visual-check: %d %s" % [played, player.get_gpu_error()]):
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
	camera.fov = 60.0 # #282: 60 degrees vertical, as Unity's side view (and Unreal's 91.5 degrees horizontal at 16:9)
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
	# #223 HDR ribbon colours. Effect z = +10 is Godot z = -10.
	var environment := plain.duplicate() as Environment
	environment.tonemap_exposure = 0.2
	camera.environment = environment
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 4.5
	camera.look_at_from_position(Vector3(0, 10, -10), Vector3(0, 0.5, -10), Vector3(0, 0, -1))
	# #282 the saved preview is linear / 4 as in every engine: this image is linear x 0.2, so it is saved x 1.25.
	var rings := await picture("visual-ribbon-hdr", 1.25)
	camera.environment = plain
	var hdr := rim(rings, camera, -1.5)
	var grey := rim(rings, camera, 1.5)
	print("OBS: ribbon rings (linear, exposure 0.2) HDR %s gray %s" % [hdr, grey])
	if not check(grey.r > 0.02 and absf(grey.g - grey.r) < 0.1 * grey.r and absf(grey.b - grey.r) < 0.1 * grey.r,
			"The gray ribbon shows, neutral"):
		return
	# The Mobile renderer's 3D buffer holds 0-2 (Godot's own limit, for every material): there the HDR ring is
	# min(4, 2), min(2, 2) and 1 over 0.5, so 4, 4 and 2. Clamped to white it would be 2, 2 and 2.
	var cap := 2.0 if RenderingServer.get_current_rendering_method() == "mobile" else 1e9
	var want := Vector3(minf(4.0, cap), minf(2.0, cap), minf(1.0, cap)) / 0.5
	var got := Vector3(hdr.r / grey.r, hdr.g / grey.g, hdr.b / grey.b)
	print("OBS: ribbon ratios %s, expected %s (%s)" % [got, want, RenderingServer.get_current_rendering_method()])
	if not check(absf(got.x - want.x) < 0.2 * want.x and absf(got.y - want.y) < 0.2 * want.y
			and absf(got.z - want.z) < 0.2 * want.z,
			"The HDR ribbon is %s times the gray one, not clamped to white (HDR %s, gray %s)" % [want, hdr, grey]):
		return
	# #226 the sort row (ParticleSamples.VisualCheckSortRow) at effect y = 20: a blue sprite at effect z = +1 (Godot
	# z = -1) born first and a red one at effect z = -1, seen from effect +z. Sorted (Exact, Cells, Buckets; CPU and GPU)
	# the near blue one is drawn over the far red one; in simulation order the red one covers it.
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 11.0
	camera.look_at_from_position(Vector3(0, 20, -12), Vector3(0, 20, 0), Vector3.UP)
	var sort_row := await picture("visual-sort")
	var sorted_margins: Array[float] = []
	var unsorted_margins: Array[float] = []
	for pair in [[-7.0, false, "CPU None"], [-5.0, true, "CPU Exact"], [-3.0, true, "CPU Cells"], [-1.0, true, "CPU Buckets"],
			[1.0, false, "GPU None"], [3.0, true, "GPU Exact"], [5.0, true, "GPU Cells"], [7.0, true, "GPU Buckets"]]:
		var at := Vector2i(camera.unproject_position(Vector3(pair[0], 20, 0)))
		var sum := Color(0, 0, 0, 0)
		for dy in range(-3, 4):
			for dx in range(-3, 4):
				sum += sort_row.get_pixel(clampi(at.x + dx, 0, sort_row.get_width() - 1),
						clampi(at.y + dy, 0, sort_row.get_height() - 1))
		var colour := sum / 49.0
		if not gpu_parts and pair[2].begins_with("GPU"):
			if not check(maxf(colour.r, maxf(colour.g, colour.b)) < 0.01, "%s: a GPU sprite is left out in Compatibility: %s" % [pair[2], colour]):
				return
			continue
		var margin := colour.b - colour.r
		print("OBS: sort %s: %s blue - red %.3f" % [pair[2], colour, margin])
		if pair[1]:
			sorted_margins.append(margin)
		else:
			unsorted_margins.append(margin)
	if not check(unsorted_margins.max() < 0.0, "Unsorted pairs draw the far red sprite over the near blue one"):
		return
	if not check(sorted_margins.min() > 0.0 and sorted_margins.min() > unsorted_margins.max() + 0.2,
			"Sorted pairs (Exact, Cells, Buckets; CPU and GPU) draw the near blue sprite over the far red one"):
		return
	if not check(sorted_margins.max() - sorted_margins.min() < 0.05, "Every sort method gives the same colour"):
		return
	# #240 CPU and GPU Size mean the same: every pair is two 1.5 m sprites on one line of sight, so its footprint is
	# 1.5 m wide on the CPU and on the GPU. The background is read halfway between two pairs.
	var expected := absf(camera.unproject_position(Vector3(0.75, 20, 0)).x - camera.unproject_position(Vector3(-0.75, 20, 0)).x)
	var background := sort_row.get_pixelv(Vector2i(camera.unproject_position(Vector3(0, 20, 0))))
	var widths := {"CPU": 0, "GPU": 0}
	for x in [-7.0, -5.0, -3.0, -1.0, 1.0, 3.0, 5.0, 7.0]:
		var kind: String = "CPU" if x < 0.0 else "GPU"
		if kind == "GPU" and not gpu_parts:
			continue
		var width := run_width(sort_row, Vector2i(camera.unproject_position(Vector3(x, 20, 0))), background)
		print("OBS: sprite size %s %.0f: %d px (1.5 m is %.1f px)" % [kind, x, width, expected])
		if not check(absf(width - expected) <= maxf(3.0, expected * 0.1),
				"%s sprite at %.0f: Size 1.5 draws 1.5 m wide (%d px, expected %.1f)" % [kind, x, width, expected]):
			return
		widths[kind] = maxi(widths[kind], width)
	if gpu_parts and not check(absi(widths["CPU"] - widths["GPU"]) <= 2,
			"CPU and GPU sprites of the same Size are equally wide (CPU %d px, GPU %d px)" % [widths["CPU"], widths["GPU"]]):
		return
	if not await water_order(camera, gray):
		return
	player.stop()
	print("VISUAL_DECAL_SOFT_SMOKE_PASS")
	quit(0)


# #470 still water in a box, a white sprite before it, one 15 cm deep in it, one behind it, and a black post before it.
# Then a camera that sees no water, at a sprite as far away as the water's end was.
func water_order(camera: Camera3D, black: Material) -> bool:
	var post := MeshInstance3D.new()
	var box := BoxMesh.new()
	box.size = Vector3(0.1, 0.1, 0.1)
	post.mesh = box
	post.material_override = black
	post.position = Vector3(-40.4, 0.25, 0.1)
	root.add_child(post)
	camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	camera.fov = 60.0
	camera.look_at_from_position(Vector3(-40, 0.25, 2), Vector3(-40, 0.25, 0), Vector3.UP)
	var image := await picture("visual-water")
	var light := func(point: Vector3) -> float:
		return image.get_pixelv(Vector2i(camera.unproject_position(point))).srgb_to_linear().get_luminance()
	var water: float = light.call(Vector3(-40.125, 0.25, 0))
	var part := func(point: Vector3) -> float: return (light.call(point) - water) / (1.0 - water)
	var before: float = part.call(Vector3(-40.25, 0.25, 0.1))
	var inside: float = part.call(Vector3(-40, 0.25, -0.15))
	var behind: float = part.call(Vector3(-39.75, 0.25, -1.2))
	var solid: float = light.call(Vector3(-40.4, 0.25, 0.15))
	camera.look_at_from_position(Vector3(-30, 0.25, 2), Vector3(-30, 0.25, 0), Vector3.UP)
	image = await picture("visual-water-none")
	# not `light`, which has kept the first picture
	var far := image.get_pixelv(Vector2i(camera.unproject_position(Vector3(-30, 0.25, -1)))).srgb_to_linear().get_luminance()
	print("OBS: water %.3f, post before it %.3f; sprite before it %.3f, in it %.3f, behind it %.3f; without water %.3f" % [
		water, solid, before, inside, behind, far])
	post.queue_free()
	if not gpu_parts:
		return check(water < 0.001 and minf(before, minf(inside, behind)) > 0.9 and far > 0.9, "Compatibility leaves the water out, and no sprite fades by it")
	return check(water > 0.02, "The water shows") \
		and check(solid < 0.2 * water, "A solid thing hides the water behind it") \
		and check(before > 0.9, "The water does not cover a sprite before it") \
		and check(inside > 0.2 and inside < 0.55, "A sprite in the water fades by the water before it") \
		and check(behind < 0.05, "Half a metre of water and more hide a sprite") \
		and check(far > 0.9, "A camera without water fades nothing")


# #240 the width in pixels of the sprite covering row at.y around at.x: the run of pixels that differ from the
# background colour by more than 0.05 (summed over R, G, B), walking left and right from at.
func run_width(image: Image, at: Vector2i, background: Color) -> int:
	var y := clampi(at.y, 0, image.get_height() - 1)
	var covered := func(x: int) -> bool:
		var c := image.get_pixel(x, y)
		return absf(c.r - background.r) + absf(c.g - background.g) + absf(c.b - background.b) > 0.05
	var left := clampi(at.x, 0, image.get_width() - 1)
	var right := left
	if not covered.call(left):
		return 0
	while left > 0 and covered.call(left - 1):
		left -= 1
	while right < image.get_width() - 1 and covered.call(right + 1):
		right += 1
	return right - left + 1


# Renders and reads the view. The saved images are scaled by preview_scale in linear light (#282 HDR preview).
func picture(label: String, preview_scale := 1.0) -> Image:
	for frame in 30:
		await process_frame
	await RenderingServer.frame_post_draw
	var image := root.get_texture().get_image()
	var preview := image
	if preview_scale != 1.0:
		preview = image.duplicate() as Image
		preview.convert(Image.FORMAT_RGBA8)
		for y in preview.get_height():
			for x in preview.get_width():
				var c := preview.get_pixel(x, y).srgb_to_linear()
				preview.set_pixel(x, y, Color(c.r * preview_scale, c.g * preview_scale, c.b * preview_scale, 1.0).linear_to_srgb())
	load("res://liberafx_test_capture.gd").save(preview, label)
	preview.save_png("res://" + label + ".png")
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


# How much brighter the pixel at a world point is than the ground at the same height in the middle (x = 0), in linear
# light (#282: over the black ground the sRGB curve would squeeze the soft/hard ratio).
func lift(image: Image, camera: Camera3D, point: Vector3) -> float:
	var at := camera.unproject_position(point)
	var middle := camera.unproject_position(Vector3(0, point.y, point.z))
	var value := image.get_pixelv(Vector2i(at)).srgb_to_linear().get_luminance()
	var ground := image.get_pixelv(Vector2i(middle)).srgb_to_linear().get_luminance()
	return value - ground


# The mean linear colour of 7 x 7 pixel patches on the four points of a ring's rim (radius 1 m, centre x, 0.5, -10).
func rim(image: Image, camera: Camera3D, x: float) -> Color:
	var sum := Color(0, 0, 0, 0)
	var n := 0
	for offset in [Vector3(1, 0, 0), Vector3(-1, 0, 0), Vector3(0, 0, 1), Vector3(0, 0, -1)]:
		var at := Vector2i(camera.unproject_position(Vector3(x, 0.5, -10) + offset))
		for dy in range(-3, 4):
			for dx in range(-3, 4):
				var pixel := image.get_pixel(clampi(at.x + dx, 0, image.get_width() - 1),
						clampi(at.y + dy, 0, image.get_height() - 1)).srgb_to_linear()
				sum += pixel
				n += 1
	return sum / float(n)


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("VISUAL_DECAL_SOFT_SMOKE_FAIL: " + message)
		quit(1)
	return condition
