extends SceneTree

# The Compatibility renderer has no RenderingDevice: GPU particles and fluids are left out, and the CPU parts play.
# - emitter-delta.lfxp: a CPU and a GPU particle in one effect. It plays, the CPU particle lives, nothing is on the GPU.
# - generated-ribbon.lfxp: a ribbon that shows a fluid's texture. It plays, and the ribbon is not drawn (not white).
# - liberafx_renderer_check.gd: what the importers say, for each renderer of a project.
# - CpuFountain.lfxp and ToonFlame.lfxp: a still texture, and one that moves as well.
# Fixtures: LiberaFx.Tests --emitter-delta-fixtures, --fluid-2d-fixtures and --particle-sample-fixtures.
const RendererCheck := preload("res://liberafx_renderer_check.gd")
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

	var bytes := FileAccess.get_file_as_bytes("res://emitter-delta.lfxp")
	var said := RendererCheck.problem("res://a.lfxp", bytes, "gl_compatibility", {})
	check(said.contains("res://a.lfxp") and said.contains("its GPU particles.") and said.contains("other parts"), "GPU particles: " + said)
	check(RendererCheck.problem("res://a.lfxp", bytes, "forward_plus", {}).is_empty(), "nothing to say for Forward+")
	check(RendererCheck.problem("res://a.lfxp", bytes, "mobile", {}).is_empty(), "nothing to say for Mobile")
	check(RendererCheck.problem("res://a.lfxp", PackedByteArray([1, 2, 3]), "gl_compatibility", {}).is_empty(), "bytes that are no package")
	said = RendererCheck.problem("res://a.lfxp", FileAccess.get_file_as_bytes("res://generated-ribbon.lfxp"), "gl_compatibility", {})
	check(said.contains("its fluids."), "fluids: " + said)
	textures()
	if failures == 0:
		print("PASS: Compatibility leaves the GPU parts out")
	quit(1 if failures > 0 else 0)


# A still and a moving texture: named while no file shows them, and then the effect does not start.
func textures() -> void:
	for file: String in ["CpuFountain.lfxp", "ToonFlame.lfxp"]:
		var bytes := FileAccess.get_file_as_bytes("res://" + file)
		var files := {}
		for texture: Dictionary in ClassDB.class_call_static("LiberaTextureAssets", "constant_textures", bytes):
			files["procedural:%s:%s" % [texture["node"], texture["content"]]] = PlaceholderTexture2D.new()
		check(not files.is_empty(), file + " has a still texture")
		var said := RendererCheck.problem("res://a.lfxp", bytes, "gl_compatibility", {})
		check(said.contains("procedural textures (") and said.contains("does not start"), file + ": " + said)
		said = RendererCheck.problem("res://a.lfxp", bytes, "gl_compatibility", files)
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
