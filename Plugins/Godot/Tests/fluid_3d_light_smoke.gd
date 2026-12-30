extends "res://fluid_2d_gpu_smoke.gd"

# A lit Fluid 3D (docs/design/fluid-3d-light.md, #349): the side towards the scene's directional light is bright and the other
# one dark, the light is followed when it turns (also while the effect stands still), the brightest light or the one that
# fluid_light names is used, and a turning light makes no jumps in the picture (the light grid is coarser than the smoke).
# With LIBERAFX_FLUID_LIGHT_PICTURES=1 it also saves sequences: the smoke moves, the light turns, the camera turns (also unlit).
# Stage Fluid3DThickSmoke.lfxp and Fluid3DExplosion.lfxp (ParticleSamplesTests) next to this script.

const Blocks := preload("res://package_blocks.generated.gd")
const CENTRE := Vector3(0.5, 0.7, -0.5) # of the smoke: the box starts at the origin, and Godot looks along -Z

var viewport: SubViewport
var camera: Camera3D
var environment: Environment
var sun: DirectionalLight3D
var player: Variant


func shot(name: String = "") -> Image:
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	if name != "":
		load("res://liberafx_test_capture.gd").save(image, name)
	image.convert(Image.FORMAT_RGBAF)
	return image


# 0: from the right of the picture, 90: from the camera, 180: from the left.
func turn_sun(light: DirectionalLight3D, degrees: float) -> void:
	var angle := deg_to_rad(degrees)
	light.look_at_from_position(Vector3.ZERO, -Vector3(cos(angle), 0.45, sin(angle)).normalized(), Vector3.UP)


func look(degrees: float) -> void:
	var angle := deg_to_rad(degrees)
	camera.position = CENTRE + Vector3(sin(angle), 0.06, cos(angle)) * 2.8
	camera.look_at(CENTRE, Vector3.UP)


# The light of the left half and of the right half of the smoke, linear, over black.
func halves(image: Image) -> Vector2:
	var sums := [0.0, 0.0]
	for y in image.get_height():
		for x in image.get_width():
			sums[0 if x < image.get_width() / 2 else 1] += image.get_pixel(x, y).srgb_to_linear().g
	return Vector2(sums[0], sums[1])


# lit false: the same package with its light switched off, to compare with.
func start(sample: String, frames: int, lit: bool = true) -> bool:
	var bytes := FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")
	if not lit:
		var places := Blocks.places(bytes, Blocks.LFGE, "GpuFluidLight", "source")
		if not check(not places.is_empty(), sample + " has a light to switch off"):
			return false
		for place in places:
			bytes.encode_u32(place, 0) # None
	if not check(player._play_package(bytes) == 0, sample + " loads: " + player.get_gpu_error()):
		return false
	player.set_process_internal(false)
	for step in frames: # a frame for each step: see fluid_2d_place_smoke.gd
		if not advance(1):
			return false
		await process_frame
	return true


func advance(frames: int, delta: float = 1.0 / 60.0) -> bool:
	for frame in frames:
		if not check(player._advance(delta) == 0, "The sample advances: " + player.get_gpu_error()):
			return false
	return true


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	viewport = make_viewport()
	viewport.transparent_bg = false
	camera = viewport.get_child(0) as Camera3D
	camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	camera.fov = 40.0
	camera.near = 0.05
	environment = Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color(0.3, 0.33, 0.38)
	camera.environment = environment
	sun = DirectionalLight3D.new()
	viewport.add_child(sun)
	look(0.0)
	turn_sun(sun, 0.0)
	player = load_player(viewport)
	if not await start("Fluid3DThickSmoke", 50):
		return
	var passed := await sides()
	passed = await turning() and passed
	if OS.get_environment("LIBERAFX_FLUID_LIGHT_PICTURES") == "1":
		await pictures()
	if not check(passed, "a lit Fluid 3D shows the scene's light"):
		return
	print("PASS Fluid 3D light (Godot)")
	quit(0)


