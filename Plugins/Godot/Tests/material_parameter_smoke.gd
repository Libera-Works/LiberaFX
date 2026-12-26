extends SceneTree

# #300 material parameters (docs/design/shared-materials.md, sections 4 to 6): four effects of one template at different
# places draw with one material, whose shader reads named parameters through shaders/params/parameters.gdshaderinc, and each
# particle shows its own values. Glow's green is the particle's height in its effect, and each effect is a quarter second
# older than the one before it, so a pixel says whose value it shows; Rim
# is in the Render Output with nothing wired to it, Heat is in the project's list only: both show their defaults. Also the
# Libera Parameter node in a Visual Shader, the parameters a project lacks, a material that cannot show any, and effects
# that use none of it. And the Particle Color of a Procedural Material: the colour the draw has after its Render Graph, for
# every renderer. Fixtures: Tests/MaterialParameterFixtures.cs.

const MATERIAL := "/Game/LiberaTests/M_Parameters"
const CUBE := "/Engine/BasicShapes/Cube.Cube"
const TEXTURE := "/Game/LiberaTests/T_Blue"
const PROJECT_FILE := "res://liberafx/params/studio.gdshaderinc"
const PLACES := [-3.0, -1.0, 1.0, 3.0]
# Left third Glow, middle third Rim, right third Heat; the bottom quarter ParticleTime.
const SHADER := "shader_type spatial;
render_mode unshaded, cull_disabled;
#include \"res://liberafx/params/studio.gdshaderinc\"
varying flat vec4 glow;
varying flat vec4 rim;
varying flat vec4 heat;
varying flat vec4 times;
varying vec2 place;
void vertex() {
	place = sign(VERTEX.xy) * 0.5 + 0.5; // a sprite's or a cube's corner
	glow = LIBERA_PARAMETER(studio_Glow);
	rim = LIBERA_PARAMETER(studio_Rim);
	heat = LIBERA_PARAMETER(studio_Heat);
	times = LIBERA_PARAMETER(libera_ParticleTime);
}
void fragment() {
	vec4 value = place.y < 0.25 ? vec4(times.x / 4.0, times.y, times.z / 8.0, 1.0)
		: place.x < 0.333 ? glow : place.x < 0.667 ? rim : heat;
	ALBEDO = value.rgb;
}
"

# What only a sprite has: on a model every one shows its default, and these lanes are 1 there.
const FLIPBOOK := "shader_type spatial;
render_mode unshaded, cull_disabled;
#include \"res://liberafx/params/studio.gdshaderinc\"
varying flat vec3 shown;
void vertex() {
	shown = vec3(LIBERA_PARAMETER(libera_FlipbookCurrent).w, LIBERA_PARAMETER(libera_FlipbookNext).z, LIBERA_PARAMETER(libera_FlipbookTime).z);
}
void fragment() { ALBEDO = shown; }
"

# #375, the world ports (docs/design/material-axes.md): in the world-* packages World Offset and World Direction are both the way from
# the particle to one place, WORLD_MARKER, in effect axes and metres. Each, added to the world position Godot gives, must arrive
# there: green, else red. bend 1 moves the vertices there too.
const WORLD_MARKER := Vector3(-0.5, 3.5, -1.5) # Tests/MaterialParameterFixtures.cs, WorldMarker, in Godot's axes
const WORLD_SHADER := "shader_type spatial;
render_mode unshaded, cull_disabled;
#include \"res://addons/liberafx/shaders/params/parameters.gdshaderinc\"
uniform vec3 markers[4];
uniform float bend = 0.0;
uniform bool pair = false;
varying flat vec3 shown;
varying vec3 offset_end;
varying vec3 direction_end;
void vertex() {
	vec3 world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	vec3 offset = LIBERA_PARAMETER(libera_WorldOffset).xyz;
	offset_end = world + offset;
	direction_end = world + LIBERA_PARAMETER(libera_WorldDirection).xyz;
	VERTEX += inverse(mat3(MODEL_MATRIX)) * offset * bend;
	shown = LIBERA_PARAMETER(libera_WorldDirection).xyz;
	if (pair) VERTEX += inverse(mat3(MODEL_MATRIX)) * (offset + shown) * 0.25;
}
bool arrives(vec3 place) {
	float nearest = 1e9;
	for (int index = 0; index < 4; index++) nearest = min(nearest, distance(place, markers[index]));
	return nearest < 0.35; // corner to centre: 0.17 for the cube of 0.2 m, 0.28 for the sprite of 0.4 m, which the effect's scale does not resize
}
void fragment() { ALBEDO = pair ? 0.5 + shown * vec3(1.0, 1.0, -1.0) / 8.0 : arrives(offset_end) && arrives(direction_end) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0); }
"

var failures := 0
var camera: Camera3D
var compatibility := false
var extra_meshes := {} # bound beside the cube, by identity


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("MATERIAL_PARAMETER_SMOKE_FAIL: " + message)
		failures += 1
	return condition


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("MATERIAL_PARAMETER_SMOKE_FAIL: extension library not loaded")
			quit(1)
			return
	compatibility = RenderingServer.get_rendering_device() == null
	var environment := WorldEnvironment.new()
	environment.environment = Environment.new()
	environment.environment.background_mode = Environment.BG_COLOR
	environment.environment.background_color = Color.BLACK
	root.add_child(environment)
	camera = Camera3D.new()
	root.add_child(camera)
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 5.6
	camera.position = Vector3(0, 2, 10)
	camera.make_current()
	await cases()
	if failures == 0:
		print("MATERIAL_PARAMETER_SMOKE_PASS")
	quit(0 if failures == 0 else 1)


