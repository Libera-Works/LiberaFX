extends SceneTree

# Sprites through materials (docs/design/sprite-materials.md): the compiler's CPU and GPU sprite
# sequence and composition fixtures (--particle-sprite) draw unit quad instances with the built-in
# default sprite material, whose Texture is the bound atlas and whose flipbook comes from the
# instance channels. The atlas (atlas.png) must render, the sequence must change cells over time, and the
# composition's parts must stand at their authored place, size and turn, the front part over the back part.
# Needs a real window (GPU sprites); set LIBERAFX_PIXEL_ARTIFACTS to keep the captures.
const SIZE := Vector2i(256, 256)
const ATLAS := "/Game/LiberaTests/ParticleSpriteAtlas.ParticleSpriteAtlas"
const INCLUDE := "res://addons/liberafx/shaders/libera_sprite.gdshaderinc"
# The composition at its start and from its second key on: each colour's rectangle in metres (+Y up).
const PARTS_START := {"red": Rect2(-0.15, -0.1, 0.3, 0.2), "gold": Rect2(-0.35, -0.05, 0.3, 0.3)}
const PARTS_LATER := {"blue": Rect2(-0.1, -0.2, 0.2, 0.4), "gold": Rect2(0.125, -0.25, 0.15, 0.3)}
const VIEW := 3.0
var artifact_dir := ""


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	artifact_dir = OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	if not check(DisplayServer.get_name() != "headless", "A real display backend is required"):
		return
	if not check(include_compiles(), "The Libera sprite include compiles in a user ShaderMaterial"):
		return
	for name in ["cpu-sequence", "cpu-composition", "gpu-sequence", "gpu-composition"]:
		if not await exercise(name):
			return
	print("PASS: Godot CPU and GPU sprites draw quads with their material, atlas and flipbook")
	quit(0)


# A user Engine Material: the shipped include, LIBERA_SPRITE_VERTEX and the fragment helpers.
func include_compiles() -> bool:
	if not FileAccess.file_exists(INCLUDE):
		push_error("Stage shaders/libera_sprite.gdshaderinc at " + INCLUDE)
		return false
	var shader := Shader.new()
	shader.code = """shader_type spatial;
render_mode unshaded, cull_disabled;
#include "%s"
uniform sampler2D Texture : source_color, hint_default_white;
void vertex() { LIBERA_SPRITE_VERTEX }
void fragment() {
	vec2 uv_a; vec2 uv_b; float blend;
	LiberaFlipbookUV(UV, uv_a, uv_b, blend);
	vec4 value = LiberaFlipbookSample(Texture, UV) * LiberaColor();
	ALBEDO = value.rgb * (1.0 + LiberaFlipbookPhase() * 0.0 + LiberaRandom() * 0.0 + LiberaNormalizedAge() * 0.0);
	ALPHA = value.a;
}
""" % INCLUDE
	var names := []
	for uniform in shader.get_shader_uniform_list():
		names.append(str(uniform.get("name", "")))
	return names.has("libera_sprite_data") and names.has("Texture")


