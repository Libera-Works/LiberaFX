extends SceneTree

# #181: a GPU Ribbon Renderer takes its look through the Material pin on the GPU Particle. With an Engine Material
# (a ShaderMaterial that includes libera_metaball.gdshaderinc, red here) the strips the GPU builds are expanded into a
# surface drawn with it; a Procedural Material runs in the strip's pixels (#341). Both must show on screen.
# #378: then ribbon-width-*.lfxp, a white ribbon of Size 0.4 along +Y each, are measured in a flat picture: the GPU strip and
# its surfaces are 0.4 m wide, as the CPU ribbon is. #494: slant-* have a Width Direction that shows 0.6 of the width.
# #517: attributes-cpu takes its width and its white from custom attributes of red, wider particles.
# Fixtures: CommentImageSmokeTests --topology-fixtures <dir> (gpu-ribbon-engine.lfxp, gpu-ribbon-procedural.lfxp, ribbon-width-*.lfxp).
# Needs a RenderingDevice: run windowed (not --headless).

const METABALL_INCLUDE := "res://addons/liberafx/shaders/libera_metaball.gdshaderinc"
const ENGINE_MATERIAL := "/Game/LiberaTests/M_RibbonSurface"


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	RenderingServer.set_default_clear_color(Color.BLACK) # lit pixels are the effect's
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	if not await capture("res://gpu-ribbon-engine.lfxp", true):
		return
	if not await capture("res://gpu-ribbon-procedural.lfxp", false):
		return
	const METRES := 4.0 # the picture's height
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = METRES
	var cpu := 0.0
	for kind in ["cpu", "gpu-strip", "gpu-engine", "gpu-procedural", "slant-cpu", "slant-gpu-strip", "slant-gpu-procedural", "attributes-cpu"]:
		var wanted := 0.24 if kind.begins_with("slant") else 0.4
		var width := await measure("res://ribbon-width-" + kind + ".lfxp", kind == "gpu-engine", METRES)
		if width < 0.0:
			return
		if kind.ends_with("cpu"):
			cpu = width
		if not check(absf(width - wanted) < 0.04 and absf(width - cpu) < 0.03,
				"%s: %.3f m wide, not %.2f; the CPU ribbon %.3f m" % [kind, width, wanted, cpu]):
			return
	print("GPU_RIBBON_MATERIAL_SMOKE_PASS")
	quit(0)


func capture(path: String, engine: bool) -> bool:
	var label := path.get_file().get_basename()
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	if engine and not bind_red(player, label):
		return false
	var bytes := FileAccess.get_file_as_bytes(path)
	if not check(not bytes.is_empty(), label + ": fixture exists"):
		return false
	if not check(player._play_package(bytes) == 0, label + ": play " + player.get_gpu_error()):
		return false
	for frame in 60:
		await process_frame
	await RenderingServer.frame_post_draw
	var picture := root.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(picture, "picture")
	picture.save_png("res://" + label + ".png")
	var red := 0
	var lit := 0
	var blue := 0
	for y in picture.get_height():
		for x in picture.get_width():
			var color := picture.get_pixel(x, y)
			if color.r > 0.6 and color.g < 0.2 and color.b < 0.2:
				red += 1
			if color.r + color.g + color.b > 0.12:
				lit += 1
			if color.b > 0.3:
				blue += 1
	print("OBS: ", label, " lit=", lit, " red=", red, " blue=", blue)
	if not check(player.get_gpu_error() == "", label + ": no GPU error: " + player.get_gpu_error()):
		return false
	if engine:
		if not check(red > 50, label + ": the Engine Material draws the ribbon surface"):
			return false
		# The effect draws its particles as blue sprites too, on instances that the GPU builds; the ribbon has no blue.
		if not check(blue > 100, label + ": the sprites on the ribbon's points are visible (%d blue pixels)" % blue):
			return false
	elif not check(lit > 50, label + ": the Procedural Material's ribbon is visible"):
		return false
	player.stop()
	player.queue_free()
	for frame in 5:
		await process_frame
	return true


func bind_red(player: Variant, label: String) -> bool:
	var shader := Shader.new()
	shader.code = "shader_type spatial;\nrender_mode unshaded, cull_disabled;\n#include \"" + METABALL_INCLUDE + \
			"\"\nvoid vertex() { LIBERA_METABALL_VERTEX }\nvoid fragment() { ALBEDO = vec3(1.0, 0.0, 0.0); }\n"
	var material := ShaderMaterial.new()
	material.shader = shader
	return check(player.set_material_binding(ENGINE_MATERIAL, material) == 0, label + ": bind the Engine Material")


# Metres of the picture's middle line, one metre above the origin, that are lit; -1 after a failure.
func measure(path: String, engine: bool, metres: float) -> float:
	var label := path.get_file().get_basename()
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	if engine and not bind_red(player, label):
		return -1.0
	var bytes := FileAccess.get_file_as_bytes(path)
	if not check(not bytes.is_empty(), label + ": fixture exists"):
		return -1.0
	if not check(player._play_package(bytes) == 0, label + ": play " + player.get_gpu_error()):
		return -1.0
	for frame in 180: # particles above and below the line
		await process_frame
	await RenderingServer.frame_post_draw
	var picture := root.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(picture, label)
	var lit := 0
	for x in picture.get_width():
		var color := picture.get_pixel(x, picture.get_height() / 2)
		if (color.r if engine else color.g) > 0.25: # only the Engine Material is red
			lit += 1
	var width := lit * metres / picture.get_height()
	print("OBS: ", label, " width=%.3f m" % width)
	if not check(player.get_gpu_error() == "", label + ": no GPU error: " + player.get_gpu_error()):
		return -1.0
	player.stop()
	player.queue_free()
	for frame in 5:
		await process_frame
	return width


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("GPU_RIBBON_MATERIAL_SMOKE_FAIL: " + message)
		quit(1)
	return condition