func cases() -> void: # engine_model_smoke.gd has its own
	var shader := Shader.new()
	shader.code = SHADER
	var material := ShaderMaterial.new()
	material.shader = shader
	var node_material := ShaderMaterial.new()
	node_material.shader = node_shader("studio.params/Glow")
	await not_an_effect(material) # before anything has played, and again after
	if not compatibility:
		await prewarmed("cpu-sprite", material)
		await prewarmed("gpu-sprite", material)
	for renderer in ["cpu-sprite", "cpu-model", "gpu-sprite", "gpu-model"]:
		if compatibility and renderer.begins_with("gpu"):
			continue
		await shows(renderer, material, true, "")
		if renderer.begins_with("cpu") and not compatibility:
			# The CPU path of the same renderer, and sprites without batches.
			hook("_test_set_cpu_sprites_on_gpu", false)
			await shows(renderer, material, true, " (CPU instances)")
			hook("_test_set_cpu_sprites_on_gpu", true)
			if renderer == "cpu-sprite":
				hook("_test_set_draw_batching", false)
				await shows(renderer, material, true, " (not batched)")
				hook("_test_set_draw_batching", true)
		await shows(renderer, node_material, false, " (Libera Parameter node)")
		await uses_nothing(renderer)
		await unread(renderer)
		if renderer.ends_with("model"):
			await sheet_defaults(renderer, "")
			if renderer == "cpu-model" and not compatibility:
				hook("_test_set_cpu_sprites_on_gpu", false)
				await sheet_defaults(renderer, " (CPU instances)")
				hook("_test_set_cpu_sprites_on_gpu", true)
	for renderer in ["cpu-sprite", "cpu-model", "gpu-sprite", "gpu-model", "cpu-metaball", "gpu-metaball"]:
		if compatibility and renderer.begins_with("gpu"):
			continue
		await particle_color(renderer, "")
		if renderer.begins_with("cpu") and not compatibility:
			hook("_test_set_cpu_sprites_on_gpu", false)
			await particle_color(renderer, " (CPU instances)")
			hook("_test_set_cpu_sprites_on_gpu", true)
	for renderer in ["cpu-sprite", "cpu-model", "gpu-sprite", "gpu-model"]:
		if compatibility and renderer.begins_with("gpu"):
			continue
		await particle_values(renderer, "")
		if renderer.begins_with("cpu") and not compatibility:
			hook("_test_set_cpu_sprites_on_gpu", false)
			await particle_values(renderer, " (CPU instances)")
			hook("_test_set_cpu_sprites_on_gpu", true)
	for renderer in ["cpu-sprite", "cpu-model", "gpu-sprite", "gpu-model"]:
		if compatibility and renderer.begins_with("gpu"):
			continue
		await world_ports(renderer, "")
		if renderer.begins_with("cpu") and not compatibility:
			hook("_test_set_cpu_sprites_on_gpu", false)
			await world_ports(renderer, " (CPU instances)")
			hook("_test_set_cpu_sprites_on_gpu", true)
		if not compatibility:
			await world_pair(renderer)
	if not compatibility:
		await world_pair("cpu-shape") # #380: LIBERA FX's own box with the Engine Material
		await world_pair("direct-shape")
		await world_pair("gpu-shape")
	for renderer in ["cpu", "direct", "gpu"]:
		if renderer != "gpu" or not compatibility:
			await shape_live(renderer)
			await shape_model(renderer)
	await uv_rows("cpu-sprite")
	await uv_rows("direct-ribbon")
	if not compatibility:
		await ribbon_edges()
	for engine in ["cpu", "gpu"]:
		if compatibility and engine == "gpu":
			continue
		await particle_color(engine + "-trail", "")
		await ribbon_values(engine + "-chain")
		await ribbon_values(engine + "-net")
		await ribbon_values(engine + "-trail")
		await ribbon_tiles(engine + "-chain")
		await ribbon_normal("normal-" + engine + "-chain", Vector3(0.6, 0, -0.8))
		await ribbon_normal("bump-" + engine + "-chain", BUMP_CHAIN)
		await ribbon_normal("bumpmirror-" + engine + "-chain", BUMP_CHAIN)
		await ribbon_normal("bumpowner-" + engine + "-chain", BUMP_CHAIN)
		await ribbon_normal("bumpfacing-" + engine + "-chain", BUMP_FACING)
		await ribbon_normal("bump-" + engine + "-trail", BUMP_TRAIL)
		await ribbon_normal("bump-" + engine + "-path", BUMP_CHAIN)
		await ribbon_normal("normalgiven-" + engine + "-chain", Vector3(0.6, 0, -0.8))
		await ribbon_normal("bumpgiven-" + engine + "-chain", BUMP_CHAIN)
		await ribbon_normal("bumpgivenmirror-" + engine + "-chain", BUMP_CHAIN)
		await ribbon_normal("normalflip-" + engine + "-chain", Vector3(0.6, 0, -0.8))
		await ribbon_normal("bumpflip-" + engine + "-chain", BUMP_FLIPPED)
		await ribbon_normal("twist-" + engine + "-chain", Vector3.ZERO, 225)
		await ribbon_normal("twistvalues-" + engine + "-chain", Vector3.ZERO, 225)
		for renderer in ["sprite", "model"]:
			await ribbon_normal("bump-" + engine + "-" + renderer, BUMP_FLAT[renderer])
		await ribbon_normal("normalcamera-" + engine + "-chain", Vector3(0.6, 0, 0.8)) # its Z looks at the viewer
	await links()
	await ribbon_tiles("direct-ribbon")
	if not compatibility: # it blends in the screen's colour space, and draws no GPU particles
		await surfaces()
	await not_an_effect(material)
	await unknown_choice()
	await refused(material)


# A global switch of the extension.
func hook(method: String, on: bool) -> void:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	player.call(method, on)
	player.free()


func start(package: String, material: Material, count := 4, cube_size := 0.4, texture: Texture2D = null) -> Array: # as the sprites
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % package)
	if not check(not bytes.is_empty(), package + " exists"):
		return []
	var players: Array = []
	var cube := BoxMesh.new()
	cube.size = Vector3.ONE * cube_size
	for index in count:
		var holder := Node3D.new()
		holder.position = Vector3(PLACES[index], 0, 0)
		if package.begins_with("bumpowner"):
			holder.scale = Vector3(-1, 1, 1)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		player.set_mesh_binding(CUBE, cube)
		for identity in extra_meshes:
			player.set_mesh_binding(identity, extra_meshes[identity])
		player.set_material_binding(MATERIAL, material)
		if texture:
			player.set_texture_binding(TEXTURE, texture)
		if not check(player._play_package(bytes) == 0, "%s plays: %s" % [package, player.get_gpu_error()]):
			return []
		player.set_process_internal(false)
		players.append(player)
	return players


func step(players: Array, frames: int) -> void:
	for frame in frames:
		if players[0]._advance_together(players.slice(1), 1.0 / 60.0) != 0:
			check(false, "advances together")
			return
		await process_frame


func finish(players: Array) -> void:
	for player in players:
		player.get_parent().queue_free()
	for frame in 8:
		await process_frame


func picture(name: String) -> Image:
	await RenderingServer.frame_post_draw
	return load("res://liberafx_test_capture.gd").save(root.get_texture().get_image(), name)


func shows(renderer: String, material: Material, stripes: bool, how: String) -> void:
	var what := renderer + how
	var players: Array = await start("parameters-" + renderer, material)
	if players.is_empty():
		return
	for older in 4: # the last effect is 45 frames ahead of the first
		await step(players.slice(3 - older), 15 if older < 3 else 210)
	var image := await picture(what.replace(" ", "_").replace("(", "").replace(")", ""))
	var stats: Dictionary = players[0].get_render_stats()
	print("OBS %s: shared_materials=%s draws=%s texels=%s dispatches=%s batching=%s" % [what, stats.get("shared_materials"),
		stats.get("material_parameter_draws"), stats.get("material_parameter_texels"), stats.get("material_parameter_dispatches"),
		players[0]._test_draw_batching()])
	for index in PLACES.size():
		var found := column(image, PLACES[index])
		check(found.size() >= 3, "%s: effect %d shows its particles (%d)" % [what, index, found.size()])
		for y: float in found:
			var glow := Vector3(0.5, y / 8.0, 0.0)
			value(image, what + ": Glow", PLACES[index] - 0.14, y + 0.05, glow)
			if not stripes:
				value(image, what + ": Glow", PLACES[index] + 0.14, y + 0.05, glow)
				continue
			value(image, what + ": Rim (default)", PLACES[index], y + 0.05, Vector3(0.5, 1.0, 0.0))
			value(image, what + ": Heat (not passed)", PLACES[index] + 0.14, y + 0.05, Vector3(0.25, 0.5, 0.75))
			value(image, what + ": ParticleTime", PLACES[index], y - 0.14, Vector3(y / 4.0, y / 4.0, 0.5))
	if stripes and how.is_empty():
		await behind(what, players)
	check(int(stats.get("shared_materials", -1)) <= 1, "%s: one material copy at most (%s)" % [what, stats.get("shared_materials")])
	# Sprites of one template still merge: the batch draws with the same one material.
	if renderer == "cpu-sprite" and how.is_empty() and not compatibility:
		var batching: Dictionary = players[0]._test_draw_batching()
		var cameras := 2 if stripes else 1 # behind() looked with a second camera: one batch each (#303)
		check(int(batching.get("batches", 0)) == cameras and int(batching.get("members", 0)) == 4 * cameras,
				"%s: one batch per camera (%s)" % [what, batching])
	for line: String in players[0].get_statistics().get("unmerged", []):
		check(not line.contains("material parameters"), "%s: its material shows its parameters (%s)" % [what, line])
	await finish(players)
	await released(what)