func exercise(name: String) -> bool:
	var package := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
	if not check(not package.is_empty(), name + ": compiler fixture exists"):
		return false
	var atlas := Image.load_from_file(ProjectSettings.globalize_path("res://atlas.png"))
	if not check(atlas != null and not atlas.is_empty(), name + ": atlas.png exists"):
		return false
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	viewport.world_3d.environment = environment
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = VIEW
	camera.position = Vector3(0, 0, 10)
	viewport.add_child(camera)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	if not check(player != null, name + ": extension class loaded"):
		return false
	viewport.add_child(player)
	if not check(player._play_package(package) != 0 and not player.is_playing(),
			name + ": the material's Texture must be bound"):
		return false
	if not check(player.set_texture_binding(ATLAS, ImageTexture.create_from_image(atlas)) == 0 and
			player._play_package(package) == 0, name + ": package plays with its atlas bound"):
		return false
	player.set_process_internal(false)
	# GPU fixtures emit one particle per second: the first one appears after 1 s (as the Unity test).
	var first := await advance_and_capture(player, viewport, (61.0 if name.begins_with("gpu") else 1.0) / 60.0, name + "-a")
	var second := await advance_and_capture(player, viewport, 0.55, name + "-b")
	player.stop()
	player.queue_free()
	viewport.queue_free()
	if not check(first.count > 20 and second.count > 20, name + ": the sprite quad renders the atlas"):
		return false
	if name.ends_with("sequence") and not check(first.color.distance_to(second.color) > 0.02,
			name + ": the flipbook moves to another cell over time"):
		return false
	if name.ends_with("composition"):
		if not parts_stand(first.parts, PARTS_START, name + " at its start"):
			return false
		if not check(first.parts.red.filled < 0.9,
				"%s: the front part hides a piece of the back part (red fills %.2f of its rectangle)" %
				[name, first.parts.red.filled]):
			return false
		if not parts_stand(second.parts, PARTS_LATER, name + " after its second key"):
			return false
	return true


func parts_stand(seen: Dictionary, expected: Dictionary, label: String) -> bool:
	for colour in seen:
		var part: Dictionary = seen[colour]
		if not expected.has(colour):
			if not check(part.count < 20, "%s: %s is not shown (%d pixels)" % [label, colour, part.count]):
				return false
			continue
		var want: Rect2 = expected[colour]
		var box: Rect2 = part.box
		# Two frames of movement, one pixel and the atlas' filtered edge.
		if not check(part.count > 0 and absf(box.position.x - want.position.x) < 0.04 and
				absf(box.position.y - want.position.y) < 0.04 and
				absf(box.end.x - want.end.x) < 0.04 and absf(box.end.y - want.end.y) < 0.04,
				"%s: %s fills %s (seen %s)" % [label, colour, want, box]):
			return false
	return true


func advance_and_capture(player: Variant, viewport: SubViewport, seconds: float, label: String) -> Dictionary:
	var steps := maxi(1, int(round(seconds * 60.0)))
	for i in range(steps):
		player._advance(seconds / steps)
		await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(image, "image")
	var result := {"count": 0, "color": Vector3.ZERO}
	var parts := {}
	for colour in ["red", "blue", "gold"]:
		parts[colour] = {"count": 0, "low": Vector2i(SIZE), "high": Vector2i.ZERO}
	for y in range(image.get_height()):
		for x in range(image.get_width()):
			var color := image.get_pixel(x, y)
			if maxf(color.r, maxf(color.g, color.b)) > 0.1:
				result.count += 1
				result.color += Vector3(color.r, color.g, color.b)
			var colour := ""
			if color.r > 0.4 and color.b < 0.2:
				colour = "gold" if color.g > 0.4 else ("red" if color.g < 0.2 else "")
			elif color.b > 0.4 and color.r < 0.2 and color.g < 0.2:
				colour = "blue"
			if colour != "":
				parts[colour].count += 1
				parts[colour].low = parts[colour].low.min(Vector2i(x, y))
				parts[colour].high = parts[colour].high.max(Vector2i(x + 1, y + 1))
	if result.count > 0:
		result.color /= result.count
	for part in parts.values():
		var size: Vector2 = Vector2(part.high - part.low) * VIEW / SIZE.y
		part.box = Rect2(part.low.x * VIEW / SIZE.y - VIEW / 2, VIEW / 2 - part.high.y * VIEW / SIZE.y, size.x, size.y)
		part.filled = part.count / maxf(1.0, (part.high.x - part.low.x) * (part.high.y - part.low.y)) if part.count > 0 else 0.0
	result.parts = parts
	if not artifact_dir.is_empty():
		image.save_png(artifact_dir.path_join(label + ".png"))
	print("OBS ", label, ": ", result)
	return result


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
