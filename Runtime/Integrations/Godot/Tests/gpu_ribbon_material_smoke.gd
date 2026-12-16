extends SceneTree

# #181: a GPU Ribbon Renderer takes its look through the Material pin on the GPU Particle. With an Engine Material
# (a ShaderMaterial that includes libera_metaball.gdshaderinc, red here) the strips the GPU builds are expanded into a
# surface drawn with it; with a Procedural Material the strip pass samples its texture. Both must show on screen.
# Fixtures: CommentImageSmokeTests --topology-fixtures <dir> (gpu-ribbon-engine.lfxp, gpu-ribbon-procedural.lfxp).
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
	print("GPU_RIBBON_MATERIAL_SMOKE_PASS")
	quit(0)


func capture(path: String, engine: bool) -> bool:
	var label := path.get_file().get_basename()
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	if engine:
		var shader := Shader.new()
		shader.code = "shader_type spatial;\nrender_mode unshaded, cull_disabled;\n#include \"" + METABALL_INCLUDE + \
				"\"\nvoid vertex() { LIBERA_METABALL_VERTEX }\nvoid fragment() { ALBEDO = vec3(1.0, 0.0, 0.0); }\n"
		var material := ShaderMaterial.new()
		material.shader = shader
		if not check(player.set_material_binding(ENGINE_MATERIAL, material) == 0, label + ": bind the Engine Material"):
			return false
	var bytes := FileAccess.get_file_as_bytes(path)
	if not check(not bytes.is_empty(), label + ": fixture exists"):
		return false
	if not check(player.play_package(bytes) == 0, label + ": play " + player.get_gpu_error()):
		return false
	for frame in 60:
		await process_frame
	await RenderingServer.frame_post_draw
	var picture := root.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(picture, "picture")
	picture.save_png("res://" + label + ".png")
	var red := 0
	var lit := 0
	for y in picture.get_height():
		for x in picture.get_width():
			var color := picture.get_pixel(x, y)
			if color.r > 0.6 and color.g < 0.2 and color.b < 0.2:
				red += 1
			if color.r + color.g + color.b > 0.12:
				lit += 1
	print("OBS: ", label, " lit=", lit, " red=", red)
	if not check(player.get_gpu_error() == "", label + ": no GPU error: " + player.get_gpu_error()):
		return false
	if engine:
		if not check(red > 50, label + ": the Engine Material draws the ribbon surface"):
			return false
	elif not check(lit > 50, label + ": the Procedural Material's strips are visible"):
		return false
	player.stop()
	player.queue_free()
	for frame in 5:
		await process_frame
	return true


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("GPU_RIBBON_MATERIAL_SMOKE_FAIL: " + message)
		quit(1)
	return condition