# A second camera on the other side, which sees the opposite order (a GPU sprite's draw of its own): the same values.
func behind(what: String, players: Array) -> void:
	var viewport := SubViewport.new()
	viewport.size = Vector2i(960, 540)
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	viewport.world_3d = root.world_3d
	root.add_child(viewport)
	var other := Camera3D.new()
	viewport.add_child(other)
	other.projection = Camera3D.PROJECTION_ORTHOGONAL
	other.size = camera.size
	other.position = Vector3(0, 2, -10)
	other.rotation = Vector3(0, PI, 0)
	other.make_current()
	await step(players, 10)
	await RenderingServer.frame_post_draw
	var image: Image = load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), what + "_behind")
	for index in PLACES.size():
		var found := column(image, -PLACES[index])
		check(found.size() >= 3, "%s: the other camera sees effect %d (%d)" % [what, index, found.size()])
		for y: float in found:
			value(image, what + ", the other camera: Rim", -PLACES[index], y + 0.05, Vector3(0.5, 1.0, 0.0))
			value(image, what + ", the other camera: ParticleTime", -PLACES[index], y - 0.14, Vector3(y / 4.0, y / 4.0, 0.5))
	viewport.queue_free()


# Red particles that their Render Graph draws white, with a Procedural Material that shows its Particle Color: white.
func particle_color(renderer: String, how: String) -> void:
	var what := "color-" + renderer + how
	var players: Array = await start("color-" + renderer, StandardMaterial3D.new())
	if players.is_empty():
		return
	await step(players, 90)
	var image := await picture(what.replace(" ", "_").replace("(", "").replace(")", ""))
	var lit := where(image, func(shown: Color) -> bool: return shown.r >= 0.5, Vector2i(2, 2)).size()
	var other := where(image, func(shown: Color) -> bool: return shown.r >= 0.5 and (shown.g < 0.9 or shown.b < 0.9), Vector2i(2, 2)).size()
	print("OBS %s: %d lit pixels, %d not white" % [what, lit, other])
	# A metaball is one shape per effect, half as many pixels.
	check(lit > (200 if what.contains("metaball") else 400), "%s draws (%d pixels)" % [what, lit])
	check(other == 0, "%s: Particle Color is the colour after the Render Graph (%d of %d pixels are not)" % [what, other, lit])
	await finish(players)


# Four effects, turned, scaled by a half and at different places: every pixel is green. Then the vertices move by World
# Offset, seen by a camera that has one marker and none of the particles: the draw's box holds the moved vertices.
func world_ports(renderer: String, how: String) -> void:
	var what := "world-" + renderer + how
	var shader := Shader.new()
	shader.code = WORLD_SHADER
	var material := ShaderMaterial.new()
	material.shader = shader
	var markers := PackedVector3Array()
	for place: float in PLACES:
		markers.append(WORLD_MARKER + Vector3(place, 0, 0))
	material.set_shader_parameter("markers", markers)
	var players: Array = await start("world-" + renderer, material)
	if players.is_empty():
		return
	for player in players:
		var holder: Node3D = player.get_parent()
		holder.rotation = Vector3(0.35, 0.6, 0.26)
		holder.scale = Vector3.ONE * 0.5
	# The oldest particle is 3.5 s old then: a way that leaves out the effect's turn ends 0.75 m from the marker, one that has the
	# scale twice 0.87 m, one without the scale 1.75 m. The limit in WORLD_SHADER is 0.35 m.
	await step(players, 270)
	var ways := world_pixels(await picture(what.replace(" ", "_").replace("(", "").replace(")", "")))
	check(ways.y == 0 and ways.x > 200, "%s: every way ends at the marker (%d green, %d red pixels)" % [what, ways.x, ways.y])
	if renderer == "cpu-sprite" and how.is_empty() and not compatibility:
		var batching: Dictionary = players[0]._test_draw_batching()
		check(int(batching.get("batches", 0)) == 1 and int(batching.get("members", 0)) == 4, "%s: one batch (%s)" % [what, batching])
	var place := camera.position
	var size := camera.size
	camera.position = Vector3(PLACES[1] + WORLD_MARKER.x, WORLD_MARKER.y, 10)
	camera.size = 1.8
	await step(players, 10)
	var still := world_pixels(await picture((what + "_near").replace(" ", "_").replace("(", "").replace(")", "")))
	check(still == Vector2i.ZERO, "%s: the unmoved particles are outside this view (%s pixels)" % [what, still])
	material.set_shader_parameter("bend", 1.0)
	await step(players, 10)
	var bent := world_pixels(await picture((what + "_moved").replace(" ", "_").replace("(", "").replace(")", "")))
	check(bent.x > 300 and bent.y == 0, "%s: the moved vertices are drawn (%d green, %d red pixels)" % [what, bent.x, bent.y])
	print("OBS %s: ways %s, not moved %s, moved %s" % [what, ways, still, bent])
	camera.position = place
	camera.size = size
	await finish(players)


# The picture all three engines draw (Tools/engine-capture-pairs.json, "world-ports"): 8 m around (0, 3), the vertices moved half the way,
# a quarter by each port, in the colour of World Direction in effect axes. The turn is (0.2, 0.3, 0.1, w) in effect axes.
func world_pair(renderer: String) -> void:
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = WORLD_SHADER
	material.set_shader_parameter("pair", true)
	var players: Array = await start("world-" + renderer, material, 4, 1.0)
	if players.is_empty():
		return
	for player in players:
		var holder: Node3D = player.get_parent()
		holder.basis = Basis(Quaternion(-0.2, -0.3, 0.1, 0.92736185).normalized()).scaled(Vector3.ONE * 0.5)
	var image := await front(players, "world-ports-" + renderer)
	var drawn := 0
	for y in image.get_height():
		for x in image.get_width():
			if image.get_pixel(x, y).get_luminance() > 0.02:
				drawn += 1
	check(drawn > 1000, "world-ports-%s: drawn (%d pixels)" % [renderer, drawn])
	await finish(players)


# #380 LIBERA FX's own box grows from one metre to three over its base in the first second, and the material's wired Color goes from red to
# green; its texture is blue (Tests/MaterialParameterFixtures.LiveShapes.cs). So every pixel is (0, 1, 1), and the lowest box stands on
# its place: a mesh, a pivot or a material that stayed as it was made shows.
func shape_live(renderer: String) -> void:
	var name := "shape-live-" + renderer
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = "shader_type spatial;\nrender_mode unshaded, cull_disabled;\nuniform vec4 Color = vec4(1.0, 0.0, 0.0, 1.0);\nuniform sampler2D Albedo : hint_default_black;\nvoid fragment() { ALBEDO = Color.rgb + texture(Albedo, UV).rgb; }"
	var blue := Image.create(4, 4, false, Image.FORMAT_RGBA8)
	blue.fill(Color(0, 0, 1))
	var players: Array = await start(name, material, 4, 1.0, ImageTexture.create_from_image(blue))
	if players.is_empty():
		return
	var image := await front(players, name)
	var other := 0
	for y in image.get_height():
		for x in image.get_width():
			var shown := image.get_pixel(x, y)
			if maxf(shown.r, maxf(shown.g, shown.b)) > 0.1 and (shown.r > 0.05 or shown.g < 0.95 or shown.b < 0.95):
				other += 1
	check(other == 0, "%s: %d pixels without the wired colour and the texture" % [name, other])
	var foot := 0.0 if renderer == "direct" else 0.75 # the youngest particle's age: it rises one metre a second
	for place: float in PLACES:
		var rows: Array = []
		for y in image.get_height():
			if image.get_pixel(int((place + 4.0) * 64), y).g > 0.5:
				rows.append(y)
		if not check(not rows.is_empty(), "%s: drawn at %s" % [name, place]):
			continue
		var low: float = 7.0 - (rows[-1] + 1) / 64.0
		var high: float = 7.0 - rows[0] / 64.0
		check(absf(low - foot) < 0.1, "%s: the box at %s stands at %.2f m (%.2f)" % [name, place, foot, low])
		check(high - low > 2.95, "%s: the box at %s is three metres high (%.2f to %.2f)" % [name, place, low, high])
	await finish(players)


