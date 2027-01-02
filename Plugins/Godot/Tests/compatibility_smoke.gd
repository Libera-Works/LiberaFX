extends SceneTree

# The Compatibility renderer has no RenderingDevice: GPU particles and fluids are left out, and the CPU parts play.
# - emitter-delta.lfxp: a CPU and a GPU particle in one effect. It plays, the CPU particle lives, nothing is on the GPU.
# - material-right.lfxp and material-dye.lfxp: a Procedural Material that reads the velocity or the colour of a fluid.
# - generated-ribbon.lfxp: a ribbon that shows a fluid's texture. It plays, and the ribbon is not drawn (not white).
# - liberafx_renderer_check.gd: what the importers say, for each renderer of a project.
# - CpuFountain.lfxp and ToonFlame.lfxp: a still texture, and one that moves as well. #645: without files both play, without the pictures.
# Fixtures: LiberaFx.Tests --emitter-delta-fixtures, --fluid-2d-fixtures and --particle-sample-fixtures.
const RendererCheck := preload("res://liberafx_renderer_check.gd")
var own := PackedStringArray([RendererCheck.OWN])
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		GDExtensionManager.load_extension(EXTENSION)
	check(RenderingServer.get_rendering_device() == null, "this renderer has no RenderingDevice")
	var sky := WorldEnvironment.new()
	sky.environment = Environment.new()
	sky.environment.background_mode = Environment.BG_COLOR
	sky.environment.background_color = Color.BLACK
	root.add_child(sky)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position.z = 10
	camera.make_current()

	var mixed: Node = await play("emitter-delta.lfxp")
	var numbers: Dictionary = mixed.call("get_statistics")
	check(int(numbers["cpu_particles"]) > 0, "the CPU particle lives: %s" % [numbers["cpu_particles"]])
	check(int(numbers["gpu_capacity"]) == 0, "nothing is on the GPU: %s" % [numbers["gpu_capacity"]])
	check(mixed.call("_play_package", FileAccess.get_file_as_bytes("res://emitter-delta.lfxp")) == 0, "it can start again")
	mixed.free()
	var ribbon: Node = await play("generated-ribbon.lfxp")
	await RenderingServer.frame_post_draw
	var image: Image = load("res://liberafx_test_capture.gd").save(root.get_texture().get_image(), "ribbon")
	check(brightest(image) < 0.01, "a ribbon without its fluid is not drawn")
	ribbon.free()
	# #488: a flame does not go out because the wind that bends it is left out.
	await seen("material-right.lfxp", camera, true, "a material that reads only the FieldOutput of a fluid stays, in still air")
	await seen("material-dye.lfxp", camera, false, "a material that reads the colour of a fluid is not drawn")

	var bytes := FileAccess.get_file_as_bytes("res://emitter-delta.lfxp")
	var said := RendererCheck.problem("res://a.lfxp", bytes, own, {})
	check(said.contains("res://a.lfxp") and said.contains("its GPU particles.") and said.contains("other parts"), "GPU particles: " + said)
	check(RendererCheck.problem("res://a.lfxp", bytes, [], {}).is_empty(), "nothing to say without Compatibility")
	said = RendererCheck.problem("res://a.lfxp", bytes, [RendererCheck.WEB], {})
	check(said.contains("Web exports, Compatibility") and not said.contains("Forward+"), "a browser: " + said)
	said = RendererCheck.problem("res://a.lfxp", bytes, [RendererCheck.PHONES, RendererCheck.WEB], {})
	check(said.contains("iOS exports and the renderer of Web exports") and said.contains("Forward+"), "phones and a browser: " + said)
	places()
	check(RendererCheck.problem("res://a.lfxp", PackedByteArray([1, 2, 3]), own, {}).is_empty(), "bytes that are no package")
	said = RendererCheck.problem("res://a.lfxp", FileAccess.get_file_as_bytes("res://generated-ribbon.lfxp"), own, {})
	check(said.contains("its fluids."), "fluids: " + said)
	said = RendererCheck.problem("res://a.lfxp", FileAccess.get_file_as_bytes("res://CpuCollideSparks.lfxp"), own, {})
	check(said.contains("its collisions with the scene (Collide Scene Depth)."), "scene depth: " + said)
	said = RendererCheck.problem("res://a.lfxp", FileAccess.get_file_as_bytes("res://HitFlash.lfxp"), own, {})
	check(said.contains("its post process and procedural textures (Glow_texture)."), "post process, and the texture that moves: " + said)
	textures()
	for file: String in ["CpuFountain.lfxp", "ToonFlame.lfxp"]:
		var effect: Node = await play(file)
		check(int(effect.call("get_statistics")["cpu_particles"]) > 0, file + ": its particles live without the picture")
		effect.free()
	if failures == 0:
		print("PASS: Compatibility leaves the GPU parts out")
	quit(1 if failures > 0 else 0)


