extends SceneTree

# #282: a decal fills its whole box in Godot, as in Unreal and Unity, however large it is and however it is turned.
# On a black ground under white ambient light a pixel shows the decal's own colour. Forward+ finds the decals of each
# 32-pixel tile first, so every sample of a box is looked at, not only its middle.
# - decal-box.lfxp, x = -4: a Direct Decal of 6 x 1 x 3 m without a material, turned 30 degrees, its middle 0.3 m under the
#   ground: every sample up to the edge has the colour of the middle, which is the decal's colour.
# - x = 4: the same box, as far under the ground, with an Engine Material whose picture has another colour at each corner: every sample shows the
#   picture's colour there. (Effect +z is Godot's -Z, so the box's matrix is a mirrored one.)
# - gpu-decal.lfxp: 16 GPU decals of 1 x 0.5 x 1 m in a row: edge like middle.
# Fixtures: LiberaFx.Tests --visual-check-fixtures and --point-set-fixtures. Needs a RenderingDevice.
const MATERIAL := "/Game/LiberaTests/DecalBox.DecalBox"
const RED := Color(1, 0.1, 0.1)
var failures := 0
var camera: Camera3D


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		GDExtensionManager.load_extension(EXTENSION)
	var plain := Environment.new()
	plain.background_mode = Environment.BG_COLOR
	plain.background_color = Color.BLACK
	plain.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	plain.ambient_light_color = Color.WHITE
	plain.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	camera = Camera3D.new()
	camera.environment = plain
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 9.5
	root.add_child(camera)
	camera.look_at_from_position(Vector3(0, 10, 0), Vector3.ZERO, Vector3.FORWARD)
	camera.make_current()
	# In strips: the Mobile renderer draws at most 8 decals on one mesh.
	var strip := PlaneMesh.new()
	strip.size = Vector2(0.5, 30)
	var black := StandardMaterial3D.new()
	black.albedo_color = Color.BLACK
	black.metallic_specular = 0.0
	black.specular_mode = BaseMaterial3D.SPECULAR_DISABLED
	strip.material = black
	for index in 60:
		var ground := MeshInstance3D.new()
		ground.mesh = strip
		ground.position.x = (index - 29.5) * 0.5
		root.add_child(ground)

	await boxes()
	await gpu_row()
	if failures == 0:
		print("PASS: decals fill their boxes")
	quit(1 if failures > 0 else 0)


func play(file: String) -> Variant:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(effect)
	var bytes := FileAccess.get_file_as_bytes("res://" + file)
	if file.begins_with("gpu"):
		bytes[28] = 0 # Root GPU particles need a manually ended root
	else:
		check(effect.set_material_binding(MATERIAL, material()) == 0, file + ": the material binds")
	check(effect._play_package(bytes) == 0, "%s plays: %s" % [file, effect.get_gpu_error()])
	return effect


# Red grows along the picture's x, green along its y; blue marks its first corner.
func picture_color(u: float, v: float) -> Color:
	return Color(u, v, 1.0 if u < 0.25 and v < 0.25 else 0.0)


func material() -> StandardMaterial3D:
	var image := Image.create_empty(256, 256, false, Image.FORMAT_RGBA8)
	for y in 256:
		for x in 256:
			image.set_pixel(x, y, picture_color((x + 0.5) / 256.0, (y + 0.5) / 256.0))
	var out := StandardMaterial3D.new()
	out.albedo_texture = ImageTexture.create_from_image(image)
	return out


func shot(name: String) -> Image:
	for frame in 10:
		await process_frame
	await RenderingServer.frame_post_draw
	return load("res://liberafx_test_capture.gd").save(root.get_texture().get_image(), name)


func at_pixel(image: Image, point: Vector3) -> Color:
	return image.get_pixelv(Vector2i(camera.unproject_position(point)))


func off(a: Color, b: Color) -> float:
	return maxf(absf(a.r - b.r), maxf(absf(a.g - b.g), absf(a.b - b.b)))


func boxes() -> void:
	var effect: Variant = play("decal-box.lfxp")
	var image: Image = await shot("boxes")
	var turn := Basis(Vector3.UP, deg_to_rad(30))
	for skinned: bool in [false, true]:
		var middle := Vector3(4 if skinned else -4, 0, 0)
		var wrong := 0
		var all := 0
		var worst := 0.0
		for row in 30:
			for column in 60:
				var u := (column + 0.5) / 60.0
				var v := (row + 0.5) / 30.0
				if skinned and (absf(u - 0.25) < 0.02 or absf(v - 0.25) < 0.02):
					continue # the mark's own edge
				var point := middle + turn * Vector3((u - 0.5) * 6 * 0.99, 0, (0.5 - v) * 3 * 0.98)
				var error := off(at_pixel(image, point), picture_color(u, v) if skinned else RED)
				worst = maxf(worst, error)
				all += 1
				if error > 0.05:
					wrong += 1
		var label := "with a material" if skinned else "no material"
		print("OBS: %s: %d of %d samples have another colour, worst by %.2f; the middle is %s" % [label, wrong, all, worst, at_pixel(image, middle)])
		check(wrong == 0, "%s: the box is filled (%d of %d samples are not)" % [label, wrong, all])
	effect.free()


func gpu_row() -> void:
	var effect: Variant = play("gpu-decal.lfxp")
	var image: Image
	var rows: Dictionary = {}
	for tries in 12: # the rows are read back some frames late
		image = await shot("gpu-row")
		rows = effect.call("_test_read_gpu_decals", 0)
		if int(rows.get("active", 0)) == 16:
			break
	if check(int(rows.get("active", 0)) == 16, "16 GPU decals: %s" % [rows.get("active")]):
		effect.set_process(false)
		image = await shot("gpu-row-still")
		rows = effect.call("_test_read_gpu_decals", 0)
		var wrong := 0
		var all := 0
		var dark := 0
		for middle: Vector3 in rows["positions"]:
			for x: float in [-0.2, 0.05, 0.2]:
				var inside := at_pixel(image, middle + Vector3(x, 0, 0))
				dark += 1 if inside.r < 0.1 else 0
				for z: float in [-0.47, -0.4, -0.2, 0.2, 0.4, 0.47]:
					all += 1
					if off(at_pixel(image, middle + Vector3(x, 0, z)), inside) > 0.03:
						wrong += 1
		print("OBS: GPU row: %d of %d samples differ from the middle, %d dark" % [wrong, all, dark])
		check(wrong == 0 and dark == 0, "GPU decals fill their boxes (%d of %d samples do not, %d dark)" % [wrong, all, dark])
	effect.free()


func check(condition: bool, message: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
	return condition