# #192 a Procedural Model that starts from the engine's cube is drawn, with its outside outside: three copies, twisted
# (Tests/MaterialParameterFixtures.ModelShapes.cs). A red plane goes through the middle of the towers; two thirds of their green stays.
func shape_model(renderer: String) -> void:
	var name := "shape-model-" + renderer
	var green := [0, 0]
	for split in 2:
		var red := plane(0.0 if split else -4.0, ", cull_disabled", "vec3(0.5, 0.0, 0.0)", 0)
		var players: Array = await start(name, null, 4, 1.0)
		if players.is_empty():
			red.queue_free()
			return
		var image := await front(players, name if split else name + "-whole")
		for y in image.get_height():
			for x in image.get_width():
				var shown := image.get_pixel(x, y)
				if shown.g > 0.25 and shown.r < 0.25:
					green[split] += 1
		red.queue_free()
		await finish(players)
	print("OBS %s: %d green pixels, %d with the plane through the middle" % [name, green[0], green[1]])
	# Four towers of three cubes, each at least a metre wide: 64 pixels a metre.
	check(green[0] > 4 * 3 * 64 * 64, "%s: the towers draw (%d pixels)" % [name, green[0]])
	check(green[1] * 3 > green[0] * 2, "%s: their near half is in front of the plane (%d of %d)" % [name, green[1], green[0]])


# 2.75 s later, 8 m around (0, 3): the view of the pictures all three engines draw.
func front(players: Array, name: String) -> Image:
	var viewport := SubViewport.new()
	viewport.size = Vector2i(512, 512)
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	viewport.world_3d = root.world_3d
	root.add_child(viewport)
	var view := Camera3D.new()
	viewport.add_child(view)
	view.projection = Camera3D.PROJECTION_ORTHOGONAL
	view.size = 8.0
	view.position = Vector3(0, 3, 20)
	view.make_current()
	await step(players, 165)
	await RenderingServer.frame_post_draw
	var image: Image = load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), name)
	viewport.queue_free()
	return image


# docs/site/material-parameters.md, "UV": an image of the engine is upright on a sprite, and upside down on a ribbon that runs to the
# right, whose V grows up.
func uv_rows(renderer: String) -> void:
	var image := Image.create(64, 64, false, Image.FORMAT_RGBA8)
	image.fill_rect(Rect2i(0, 0, 64, 32), Color(1, 0, 0))
	image.fill_rect(Rect2i(0, 32, 64, 32), Color(0, 0, 1))
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = "shader_type spatial;\nrender_mode unshaded, cull_disabled;\n%suniform sampler2D shown : filter_nearest;\nvoid fragment() { ALBEDO = texture(shown, UV).rgb; }" % (
		"#include \"res://addons/liberafx/shaders/libera_sprite.gdshaderinc\"\nvoid vertex() { LIBERA_SPRITE_VERTEX }\n" if renderer.ends_with("sprite") else "")
	material.set_shader_parameter("shown", ImageTexture.create_from_image(image))
	var players: Array = await start("surface-" + renderer, material)
	if players.is_empty():
		return
	await step(players, 90)
	var seen := await picture("uv-" + renderer)
	var ribbon := renderer.ends_with("ribbon")
	var at := int(pixel(seen, PLACES[1] + (0.25 if ribbon else -0.1), 0.0).x)
	var red := Vector2.ZERO # the sum of the rows, and how many
	var blue := Vector2.ZERO
	# One picture: the ribbon's, 0.8 m high around the effect, or that of the sprite half a metre over it.
	var middle := pixel(seen, 0.0, 0.0 if ribbon else 0.5).y
	for y in seen.get_height():
		if absf(y - middle) > 0.45 * seen.get_height() / camera.size:
			continue
		var colour := seen.get_pixel(at, y)
		if colour.r > 0.5:
			red += Vector2(y, 1)
		elif colour.b > 0.5:
			blue += Vector2(y, 1)
	if check(red.y > 5 and blue.y > 5, "uv-%s: both halves of the image are drawn (%d, %d rows)" % [renderer, red.y, blue.y]):
		var upright := red.x / red.y < blue.x / blue.y
		check(upright != ribbon, "uv-%s: the image is %s" % [renderer, "upright" if upright else "upside down"])
	await finish(players)


func world_pixels(image: Image) -> Vector2i:
	var found := Vector2i.ZERO
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			var shown := image.get_pixel(x, y)
			if shown.g > 0.5:
				found.x += 1
			elif shown.r > 0.5:
				found.y += 1
	return found


# #337: a Procedural Material that shows (normalized age, random, a link to Custom 0 = 0.5) of its particle: the age is the
# height over the effect / 4, and a model shows what a sprite shows.
func particle_values(renderer: String, how: String, kind := "values-", model: Mesh = null) -> void:
	var what := kind + renderer + how
	extra_meshes = {"/Game/LiberaTests/SM_TwoSlots": model} if model else {}
	var players: Array = await start(kind + renderer, StandardMaterial3D.new())
	extra_meshes = {}
	if players.is_empty():
		return
	await step(players, 165)
	var image := await picture(what.replace(" ", "_").replace("(", "").replace(")", ""))
	var lit := 0
	var wrong := 0
	var first := ""
	var randoms := {}
	for y in range(0, image.get_height(), 4):
		for x in range(0, image.get_width(), 4):
			var shown := image.get_pixel(x, y)
			if shown.get_luminance() < 0.02:
				continue
			shown = shown.srgb_to_linear()
			lit += 1
			randoms[roundi(shown.g * 50.0)] = true
			var height := 2.0 + (image.get_height() / 2.0 - y) * camera.size / image.get_height()
			if absf(shown.r * 4.0 - height) > 0.65 or absf(shown.b - 0.5) > 0.035:
				wrong += 1
				if first.is_empty():
					first = "%s at height %.2f" % [shown, height]
	print("OBS %s: %d lit pixels, %d wrong %s, randoms %s" % [what, lit, wrong, first, randoms.keys()])
	check(lit > 400, "%s draws (%d pixels)" % [what, lit])
	check(wrong == 0, "%s: every pixel shows its particle's values (%d of %d do not, the first %s)" % [what, wrong, lit, first])
	check(randoms.size() >= 2, "%s: each particle has its own random value (%s)" % [what, randoms.keys()])
	await finish(players)


