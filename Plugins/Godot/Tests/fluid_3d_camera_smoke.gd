extends "res://fluid_2d_gpu_smoke.gd"

# How a Fluid 3D is drawn (docs/design/fluid-3d.md §5), beyond that it covers pixels:
#  1. Its colour is the one its settings say, in Mobile as in Forward+. Mobile's 10 bit target holds half the light.
#  2. An orthographic camera's rays are parallel: the picture is that of a perspective camera very far away, wherever the
#     orthographic camera stands on its line of sight.
# Stage Fluid3DSmoke.lfxp (ParticleSamplesTests, LIBERAFX_AUTHORING_SAMPLE_FIXTURES) next to this script.

var view_height := 1.6 # metres seen
var centre := Vector3(0.5, 0.5, 0.5) # of the sample's box
const FAR := 1000.0 # smoke hangs under the box's ceiling: from 150 m its edge is still half a pixel off

var viewport: SubViewport
var camera: Camera3D
var environment: Environment


func shot(name: String) -> Image:
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(image, name)
	image.convert(Image.FORMAT_RGBAF)
	return image


func look(direction: Vector3, distance: float, orthographic: bool) -> void:
	camera.position = centre - direction * distance
	camera.look_at(centre, Vector3.UP)
	camera.near = maxf(0.05, distance - view_height * 6.0)
	camera.far = distance + view_height * 6.0
	if orthographic:
		camera.projection = Camera3D.PROJECTION_ORTHOGONAL
		camera.size = view_height
	else:
		camera.projection = Camera3D.PROJECTION_PERSPECTIVE
		camera.fov = rad_to_deg(2.0 * atan(view_height / 2.0 / distance))


# x the mean difference over all pixels, y the largest one.
func difference(first: Image, second: Image) -> Vector2:
	var total := 0.0
	var largest := 0.0
	for y in first.get_height():
		for x in first.get_width():
			var a := first.get_pixel(x, y)
			var b := second.get_pixel(x, y)
			var d := maxf(absf(a.r - b.r), maxf(absf(a.g - b.g), absf(a.b - b.b)))
			total += d
			largest = maxf(largest, d)
	return Vector2(total / (first.get_width() * first.get_height()), largest)


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	viewport = make_viewport()
	viewport.transparent_bg = false
	camera = viewport.get_child(0) as Camera3D
	environment = Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	camera.environment = environment
	var player: Variant = load_player(viewport)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://Fluid3DSmoke.lfxp")) == 0, "The sample loads: " + player.get_gpu_error()):
		return
	player.set_process_internal(false)
	for frame in range(66):
		if not check(player._advance(1.0 / 30.0) == 0, "The sample advances: " + player.get_gpu_error()):
			return
		if frame % 5 == 4: # not all steps in one frame: see fluid_2d_place_smoke.gd
			await process_frame
	var passed := await colour()
	passed = await parallel_rays() and passed
	if not check(passed, "a Fluid 3D is drawn as its settings and its camera say"):
		return
	print("PASS Fluid 3D camera and colour (Godot)")
	quit(0)


# Over black and over grey: what the grey adds is the light that comes through, 1 - alpha. The picture over black divided by
# alpha is the smoke's own colour: the sample's white, times the shader's constant light on it. A dark grey and thin smoke, so
# that light that is twice as bright is not cut at white (over white it would look right).
func colour() -> bool:
	look(Vector3.FORWARD, 3.0, false)
	var black: Image = await shot("smoke-on-black")
	environment.background_color = Color(0.4, 0.4, 0.4)
	var grey: Image = await shot("smoke-on-grey")
	environment.background_color = Color.BLACK
	var expected := 0.55 + 0.45 * (Vector3(0.35, 1.0, 0.25).normalized().y * 0.5 + 0.5)
	var behind := grey.get_pixel(2, 2).srgb_to_linear().g
	var total := 0.0
	var count := 0
	for y in HEIGHT:
		for x in WIDTH:
			var light := black.get_pixel(x, y).srgb_to_linear().g
			var alpha := 1.0 - (grey.get_pixel(x, y).srgb_to_linear().g - light) / behind
			if alpha > 0.2 and alpha < 0.4:
				total += light / alpha
				count += 1
	var measured := total / maxi(count, 1)
	print("OBS: the smoke's colour is %.3f, expected %.3f, over %d pixels" % [measured, expected, count])
	if count < 100:
		printerr("FAIL: only %d pixels to measure the smoke's colour" % count)
		return false
	if absf(measured - expected) > 0.05:
		printerr("FAIL: the smoke is %.2f times as bright as its settings say" % (measured / expected))
		return false
	return true


func parallel_rays() -> bool:
	var passed := true
	for direction: Vector3 in [Vector3.FORWARD, Vector3(-0.5, -0.4, -0.75).normalized()]:
		look(direction, FAR, false)
		var wanted: Image = await shot("perspective-far")
		for distance: float in [2.0, 40.0]:
			look(direction, distance, true)
			var shown: Image = await shot("orthographic-%d" % int(distance))
			var off := difference(wanted, shown)
			print("OBS: orthographic from %.0f m against perspective from %.0f m | mean %.4f largest %.4f" % [distance, FAR, off.x, off.y])
			if off.x > 0.0005 or off.y > 0.1:
				printerr("FAIL: an orthographic camera %.0f m away draws the fluid differently: mean %.4f, largest %.4f" % [distance, off.x, off.y])
				passed = false
	return passed
