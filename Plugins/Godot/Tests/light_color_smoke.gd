extends SceneTree

# #421: the colours of an effect are linear light, and every renderer of Godot shows the same picture of it. The Compatibility
# renderer takes sRGB values in ALBEDO, so linear light that is not converted looks too dark there. One light, (1, 0.36, 0.03), through
# every draw that the renderer has, beside materials of the engine. Fixtures: Tests/MaterialParameterFixtures.Light.cs.
const LIGHT := Color(1.0, 0.36, 0.03)
const TEXTURE := "/Game/LiberaTests/T_Light"
const COLUMN := 160 # pixels; two metres
const RECIPE := """shader_type spatial;
render_mode unshaded;
#include "res://addons/liberafx/shaders/libera_color.gdshaderinc"
uniform sampler2D Texture : source_color;
void fragment() { ALBEDO = LiberaOutput(LiberaLinear(texture(Texture, UV).rgb) * 0.5); }
"""
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func shape(view: Node, mesh: Mesh, column: int, material: Material) -> void:
	var instance := MeshInstance3D.new()
	instance.mesh = mesh
	instance.material_override = material
	instance.position.x = column * 2.0
	view.add_child(instance)


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var texel := Image.create(4, 4, false, Image.FORMAT_RGBA8)
	texel.fill(LIGHT.linear_to_srgb())
	var texture := ImageTexture.create_from_image(texel)
	var full := LIGHT.linear_to_srgb()
	var half := (LIGHT * 0.5).linear_to_srgb()
	var bright := (LIGHT * 4.0).linear_to_srgb().clamp()
	# From left to right: what, and its colour on the screen.
	var wanted := {"the engine's unshaded material": full, "a material with libera_color.gdshaderinc": half,
		"direct-sprite": full, "direct-sprite-additive": full, "direct-sprite-opaque": full, "direct-sprite-masked": full, "direct-sprite-bright": bright,
		"direct-sprite-default": full, "direct-sprite-texture": half, "direct-model": full, "direct-ribbon": full, "direct-ribbon-default": full, "direct-metaball": full}
	if RenderingServer.get_rendering_device() != null: # Compatibility leaves GPU particles out
		for renderer: String in ["gpu-sprite", "gpu-model", "gpu-ribbon", "gpu-metaball"]:
			wanted[renderer] = full
	var lit := wanted.size() # the last two columns: the engine's lit sphere and the built-in metaball
	var names := wanted.keys() + ["the engine's lit material", "direct-metaball-default"]
	var view := SubViewport.new()
	view.size = Vector2i(names.size() * COLUMN, 2 * COLUMN)
	view.own_world_3d = true
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(view)
	var world := WorldEnvironment.new()
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.background_color = Color.BLACK
	world.environment.ambient_light_source = Environment.AMBIENT_SOURCE_DISABLED
	view.add_child(world)
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 4.0
	view.add_child(camera)
	camera.look_at_from_position(Vector3(names.size() - 1, 0, 10), Vector3(names.size() - 1, 0, 0))
	camera.make_current()
	view.add_child(DirectionalLight3D.new()) # along the view
	var plain := StandardMaterial3D.new()
	plain.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	plain.albedo_color = full
	shape(view, QuadMesh.new(), 0, plain)
	var recipe := ShaderMaterial.new()
	recipe.shader = Shader.new()
	recipe.shader.code = RECIPE
	recipe.set_shader_parameter("Texture", texture)
	shape(view, QuadMesh.new(), 1, recipe)
	var shaded := StandardMaterial3D.new()
	shaded.albedo_color = full
	shape(view, SphereMesh.new(), lit, shaded)
	var players := []
	for column in names.size():
		var package := FileAccess.get_file_as_bytes("res://light-%s.lfxp" % names[column]) if "-" in names[column] else PackedByteArray()
		if package.is_empty():
			check(not "-" in names[column], names[column] + ": its package is there")
			continue
		var owner := Node3D.new()
		owner.position.x = column * 2.0
		view.add_child(owner)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		owner.add_child(player)
		player.set_texture_binding(TEXTURE, texture)
		check(player._play_package(package) == 0, names[column] + " plays")
		player.set_process_internal(false)
		players.append(player)
	for frame in 80: # a GPU particle is born every second
		for player: Variant in players:
			player._advance(1.0 / 60.0)
		await process_frame
	await RenderingServer.frame_post_draw
	var image: Image = view.get_texture().get_image()
	image.convert(Image.FORMAT_RGBA8)
	load("res://liberafx_test_capture.gd").save(image, "light")
	for column in lit:
		var shown := most(image, column)
		print("OBS %s | %s: %s" % [RenderingServer.get_current_rendering_method(), names[column], text(shown)])
		check(near(shown, wanted[names[column]]), "%s shows %s, not %s" % [names[column], text(shown), text(wanted[names[column]])])
	var engine := brightest(image, lit)
	var ours := brightest(image, lit + 1)
	print("OBS %s | lit: the engine's sphere %s, the built-in metaball %s" % [RenderingServer.get_current_rendering_method(), text(engine), text(ours)])
	check(engine.g > 0.3 and near(ours, engine), "the built-in metaball is lit as the engine's sphere: %s, not %s" % [text(ours), text(engine)])
	for player: Variant in players:
		player.stop()
	if failures == 0:
		print("PASS: every draw shows its linear light")
	quit(1 if failures else 0)


# The most frequent colour of a column that is not the background.
func most(image: Image, column: int) -> Color:
	var count := {}
	for y in image.get_height():
		for x in range(column * COLUMN, (column + 1) * COLUMN):
			var shown := image.get_pixel(x, y)
			if shown.r > 0.2:
				count[shown] = count.get(shown, 0) + 1
	var found := Color.BLACK
	for shown: Color in count:
		if count[shown] > count.get(found, 0):
			found = shown
	return found


func brightest(image: Image, column: int) -> Color:
	var found := Color.BLACK
	for y in image.get_height():
		for x in range(column * COLUMN, (column + 1) * COLUMN):
			var shown := image.get_pixel(x, y)
			if shown.r + shown.g + shown.b > found.r + found.g + found.b:
				found = shown
	return found


# Three steps of 255: Compatibility converts to linear and back with approximations, and Mobile's target has 10 bits. Light that is
# not converted is 27 steps or more away.
func near(shown: Color, wanted: Color) -> bool:
	return maxf(absf(shown.r - wanted.r), maxf(absf(shown.g - wanted.g), absf(shown.b - wanted.b))) < 3.5 / 255.0


func text(color: Color) -> String:
	return "(%d, %d, %d)" % [color.r8, color.g8, color.b8]