# #341: the same material on a ribbon, in its pixels. Joined particles (chain): the age (height / 4) and Custom 0 (the birth / 10)
# change evenly along the ribbon and the random value is one per segment; a trail keeps the values it was laid with.
# Fixtures: Tests/MaterialParameterFixtures.Ribbons.cs.
func ribbon_values(ribbon: String) -> void:
	var what := "values-" + ribbon
	var players: Array = await start(what, StandardMaterial3D.new())
	if players.is_empty():
		return
	await step(players, 225) # three particles are born: two segments
	var image := await picture(what)
	var trail := ribbon.ends_with("trail")
	var lit := 0
	var wrong := 0
	var first := ""
	var randoms := {} # effect and piece (a segment, or one particle's trail) -> its random value
	for y in image.get_height():
		for x in range(0, image.get_width(), 8):
			var shown := image.get_pixel(x, y)
			if shown.get_luminance() < 0.02:
				continue
			shown = shown.srgb_to_linear()
			lit += 1
			var height := 2.0 + (image.get_height() / 2.0 - y - 0.5) * camera.size / image.get_height()
			var birth := 225.0 / 60.0 - height # of the particle that is, or would be, at this height
			var near_birth := shown.b * 10.0
			var close := 0.08
			var right := absf(shown.r * 4.0 - height) < close
			right = right and absf(near_birth - (roundf(near_birth) if trail else birth)) < close
			var place := (x - image.get_width() / 2.0) * camera.size / image.get_height()
			var piece := Vector2i(roundi((place + 3.0) / 2.0), roundi(near_birth) if trail else floori(birth))
			if trail or absf(birth - roundf(birth)) > 0.08: # at a particle: the one or the other segment
				right = right and absf(shown.g - randoms.get_or_add(piece, shown.g)) < 0.01
			if not right:
				wrong += 1
				if first.is_empty():
					first = "%s at height %.2f" % [shown, height]
	print("OBS %s: %d lit pixels, %d wrong %s, randoms %s" % [what, lit, wrong, first, randoms])
	check(lit > 400, "%s draws (%d pixels)" % [what, lit])
	check(wrong == 0, "%s: every pixel shows its place on the ribbon (%d of %d do not, the first %s)" % [what, wrong, lit, first])
	var own := {}
	for value_of: float in randoms.values():
		own[roundi(value_of * 50.0)] = true
	check(own.size() >= 2, "%s: each segment has the random value of a particle (%s)" % [what, randoms])
	await finish(players)


# #479: a net over a Point Set shows Particle Seed, one grey for each link. Fixture: Tests/MaterialParameterFixtures.Links.cs.
func links() -> void:
	var players: Array = await start("links-direct-net", StandardMaterial3D.new())
	if players.is_empty():
		return
	await step(players, 10)
	var image := await picture("links-direct-net")
	var greys := {}
	var wrong := 0
	for y in image.get_height():
		for x in image.get_width():
			var shown := image.get_pixel(x, y)
			if shown.get_luminance() < 0.02:
				continue
			wrong += 0 if absf(shown.r - shown.g) < 0.01 and absf(shown.g - shown.b) < 0.01 else 1
			var grey := roundi(shown.srgb_to_linear().g * 200)
			greys[grey] = greys.get(grey, 0) + 1
	var own := []
	for grey: int in greys:
		if greys[grey] > 100:
			own.append(grey)
	own.sort()
	print("OBS links-direct-net: %s of 200, %d pixels are no grey" % [own, wrong])
	check(own.size() >= 5 and wrong == 0, "links-direct-net: each link has a random value of its own (%s)" % [own])
	await finish(players)


# #511: an Engine Material on a rising ribbon, red where V < 0.5 and blue elsewhere: a GPU ribbon has its red edge on the side where the CPU ribbon has it.
func ribbon_edges() -> void:
	var sides := []
	for engine in ["cpu", "gpu"]:
		# What an Engine Material on a GPU ribbon has to do in Godot (docs/site/ribbon-renderer.md).
		var fetch := "" if engine == "cpu" else "#include \"res://addons/liberafx/shaders/libera_metaball.gdshaderinc\"\nvoid vertex() { LIBERA_METABALL_VERTEX }\n"
		var material := ShaderMaterial.new()
		material.shader = Shader.new()
		material.shader.code = "shader_type spatial;\nrender_mode unshaded, cull_disabled;\n" + fetch + "void fragment() { ALBEDO = vec3(step(UV.y, 0.5), 0.0, step(0.5, UV.y)); }"
		var players: Array = await start("surface-" + engine + "-ribbon", material)
		if players.is_empty():
			return
		await step(players, 90)
		var seen := await picture("edges-" + engine + "-ribbon")
		var middle := pixel(seen, PLACES[1], 0.0).x
		var red := Vector2.ZERO # the sum of the columns, and how many
		var blue := Vector2.ZERO
		for y in range(0, seen.get_height(), 4):
			for x in seen.get_width():
				if absf(x - middle) > 0.6 * seen.get_height() / camera.size:
					continue
				var colour := seen.get_pixel(x, y)
				if colour.r > 0.5:
					red += Vector2(x, 1)
				elif colour.b > 0.5:
					blue += Vector2(x, 1)
		if check(red.y > 20 and blue.y > 20, "edges-%s-ribbon: both halves are drawn (%d, %d)" % [engine, red.y, blue.y]):
			sides.append(signf(blue.x / blue.y - red.x / red.y))
		await finish(players)
	print("OBS edges of the CPU and the GPU ribbon: ", sides)
	check(sides.size() == 2 and sides[0] == sides[1], "V = 0 is on the same side of a CPU and a GPU ribbon (%s)" % [sides])


# The normals of the bump-* effects: a picture in the Normal slot that leans by (0.28, -0.6) along U and V. On the strip U runs down, from
# the oldest particle, and V along (0.8, 0, 0.6). Sprites and the flat model show it in the axes of the camera: U to the right, V down on a sprite and up on a Plane.
# bumpgiven-*, normalgiven-*: the same with the strip's own side as its Width Direction (#494). bumpflip-*, normalflip-*: with the opposite one, so V runs the other way.
# bumpmirror-*: the same under a mirrored Draw Matrix (#511). The strip has the same places and the same UV. bumpowner-*: its node is mirrored.
# bumpfacing-*: the strip turns to the camera.
const BUMP_CHAIN := Vector3(-0.03, -0.28, -0.9595)
const BUMP_FACING := Vector3(-0.6, -0.28, -0.7494)
const BUMP_TRAIL := Vector3(0.9296, 0.28, -0.2395) # runs up, so its picture is turned by half a turn
const BUMP_FLIPPED := Vector3(0.9296, -0.28, -0.2395)
const BUMP_FLAT := {"sprite": Vector3(0.28, 0.6, 0.7494), "model": Vector3(0.28, -0.6, 0.7494)}

# twist-*: the strip's normal is another at each particle, and between two of them it turns evenly (#501); normal is not used.
func twist(height: float) -> Vector3:
	return Vector3(0.6 * height - 0.9, 0, -0.8).normalized()


# #490: Surface Normal / 2 + 0.5 on a strip that faces (0.6, 0, -0.8) in LIBERA's axes, whose Z is Godot's -Z.
func ribbon_normal(what: String, normal: Vector3, frames := 165) -> void:
	var players: Array = await start(what, StandardMaterial3D.new())
	if players.is_empty():
		return
	await step(players, frames)
	var image := await picture(what)
	var expected := normal * 0.5 + Vector3.ONE * 0.5
	var lit := 0
	var wrong := 0
	var first := ""
	for y in range(0, image.get_height(), 2):
		if what.begins_with("twist"):
			var height := 2.0 + (image.get_height() / 2.0 - y - 0.5) * camera.size / image.get_height()
			var birth := frames / 60.0 - height
			var lower := height - (ceilf(birth) - birth)
			expected = twist(lower).lerp(twist(lower + 1.0), height - lower).normalized() * 0.5 + Vector3.ONE * 0.5
		for x in image.get_width():
			var shown := image.get_pixel(x, y)
			if shown.get_luminance() < 0.02:
				continue
			shown = shown.srgb_to_linear()
			lit += 1
			var difference := (Vector3(shown.r, shown.g, shown.b) - expected).abs()
			if maxf(difference.x, maxf(difference.y, difference.z)) > 0.015:
				wrong += 1
				if first.is_empty():
					first = str(shown)
	print("OBS %s: %d lit pixels, %d wrong %s, expected %s" % [what, lit, wrong, first, expected])
	check(lit > 400, "%s draws (%d pixels)" % [what, lit])
	check(wrong == 0, "%s: every pixel shows the strip's normal (%d of %d do not, the first %s, expected %s)" % [what, wrong, lit, first, expected])
	await finish(players)


