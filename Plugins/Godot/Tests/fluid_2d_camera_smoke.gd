extends "res://fluid_3d_camera_smoke.gd"

# The Fluid 2D water surface under an orthographic camera (docs/design/fluid-3d.md §5): every pixel looks along the same
# direction, so the Fresnel edge and the highlight are those of a perspective camera very far away.
# Stage shallow-water-source.lfxp next to this script.

const SIDE := 1000.0 # of the fixture's water


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	view_height = SIDE * 0.5
	centre = Vector3.ZERO
	viewport = make_viewport()
	viewport.transparent_bg = false
	camera = viewport.get_child(0) as Camera3D
	environment = Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	camera.environment = environment
	var player: Variant = load_player(viewport)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://shallow-water-source.lfxp")) == 0, "The water loads: " + player.get_gpu_error()):
		return
	player.set_process_internal(false)
	for frame in range(60):
		if not check(player._advance(1.0 / 60.0) == 0, "The water advances: " + player.get_gpu_error()):
			return
		if frame % 5 == 4: # not all steps in one frame: see fluid_2d_place_smoke.gd
			await process_frame
	var direction := Vector3(0.3, -0.3, -0.9).normalized()
	look(direction, SIDE * 1000.0, false)
	var wanted: Image = await shot("water-perspective-far")
	look(direction, SIDE, true)
	var shown: Image = await shot("water-orthographic")
	var off := difference(wanted, shown)
	print("OBS: the water, orthographic against perspective from far away | mean %.4f largest %.4f" % [off.x, off.y])
	if not check(wanted.get_pixel(WIDTH / 2, HEIGHT / 2).b > 0.1, "The water is in the picture"):
		return
	if not check(off.x < 0.002, "an orthographic camera draws the water as a camera far away does (mean %.4f)" % off.x):
		return
	print("PASS Fluid 2D orthographic camera (Godot)")
	quit(0)