# Which renderers of a project count: its own, the one for phones, and the one for Web only with an export preset.
func places() -> void:
	const COMPATIBILITY := "gl_compatibility"
	check(RendererCheck.places("forward_plus", "mobile", COMPATIBILITY, ["Windows Desktop"]).is_empty(), "a new project")
	# At an export only the renderer of its platform counts.
	var chosen := {RendererCheck.METHOD_SETTING: "forward_plus", RendererCheck.METHOD_SETTING + ".mobile": COMPATIBILITY, RendererCheck.METHOD_SETTING + ".web": COMPATIBILITY}
	var setting := func(name: String) -> String: return chosen[name]
	check(RendererCheck.export_places(["pc", "windows"], setting).is_empty(), "an export for Windows")
	check(RendererCheck.export_places(["mobile", "android"], setting) == PackedStringArray([RendererCheck.PHONES]), "an export for phones")
	check(RendererCheck.export_places(["web"], setting) == PackedStringArray([RendererCheck.WEB]), "an export for Web")
	chosen[RendererCheck.METHOD_SETTING + ".mobile"] = "mobile"
	check(RendererCheck.export_places(["mobile"], setting).is_empty(), "an export for phones with the Mobile renderer")
	chosen[RendererCheck.METHOD_SETTING] = COMPATIBILITY
	check(RendererCheck.export_places(["pc"], setting) == PackedStringArray([RendererCheck.OWN]), "a project with Compatibility")
	check(RendererCheck.places("forward_plus", "mobile", COMPATIBILITY, ["Web"]) == PackedStringArray([RendererCheck.WEB]), "a project for Web")
	check(RendererCheck.places("mobile", COMPATIBILITY, "", []) == PackedStringArray([RendererCheck.PHONES]), "Compatibility on phones")
	check(RendererCheck.places(COMPATIBILITY, COMPATIBILITY, COMPATIBILITY, ["Web"]) == own, "Compatibility everywhere")


# A still and a moving texture: named while no file shows them, with what an author sees then.
func textures() -> void:
	for file: String in ["CpuFountain.lfxp", "ToonFlame.lfxp"]:
		var bytes := FileAccess.get_file_as_bytes("res://" + file)
		var files := {}
		for texture: Dictionary in ClassDB.class_call_static("LiberaTextureAssets", "constant_textures", bytes):
			files["procedural:%s:%s" % [texture["node"], texture["content"]]] = PlaceholderTexture2D.new()
		check(not files.is_empty(), file + " has a still texture")
		var said := RendererCheck.problem("res://a.lfxp", bytes, own, {})
		check(said.contains("procedural textures (") and said.contains("read black, fully transparent, in its place"), file + ": " + said)
		said = RendererCheck.problem("res://a.lfxp", bytes, own, files)
		check(said.is_empty() == (file == "CpuFountain.lfxp"), file + " with files for the still ones: " + said)


func play(file: String) -> Node:
	var effect: Node = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(effect)
	var result: int = effect.call("_play_package", FileAccess.get_file_as_bytes("res://" + file))
	check(result == 0, "%s plays: %d %s" % [file, result, effect.call("get_gpu_error")])
	for frame in 20:
		await process_frame
	check(effect.call("get_state") == 2, "%s goes on playing: state %s" % [file, effect.call("get_state")])
	return effect


func seen(file: String, camera: Camera3D, drawn: bool, what: String) -> void:
	# The sprite of these fixtures stands at (1, 2, 3).
	camera.position = Vector3(1, 2, 5)
	var effect: Node = await play(file)
	await RenderingServer.frame_post_draw
	var image := root.get_texture().get_image()
	var middle := image.get_pixel(image.get_width() / 2, image.get_height() / 2).get_luminance()
	check((brightest(image) > 0.5) == drawn and (not drawn or middle > 0.5), "%s: middle %.3f, most %.3f" % [what, middle, brightest(image)])
	effect.free()
	camera.position = Vector3(0, 0, 10)


func brightest(image: Image) -> float:
	var most := 0.0
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			most = maxf(most, image.get_pixel(x, y).get_luminance())
	return most


func check(condition: bool, message: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
	return condition