# Tile every 0.25 m: the material (its UV) sees U from 0 to 1 in every repeat.
func ribbon_tiles(ribbon: String) -> void:
	var what := "tile-" + ribbon
	var players: Array = await start(what, StandardMaterial3D.new(), 1)
	if players.is_empty():
		return
	await step(players, 165)
	var image := await picture(what)
	var scale := image.get_height() / camera.size
	var direct := ribbon.begins_with("direct")
	var at := pixel(image, PLACES[0] + (0.5 if direct else 0.05), 0.05 if direct else 1.2)
	var along: Array[float] = []
	for index in int(0.9 * scale):
		var offset := index - int(0.45 * scale)
		var shown := image.get_pixel(int(at.x) + (offset if direct else 0), int(at.y) + (0 if direct else offset))
		along.append(shown.srgb_to_linear().r)
	var wraps := 0
	var wrong := 0
	for index in range(1, along.size()):
		var change := absf(along[index] - along[index - 1])
		if change > 0.5:
			wraps += 1
		elif absf(change - 4.0 / scale) > 0.03:
			wrong += 1
	print("OBS %s: %d pixels, %d repeats, %d wrong steps" % [what, along.size(), wraps, wrong])
	check(wraps >= 3 and wraps <= 4 and wrong <= 1, "%s: U repeats every 0.25 m (%d repeats, %d wrong steps: %s)" % [what, wraps, wrong, along])
	await finish(players)


# #342: only the material decides how a draw blends. Every renderer draws green with an opaque, a masked, an alpha and an
# additive Engine Material, and with a Procedural Material of each blend (#343), between a blue backdrop and a red plane
# that adds its colour after everything else. Opaque and masked hide the plane (they write depth), the others show it through; a
# one-sided model is one layer, a two-sided one two. Fixtures: Tests/MaterialParameterFixtures.Surfaces.cs.
func surfaces() -> void:
	var planes := [plane(-2.0, "", "vec3(0.0, 0.0, 0.5)", 0), plane(-1.0, ", blend_add", "vec3(0.25, 0.0, 0.0)", 100)]
	for renderer: String in ["cpu-sprite", "cpu-model", "cpu-metaball", "gpu-sprite", "gpu-model", "gpu-metaball", "gpu-ribbon",
			"direct-sprite", "direct-model", "direct-metaball", "direct-ribbon"]:
		var closed := renderer.ends_with("model") or renderer.ends_with("metaball")
		var sides := "cull_back" if closed else "cull_disabled"
		var over := "ALPHA = 0.5;"
		await surface(renderer, "opaque", sides, "", Vector3(0.0, 0.5, 0.0))
		if not closed:
			await surface(renderer, "opaque one-sided", "cull_back", "", Vector3(0.0, 0.5, 0.0))
		await surface(renderer, "masked", sides, "ALPHA = step(0.5, fract(FRAGCOORD.x / 16.0)); ALPHA_SCISSOR_THRESHOLD = 0.5;", Vector3(0.0, 0.5, 0.0))
		await surface(renderer, "alpha", sides, over, Vector3(0.25, 0.25, 0.25))
		if renderer.ends_with("model"):
			await surface(renderer, "alpha two-sided", "cull_disabled", over, Vector3(0.25, 0.375, 0.125))
		await surface(renderer, "additive", sides + ", blend_add", "ALPHA = 1.0;", Vector3(0.25, 0.5, 0.5))
		await surface(renderer, "procedural alpha", "", "", Vector3(0.25, 0.25, 0.25))
		await surface(renderer, "procedural additive", "", "", Vector3(0.25, 0.25, 0.5)) # opacity 0.5
		# #548: opacity 1.5 and -0.5 on a target with floats: light times opacity, and what is behind times 1 - opacity. The picture shows
		# less than nothing as 0. Mobile's 10 bit target takes them as 1 and 0.
		var cut := RenderingServer.get_current_rendering_method() == "mobile"
		var above := Vector3(0.25, 0.5, 0.0) if cut else Vector3(0.25, 0.75, 0.0)
		var below := Vector3(0.25, 0.0, 0.5) if cut else Vector3(0.25, 0.0, 0.75)
		await surface(renderer, "procedural over", "", "", above)
		await surface(renderer, "procedural under", "", "", below)
		if renderer in ["cpu-sprite", "cpu-model", "gpu-model"]:
			await surface(renderer, "procedural overadd", "", "", Vector3(0.25, 0.5 if cut else 0.75, 0.5))
			await surface(renderer, "procedural underadd", "", "", Vector3(0.25, 0.0, 0.5 if cut else 0.25)) # blue is taken away
			await surface(renderer, "procedural bright", "", "", Vector3(0.25, 0.8, 0.25)) # light 1.6 at opacity 0.5
		if renderer in ["cpu-metaball", "gpu-metaball"]: # #567: the same from the colour of the Render Graph
			await surface(renderer, "procedural tint", "", "", Vector3(0.25, 0.25, 0.25))
			await surface(renderer, "procedural tintover", "", "", above)
			await surface(renderer, "procedural tintunder", "", "", below)
		if renderer in ["direct-sprite", "direct-ribbon"]:
			await surface(renderer, "procedural plain", "", "", above) # no material, Color with alpha 1.5
			await surface(renderer, "procedural plainunder", "", "", below)
		if renderer == "direct-sprite": # the built-in sprite material that adds
			await surface(renderer, "procedural plainadd", "", "", Vector3(0.25, 0.25, 0.5))
			await surface(renderer, "procedural plainaddover", "", "", Vector3(0.25, 0.5 if cut else 0.75, 0.5))
		await surface(renderer, "procedural opaque", "", "", Vector3(0.0, 0.5, 0.0)) # #343
		await surface(renderer, "procedural masked", "", "", Vector3(0.0, 0.5, 0.0))
		if renderer.ends_with("sprite"):
			await surface(renderer, "procedural cut", "", "", Vector3(0.0, 0.5, 0.0))
	for item: Node3D in planes:
		item.queue_free()


func plane(z: float, mode: String, shown: String, priority: int) -> MeshInstance3D:
	var mesh := MeshInstance3D.new()
	mesh.mesh = QuadMesh.new()
	mesh.mesh.size = Vector2(40, 40)
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = "shader_type spatial;\nrender_mode unshaded%s;\nvoid fragment() { ALBEDO = %s; }" % [mode, shown]
	material.render_priority = priority
	mesh.material_override = material
	mesh.position = Vector3(0, 2, z)
	root.add_child(mesh)
	return mesh


