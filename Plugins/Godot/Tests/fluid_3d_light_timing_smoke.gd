extends "res://fluid_smoke.gd"

# What the light on a Fluid 3D costs (#349, docs/design/fluid-3d-light.md): the two lit samples in the middle of their life,
# standing still, in a 1280 x 720 picture that they fill about as in the captures. Wall-clock ms per frame, vsync off:
# "unlit" the same package with the light switched off, "lit" with a light that stands still (the light grid is kept),
# "turning" with a light that turns (the grid is made again in every frame, as it is while the smoke moves), "coarse" the same with
# the coarse grid.
# The milliseconds count only from a run under the measure lock.
const FRAMES := 600
const Blocks := preload("res://package_blocks.generated.gd")
const CENTRE := Vector3(0.5, 0.7, -0.5) # of the smoke: the box starts at the origin, and Godot looks along -Z

var viewport: SubViewport
var camera: Camera3D
var environment: Environment
var sun: DirectionalLight3D
var player: Variant


func measure(turning_light: bool) -> float:
	var start := 0
	for frame in FRAMES + 120: # the first ones warm up
		if frame == 120:
			start = Time.get_ticks_usec()
		if turning_light:
			turn_sun(sun, 20.0 + frame % 90)
		player._advance(0.0)
		await process_frame
	return (Time.get_ticks_usec() - start) / 1000.0 / FRAMES


func pictures() -> void:
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	viewport.size = Vector2i(1280, 720)
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	look(0.0)
	for sample: String in ["Fluid3DThickSmoke", "Fluid3DExplosion"]:
		for kind: String in ["unlit", "lit", "turning", "coarse", "unlit", "lit", "turning", "coarse"]:
			if not await start(sample, 60, kind != "unlit", kind == "coarse"):
				return
			turn_sun(sun, 20.0)
			print("OBS: %s %s: %.3f ms per frame" % [sample, kind, await measure(kind in ["turning", "coarse"])])


# 0: from the right of the picture, 90: from the camera, 180: from the left.
func turn_sun(light: DirectionalLight3D, degrees: float) -> void:
	var angle := deg_to_rad(degrees)
	light.look_at_from_position(Vector3.ZERO, -Vector3(cos(angle), 0.45, sin(angle)).normalized(), Vector3.UP)


func look(degrees: float) -> void:
	var angle := deg_to_rad(degrees)
	camera.position = CENTRE + Vector3(sin(angle), 0.06, cos(angle)) * 2.8
	camera.look_at(CENTRE, Vector3.UP)


# lit false: the same package with its light switched off, to compare with. coarse: with the coarse grid.
func start(sample: String, frames: int, lit: bool = true, coarse: bool = false) -> bool:
	var bytes := FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")
	if not lit:
		var places := Blocks.places(bytes, Blocks.LFGE, "GpuFluidLight", "source")
		if not check(not places.is_empty(), sample + " has a light to switch off"):
			return false
		for place in places:
			bytes.encode_u32(place, 0) # None
	if coarse:
		for place in Blocks.places(bytes, Blocks.LFGE, "GpuFluidLight", "detail"):
			bytes.encode_u32(place, 1) # Coarse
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
	await pictures()
	quit(0)
