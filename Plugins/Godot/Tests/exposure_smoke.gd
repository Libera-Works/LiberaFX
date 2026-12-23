extends SceneTree

# #284: light that does not depend on the exposure. Two SubViewports show one world; the second camera's CameraAttributes
# have an exposure multiplier of 4.
#   - Godot does not apply it to an unshaded material, so a Procedural Material has the same colour in both views, whatever its
#     Exposure Compensation (exposure-follows.lfxp: 0, exposure-free.lfxp: 1), as the documentation says.
#   - A project's own lit material follows it with its EMISSION, and with exposure.gdshaderinc it does not.
#   - The Compatibility renderer applies no camera exposure to EMISSION and reads it as an sRGB value: the same colour in both
#     views, with the helper too.
const SIZE := Vector2i(240, 80)
const RED := 0.2
const SHADER := """shader_type spatial;
#include "res://addons/liberafx/shaders/params/exposure.gdshaderinc"
uniform float compensation;
void fragment() { ALBEDO = vec3(0.0); EMISSION = LiberaExposure(vec3(0.2, 0.1, 0.05), compensation); }
"""
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> void:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var world := World3D.new()
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.background_color = Color.BLACK
	world.environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var views := []
	for index in 2:
		var viewport := SubViewport.new()
		viewport.size = SIZE
		viewport.world_3d = world
		viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
		root.add_child(viewport)
		var camera := Camera3D.new()
		camera.projection = Camera3D.PROJECTION_ORTHOGONAL
		camera.size = 2.0
		if index == 1:
			camera.attributes = CameraAttributesPractical.new()
			camera.attributes.exposure_multiplier = 4.0
		viewport.add_child(camera)
		camera.look_at_from_position(Vector3(0, 0, 5), Vector3.ZERO)
		camera.make_current()
		views.append(viewport)
	# From left to right: compensation 0 and 1 of our material, then of the engine material.
	# Compatibility shows our material's linear colours too dark, whatever the exposure (#421), so it is not measured there.
	var compatibility := RenderingServer.get_current_rendering_method() == "gl_compatibility"
	var players := []
	for file: String in [] if compatibility else ["exposure-follows.lfxp", "exposure-free.lfxp"]:
		var owner := Node3D.new()
		owner.position.x = -2.1 + 1.4 * players.size()
		views[0].add_child(owner)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		owner.add_child(player)
		var package := FileAccess.get_file_as_bytes("res://" + file)
		check(not package.is_empty() and player._play_package(package) == 0, file + " plays")
		player.set_process(false)
		players.append(player)
	var shader := Shader.new()
	shader.code = SHADER
	for compensation in 2:
		var quad := MeshInstance3D.new()
		quad.mesh = QuadMesh.new()
		quad.position.x = 0.7 + 1.4 * compensation
		var material := ShaderMaterial.new()
		material.shader = shader
		material.set_shader_parameter("compensation", float(compensation))
		quad.material_override = material
		views[0].add_child(quad)
	for frame in 8:
		for player: Variant in players:
			player._advance(1.0 / 60.0)
		await process_frame
	await RenderingServer.frame_post_draw
	for index in 2:
		var image: Image = views[index].get_texture().get_image()
		load("res://liberafx_test_capture.gd").save(image, "view-%d" % index)
		var exposure := 4.0 if index == 1 and not compatibility else 1.0
		var own := Color(RED, 0, 0).srgb_to_linear().r if compatibility else RED
		if not compatibility:
			expect(image, index, -2.1, RED, "a Procedural Material with compensation 0: Godot applies no camera exposure to it")
			expect(image, index, -0.7, RED, "a Procedural Material with compensation 1")
		expect(image, index, 0.7, own * exposure, "a lit engine material with compensation 0, the camera's exposure being %.0f here" % exposure)
		expect(image, index, 2.1, own, "a lit engine material with compensation 1 (exposure.gdshaderinc)")
	for player: Variant in players:
		player.stop()
	if failures == 0:
		print("PASS: Godot: exposure.gdshaderinc takes the camera's exposure out, and Procedural Materials have none")
	quit(1 if failures else 0)


# The view is 6 m wide.
func expect(image: Image, view: int, x: float, wanted: float, what: String) -> void:
	var red := image.get_pixel(int((x / 6.0 + 0.5) * SIZE.x), SIZE.y / 2).srgb_to_linear().r
	print("OBS: view %d, %s: red %.3f, expected %.3f" % [view, what, red, wanted])
	check(absf(red - wanted) <= wanted * 0.06, "view %d, %s: red %.3f, expected %.3f" % [view, what, red, wanted])