func surface(renderer: String, kind: String, mode: String, body: String, expected: Vector3) -> void:
	var what := "surface-%s, %s" % [renderer, kind]
	var package := "surface-" + renderer
	if kind.begins_with("procedural"):
		package += kind.trim_prefix("procedural ").insert(0, "-")
	var include := ""
	if renderer.ends_with("sprite"):
		include = "#include \"res://addons/liberafx/shaders/libera_sprite.gdshaderinc\"\nvoid vertex() { LIBERA_SPRITE_VERTEX }\n"
	elif renderer == "gpu-metaball" or renderer == "gpu-ribbon":
		include = "#include \"res://addons/liberafx/shaders/libera_metaball.gdshaderinc\"\nvoid vertex() { LIBERA_METABALL_VERTEX }\n"
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = "shader_type spatial;\nrender_mode unshaded%s;\n%suniform vec3 shown;\nuniform bool closed;\nvoid fragment() { ALBEDO = closed && NORMAL.z < -0.05 ? vec3(1.0) : shown; %s }" % [ # a constant green is red on a plain mesh too in Godot 4.8 Mobile
		", " + mode if mode else "", include, body]
	material.set_shader_parameter("shown", Vector3(0.0, 0.5, 0.0))
	material.set_shader_parameter("closed", "cull_back" in mode and not "one-sided" in kind)
	var players: Array = await start(package, material)
	if players.is_empty():
		return
	await step(players, 90)
	var image := await picture(what.replace(" ", "_").replace(",", ""))
	var covered := where(image, func(shown: Color) -> bool: return not near(linear(shown), Vector3(0.25, 0.0, 0.5)), Vector2i(1, 3))
	var drawn := covered.size()
	var wrong := 0
	var first := ""
	for at in covered:
		var x := at % image.get_width()
		var y := at / image.get_width()
		var shown := linear(image.get_pixel(x, y))
		if near(shown, expected) and not (kind == "masked" and x % 16 < 8):
			continue
		wrong += 1
		if first.is_empty():
			first = "%s at (%d, %d)" % [shown, x, y]
	print("OBS %s: %d pixels, %d wrong %s" % [what, drawn, wrong, first])
	if kind == "procedural cut":
		cut_edge(image, covered, what)
	if expected == Vector3(0.25, 0.0, 0.5):
		check(drawn == 0, "%s: nothing is drawn (%d pixels, the first %s)" % [what, drawn, first])
	else:
		check(drawn > 90, "%s: the effects draw (%d pixels)" % [what, drawn])
	check(wrong == 0, "%s: %d of %d pixels do not blend as the material says %s, the first %s" % [what, wrong, drawn, expected, first])
	await finish(players)


# #343: opacity rises with U over a sprite (0.4 wide, a Direct Draw 1); pixels below the cutoff 0.25 are left out, the others are there.
func cut_edge(image: Image, covered: PackedInt32Array, what: String) -> void:
	var width := 1.0 if "direct" in what else 0.4
	var step_u := camera.size / image.get_height() / width
	var seen := 0
	for place: float in PLACES:
		var first := 9.0
		for at in covered:
			var u := ((at % image.get_width() + 0.5 - image.get_width() / 2.0) * camera.size / image.get_height() - place) / width + 0.5
			if absf(u - 0.5) <= 1.0:
				first = minf(first, u)
		if first > 2.0:
			continue # outside the picture, or no particle yet
		seen += 1
		check(first > 0.249 and first - step_u < 0.251, "%s: the cut edge at %.1f is at U = 0.25, the first pixel at %.3f" % [what, place, first])
	check(seen >= 2, "%s: %d sprites with a cut edge" % [what, seen])


func where(image: Image, holds: Callable, every: Vector2i) -> PackedInt32Array:
	return load("res://liberafx_test_pixels.gd").where(image, holds, every)


func linear(shown: Color) -> Vector3:
	var color := shown.srgb_to_linear()
	return Vector3(color.r, color.g, color.b)


func near(shown: Vector3, expected: Vector3) -> bool:
	var difference := (shown - expected).abs()
	return maxf(difference.x, maxf(difference.y, difference.z)) < 0.012


# A model without parameters, with the project's Glow alone (its first channel is 32) and with ParticleTime too.
func sheet_defaults(renderer: String, how: String) -> void:
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = FLIPBOOK
	for package: String in ["plain-", "glow-", "parameters-"]:
		var what := package + renderer + how + ": the sprite sheet parameters"
		var players: Array = await start(package + renderer, material)
		if players.is_empty():
			continue
		await step(players, 90)
		var image := await picture((package + renderer + how + "_sheet").replace(" ", "_").replace("(", "").replace(")", ""))
		for x: float in PLACES:
			var found := column(image, x)
			check(found.size() > 0, what + " are not zero")
			for y: float in found:
				value(image, what, x, y, Vector3.ONE)
		await finish(players)


# Every draw's texels came back.
func released(what: String) -> void:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	var bytes := FileAccess.get_file_as_bytes("res://plain-cpu-sprite.lfxp")
	player.set_material_binding(MATERIAL, StandardMaterial3D.new())
	player._play_package(bytes)
	var stats: Dictionary = player.get_render_stats()
	check(int(stats.get("material_parameter_draws", -1)) == 0 and int(stats.get("material_parameter_texels", -1)) == 0,
		"%s: nothing is left in the texture (%s draws, %s texels)" % [what, stats.get("material_parameter_draws"),
		stats.get("material_parameter_texels")])
	player.queue_free()
	await process_frame


# The middles (world y) of the particles drawn at world x, from the pictures' runs of lit pixels.
func column(image: Image, x: float) -> Array:
	var found := []
	var at := int(pixel(image, x, 0.0).x)
	var first := -1
	for row in image.get_height():
		var lit := image.get_pixel(at, row).get_luminance() > 0.02
		if lit and first < 0:
			first = row
		elif not lit and first >= 0:
			if row - first > 20:
				found.append(2.0 + (image.get_height() / 2.0 - (first + row) / 2.0) * camera.size / image.get_height())
			first = -1
	return found


func pixel(image: Image, x: float, y: float) -> Vector2:
	var scale := image.get_height() / camera.size
	return Vector2(image.get_width() / 2.0 + x * scale, image.get_height() / 2.0 - (y - 2.0) * scale)


func value(image: Image, what: String, x: float, y: float, expected: Vector3) -> void:
	var at := pixel(image, x, y)
	var shown := image.get_pixel(int(at.x), int(at.y))
	if not compatibility: # its unshaded colours reach the screen as they are
		shown = shown.srgb_to_linear()
	var difference := (Vector3(shown.r, shown.g, shown.b) - expected).abs()
	# Compatibility converts to linear and back with approximations that are coarse in the dark.
	check(maxf(difference.x, maxf(difference.y, difference.z)) < (0.035 if compatibility else 0.01),
		"%s at (%.2f, %.2f) is %s, not %s" % [what, x, y, Vector3(shown.r, shown.g, shown.b), expected])


# An effect without parameters and a material that does not ask for any: no range, no dispatch.
func uses_nothing(renderer: String) -> void:
	var shader := Shader.new()
	shader.code = "shader_type spatial;\nrender_mode unshaded, cull_disabled;\nvoid fragment() { ALBEDO = vec3(0.0, 1.0, 0.0); }"
	var material := ShaderMaterial.new()
	material.shader = shader
	var players: Array = await start("plain-" + renderer, material)
	if players.is_empty():
		return
	var before := int(players[0].get_render_stats().get("material_parameter_dispatches", -1))
	await step(players, 90)
	var image := await picture("plain-" + renderer)
	check(column(image, PLACES[0]).size() > 0, "plain-%s draws" % renderer)
	var stats: Dictionary = players[0].get_render_stats()
	check(int(stats.get("material_parameter_draws", -1)) == 0, "plain-%s has no values (%s)" % [renderer, stats.get("material_parameter_draws")])
	check(int(stats.get("material_parameter_dispatches", -2)) == before, "plain-%s dispatches nothing more" % renderer)
	for line: String in players[0].get_statistics().get("unmerged", []):
		check(not line.contains("material parameters"), "plain-%s: nothing to say (%s)" % [renderer, line])
	await finish(players)