func sides() -> bool:
	var passed := true
	var right := halves(await shot("sun-right"))
	turn_sun(sun, 180.0)
	if not advance(1, 0.0): # the effect stands still
		return false
	var left := halves(await shot("sun-left"))
	print("OBS: left and right half with the sun on the right %.1f %.1f, on the left %.1f %.1f" % [right.x, right.y, left.x, left.y])
	if right.y / right.x < 1.3 * left.y / left.x:
		printerr("FAIL: the bright side does not follow the light")
		passed = false
	# A second, weaker light changes nothing; named by the effect it is the one that counts.
	var second := DirectionalLight3D.new()
	second.name = "Second"
	second.light_energy = 0.5
	viewport.add_child(second)
	turn_sun(second, 0.0)
	advance(1, 0.0)
	var brightest := halves(await shot())
	player.fluid_light = player.get_path_to(second)
	advance(1, 0.0)
	var named := halves(await shot("sun-named"))
	player.fluid_light = NodePath()
	print("OBS: with a second light %.1f %.1f, with that one named %.1f %.1f" % [brightest.x, brightest.y, named.x, named.y])
	if absf(brightest.x - left.x) > 0.01 * left.x or named.y / named.x < 1.3 * left.y / left.x or named.y > 0.8 * right.y:
		printerr("FAIL: the brightest light, or the one that fluid_light names, is not the one on the smoke")
		passed = false
	second.free()
	sun.visible = false
	advance(1, 0.0)
	var dark := halves(await shot("sun-off"))
	print("OBS: without a directional light %.1f %.1f" % [dark.x, dark.y])
	if dark.x + dark.y > 0.7 * (left.x + left.y) or dark.x + dark.y < 0.1:
		printerr("FAIL: without a directional light only the ambient light is left on the smoke")
		passed = false
	sun.visible = true
	return passed


# The light turns by one degree a picture. A pixel that goes up and down again between three pictures shimmers: the largest
# such step of all pixels, in parts of white, on the values as one sees them (sRGB).
func turning() -> bool:
	var images: Array[Image] = []
	for step in 12:
		turn_sun(sun, 20.0 + step)
		advance(1, 0.0)
		images.append(await shot())
	var largest := 0.0
	var total := 0.0
	var count := 0
	for index in range(1, images.size() - 1):
		for y in HEIGHT:
			for x in WIDTH:
				var bend := absf(images[index - 1].get_pixel(x, y).g - 2.0 * images[index].get_pixel(x, y).g + images[index + 1].get_pixel(x, y).g)
				largest = maxf(largest, bend)
				total += bend
				count += 1
	print("OBS: shimmer while the light turns: largest %.4f mean %.5f" % [largest, total / count])
	if largest > 0.045: # 8 bit steps alone make 0.016, and Mobile's 10 bit target twice as much in the dark
		printerr("FAIL: the smoke shimmers while the light turns: %.4f" % largest)
		return false
	return true


func pictures() -> void:
	viewport.size = Vector2i(480, 480)
	for sample: String in ["Fluid3DThickSmoke", "Fluid3DExplosion"]:
		turn_sun(sun, 20.0)
		look(0.0)
		await start(sample, 1)
		for step in 30:
			for part in 4:
				advance(1)
				await process_frame
			await shot("%s-moves-%02d" % [sample, step])
		await start(sample, 50 if sample == "Fluid3DThickSmoke" else 30)
		for step in 30:
			turn_sun(sun, 20.0 + step * 4.0)
			advance(1, 0.0)
			await shot("%s-light-%02d" % [sample, step])
		for step in 30:
			look(step * 1.0)
			await shot("%s-camera-%02d" % [sample, step])
		await start(sample, 50 if sample == "Fluid3DThickSmoke" else 30, false) # what of the change is not the light's
		for step in 30:
			look(step * 1.0)
			await shot("%s-unlit-%02d" % [sample, step])