# A material that cannot show the parameters is drawn as it is, and said once.
func unread(renderer: String) -> void:
	var material: Material = StandardMaterial3D.new()
	if renderer == "gpu-sprite": # a GPU sprite takes a ShaderMaterial only
		material = ShaderMaterial.new()
		material.shader = Shader.new()
		material.shader.code = "shader_type spatial;\nrender_mode unshaded, cull_disabled;\n"
	var players: Array = await start("parameters-" + renderer, material, 1)
	if players.is_empty():
		return
	await step(players, 30)
	var lines := []
	for line: String in players[0].get_statistics().get("unmerged", []):
		if line.contains("material parameters"):
			lines.append(line)
	check(lines.size() == 1 and lines[0].begins_with(MATERIAL + ":") and lines[0].contains("studio.params/Glow"),
		"parameters-%s: a material without the include is said once (%s)" % [renderer, lines])
	check(int(players[0].get_render_stats().get("material_parameter_draws", -1)) == 0, "parameters-%s: no values for it" % renderer)
	await finish(players)


# prewarm makes the two programs of the parameters too (#304): the first effect makes none.
func prewarmed(renderer: String, material: Material) -> void:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	player.package = package_of(FileAccess.get_file_as_bytes("res://parameters-%s.lfxp" % renderer))
	check(player.prewarm() == 0, renderer + " prewarms")
	var prepared := int(player._test_shader_cache().programs)
	var players: Array = await start("parameters-" + renderer, material)
	if not players.is_empty():
		await step(players, 90)
		check(int(player.get_render_stats().get("material_parameter_dispatches", 0)) > 0, renderer + ": the kernel ran")
		var made := int(player._test_shader_cache().programs) - prepared
		check(made == 0, "%s: prewarmed, its first effects make no program (%d)" % [renderer, made])
		await finish(players)
	player.queue_free()


# The same material on a mesh LIBERA FX does not draw shows every default.
func not_an_effect(material: Material) -> void:
	var mesh := MeshInstance3D.new()
	mesh.mesh = QuadMesh.new()
	mesh.mesh.size = Vector2(1, 1)
	mesh.material_override = material
	mesh.position = Vector3(1, 2, 0)
	root.add_child(mesh)
	for frame in 3:
		await process_frame
	var image := await picture("not_an_effect")
	value(image, "A plain mesh: Glow", 0.7, 2.2, Vector3.ZERO)
	value(image, "A plain mesh: Rim", 1.0, 2.2, Vector3(0.5, 1.0, 0.0))
	value(image, "A plain mesh: Heat", 1.35, 2.2, Vector3(0.25, 0.5, 0.75))
	value(image, "A plain mesh: ParticleTime", 1.0, 1.6, Vector3.ZERO)
	mesh.queue_free()
	await process_frame


# Vertex: Libera Parameter into a varying; fragment: the varying into Albedo.
func node_shader(parameter: String) -> VisualShader:
	var shader := VisualShader.new()
	shader.set_mode(Shader.MODE_SPATIAL)
	shader.set("flags/unshaded", true)
	shader.set("modes/cull", BaseMaterial3D.CULL_DISABLED)
	shader.add_varying("shown", VisualShader.VARYING_MODE_VERTEX_TO_FRAG_LIGHT, VisualShader.VARYING_TYPE_VECTOR_4D)
	var node: VisualShaderNodeCustom = load("res://liberafx_parameter_node.gd").new()
	var place := node._get_property_options(0).find(parameter)
	check(place >= 0, "The node's list has %s" % parameter)
	check(node._get_property_options(0).find("libera.params/ParticleTime") == 4, "The node's list has LIBERA FX's own")
	node.set("properties", "0,%d;" % place)
	shader.add_node(VisualShader.TYPE_VERTEX, node, Vector2.ZERO, 2)
	var setter := VisualShaderNodeVaryingSetter.new()
	setter.varying_name = "shown"
	setter.varying_type = VisualShader.VARYING_TYPE_VECTOR_4D
	shader.add_node(VisualShader.TYPE_VERTEX, setter, Vector2.ZERO, 3)
	check(shader.connect_nodes(VisualShader.TYPE_VERTEX, 2, 0, 3, 0) == OK, "The node connects to a varying")
	var getter := VisualShaderNodeVaryingGetter.new()
	getter.varying_name = "shown"
	getter.varying_type = VisualShader.VARYING_TYPE_VECTOR_4D
	shader.add_node(VisualShader.TYPE_FRAGMENT, getter, Vector2.ZERO, 2)
	check(shader.connect_nodes(VisualShader.TYPE_FRAGMENT, 2, 0, 0, 0) == OK, "The varying connects to Albedo")
	return shader


# A node whose parameter left the list stops the shader with its name; it never draws another parameter's values.
func unknown_choice() -> void:
	var text := FileAccess.get_file_as_string(PROJECT_FILE)
	var shader := node_shader("studio.params/Glow")
	check(shader.code.contains("LIBERA_PARAMETER(studio_Glow)"), "The node reads its choice")
	write(text.replace("_studio_Glow ", "_studio_Shine "))
	var node := shader.get_node(VisualShader.TYPE_VERTEX, 2)
	var code: String = node._get_code([] as Array[String], ["a", "b", "c", "d", "e"] as Array[String], Shader.MODE_SPATIAL, VisualShader.TYPE_VERTEX)
	check(code.contains("#error") and code.contains("studio.params/Glow"), "A parameter that left the list is named (%s)" % code)
	write(text)


# A package whose parameters the project's file does not have, or has in other channels, is refused by name.
func refused(material: Material) -> void:
	var text := FileAccess.get_file_as_string(PROJECT_FILE)
	for renderer in ["cpu-sprite", "gpu-model"]:
		if compatibility and renderer.begins_with("gpu"):
			continue
		var bytes := FileAccess.get_file_as_bytes("res://parameters-%s.lfxp" % renderer)
		for change in [["lacks it", text.replace("_studio_Glow ", "_studio_Shine ")],
				["other channel", text.replace("LIBERA_CHANNEL_studio_Glow 36", "LIBERA_CHANNEL_studio_Glow 44")], ["no file", ""]]:
			write(change[1])
			var player: Variant = ClassDB.instantiate("LiberaFxEffect")
			root.add_child(player)
			player.set_mesh_binding(CUBE, BoxMesh.new())
			player.set_material_binding(MATERIAL, material)
			var result: int = player._play_package(bytes)
			var error: String = player.get_gpu_error()
			print("OBS %s, %s: %s" % [renderer, change[0], error])
			check(result != 0 and error.contains("studio.params/Glow"), "%s, %s: refused by name (%d, %s)" % [renderer, change[0], result, error])
			player.queue_free()
			await process_frame
	write(text)
	var players: Array = await start("parameters-cpu-sprite", material, 1)
	check(players.size() == 1, "It plays again with the project's file")
	if players.size() == 1:
		await finish(players)


func write(text: String) -> void:
	if text.is_empty():
		DirAccess.remove_absolute(PROJECT_FILE)
		return
	var file := FileAccess.open(PROJECT_FILE, FileAccess.WRITE)
	file.store_string(text)
	file.close()


func package_of(bytes: PackedByteArray) -> Resource:
	var package: Resource = load("res://liberafx_package.gd").new()
	package.package_bytes = bytes
	return package
