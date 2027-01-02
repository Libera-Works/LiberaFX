extends SceneTree

# Render targets in Godot (docs/design/post-process.md §2.1, #131): sprites under a Render Texture target draw into
# the slot's texture, not into the scene, and the Distortion slot feeds the distortion composite.
# Fixtures: CommentImageSmokeTests --render-target-fixtures <dir> (framebuffer-default, cpu-, gpu- and
# direct-distortion.lfxp, whose sprites sit under the Distortion target with the distortion ring material).
# Each distortion fixture plays twice in front of a checkerboard: once with the game's own RenderingDevice texture
# registered for the slot (LiberaRenderTargets.register_render_target; its texels are read back), once with the
# runtime-owned texture (the default). Both times the scene must change only through the distortion composite
# (computed in Forward+, drawn in Mobile).
# #132: slot-direct-model, slot-direct-ribbon, slot-gpu-model and slot-engine-material.lfxp put a Direct model, a
# Direct ribbon, a GPU model and an Engine Material sprite under the Distortion target. Godot draws them with their own
# materials into the slot's layer view; the slot texels (game texture) must hold their values, signed ones included,
# nothing may draw into the scene, and on Forward+ an opaque quad in front of the effect must hide it from the slot.
# direct-metaball-distortion and gpu-metaball-distortion.lfxp (RenderTargetMeshFixtures) put a Direct and a GPU Metaball
# card under the slot without a material, and the same layer checks apply.
# Needs a real window (GPU sprites); set LIBERAFX_PIXEL_ARTIFACTS to keep the captures.
const SIZE := Vector2i(256, 256)
const SLOT := "Distortion"
var artifact_dir := ""
# Where the Framebuffer CPU particle draws (the same simulation as cpu-distortion): the slot must match it.
var framebuffer_centroid := Vector2.ZERO


func _initialize() -> void:
	run.call_deferred()


func set_slots(json: String) -> bool:
	return ClassDB.class_call_static("LiberaRenderTargets", "set_slot_definitions",
			ClassDB.class_call_static("LiberaRenderTargets", "convert_slot_definitions", json))


# #589: the project file that the setting names is used without a call, and the default slot without one.
func project_file(json: String) -> bool:
	const SETTING := "libera_fx/runtime/project_settings_file"
	const FILE := "user://slots.lfxsettings"
	var before: Variant = ProjectSettings.get_setting(SETTING, "")
	var file := FileAccess.open(FILE, FileAccess.WRITE)
	file.store_string(json)
	file.close()
	ProjectSettings.set_setting(SETTING, FILE)
	ClassDB.class_call_static("LiberaRenderTargets", "reset_slot_definitions")
	var names: PackedStringArray = ClassDB.class_call_static("LiberaRenderTargets", "get_slot_names")
	ProjectSettings.set_setting(SETTING, "")
	ClassDB.class_call_static("LiberaRenderTargets", "reset_slot_definitions")
	var without: PackedStringArray = ClassDB.class_call_static("LiberaRenderTargets", "get_slot_names")
	ProjectSettings.set_setting(SETTING, before)
	DirAccess.remove_absolute(FILE)
	return check(names == PackedStringArray(["Glow"]), "The project file gives the slots (%s)" % [names]) and check(
			without == PackedStringArray([SLOT]), "Without a project file there is the default slot (%s)" % [without])


func run() -> void:
	artifact_dir = OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	if not check(DisplayServer.get_name() != "headless", "A real display backend is required"):
		return
	var names: PackedStringArray = ClassDB.class_call_static("LiberaRenderTargets", "get_slot_names")
	if not check(names == PackedStringArray([SLOT]), "The default slot list is Distortion (%s)" % [names]):
		return
	# #216: the editor's project.lfxsettings (an object with renderTargetSlots) is a slot list as it is.
	var project := '{"version":1,"renderTargetSlots":[{"name":"Glow","channels":[{},{},{},{}],"blend":"Add","clear":[0,0,0,0]}],"sharedPointNames":[]}'
	if not check(set_slots(project) and
			ClassDB.class_call_static("LiberaRenderTargets", "get_slot_names") == PackedStringArray(["Glow"]),
			"project.lfxsettings sets the slot list"):
		return
	# #574: a project that never changed its slots has no list in its file: the default slot, Distortion.
	var defaults := '{"version":1,"sharedPointNames":[]}'
	if not check(set_slots(defaults) and
			ClassDB.class_call_static("LiberaRenderTargets", "get_slot_names") == PackedStringArray([SLOT]),
			"The default slot list is restored"):
		return
	# #589: JSON given to the game is refused, and the slots stay.
	print("The next error is meant: JSON is no slot list for a game.")
	if not check(not ClassDB.class_call_static("LiberaRenderTargets", "set_slot_definitions", project.to_utf8_buffer()) and
			ClassDB.class_call_static("LiberaRenderTargets", "get_slot_names") == PackedStringArray([SLOT]), "A game takes no JSON"):
		return
	if not project_file(project):
		return
	if not await framebuffer():
		return
	if RenderingServer.get_rendering_device() == null:
		if await compatibility():
			print("PASS: Compatibility leaves out what draws under a Render Texture target, and the effect plays")
			quit(0)
		return
	for name in ["cpu-distortion", "gpu-distortion", "direct-distortion", "direct-masked-distortion"]:
		if not await distortion(name, true):
			return
		if not await distortion(name, false):
			return
		if not await chosen_cameras(name):
			return
	for name in ["slot-direct-model", "slot-direct-ribbon", "slot-gpu-model", "slot-engine-material",
			"direct-metaball-distortion", "gpu-metaball-distortion", "direct-material-metaball-distortion"]:
		if not await layer(name, false):
			return
	if RenderingServer.get_current_rendering_method() == "forward_plus" and not await layer("slot-direct-model", true):
		return
	print("PASS: Godot draws sprites under a Render Texture target into the slot, and the module Distortion reads it")
	print("PASS: Godot draws models, ribbons, metaballs and Engine Material sprites under a Render Texture target through the slot's layer")
	quit(0)


# #391: Compatibility has no slots, because their textures are made with a RenderingDevice. What draws under a target is left out, also from
# the scene, nothing is distorted, and the effect plays.
func compatibility() -> bool:
	for name in ["cpu-distortion", "gpu-distortion", "direct-distortion", "direct-masked-distortion", "slot-direct-model", "slot-direct-ribbon", "slot-gpu-model",
			"slot-engine-material", "direct-metaball-distortion", "gpu-metaball-distortion", "direct-material-metaball-distortion"]:
		var scene := make_scene(true)
		for i in range(4):
			await process_frame
		await RenderingServer.frame_post_draw
		var before: Image = scene.viewport.get_texture().get_image()
		var player: Variant = await play(scene, name)
		if player == null:
			return false
		var after: Image = load("res://liberafx_test_capture.gd").save(scene.viewport.get_texture().get_image(), name)
		if not check(player.is_playing() and before.get_data() == after.get_data(), name + ": Compatibility leaves out what draws under a target"):
			return false
		finish(scene, player)
	return true


# The same CPU particle without a target draws into the scene as before.
func framebuffer() -> bool:
	var scene := make_scene(false)
	var player: Variant = await play(scene, "framebuffer-default")
	if player == null:
		return false
	var image: Image = load("res://liberafx_test_capture.gd").save(scene.viewport.get_texture().get_image(), "scene-viewport")
	var lit: PackedInt32Array = load("res://liberafx_test_pixels.gd").where(image, func(color: Color) -> bool:
		return maxf(color.r, maxf(color.g, color.b)) > 0.02)
	var count := lit.size()
	var sum := Vector2.ZERO
	for at in lit:
		sum += Vector2(at % image.get_width(), at / image.get_width())
	framebuffer_centroid = sum / maxf(count, 1)
	save(image, "framebuffer-default")
	print("OBS framebuffer-default: pixels ", count, " centroid ", framebuffer_centroid)
	finish(scene, player)
	return check(count > 20, "framebuffer-default: the Framebuffer sprite draws (pixels %d)" % count)


func distortion(name: String, game_texture: bool) -> bool:
	var label := name + (" (game texture)" if game_texture else " (runtime texture)")
	var scene := make_scene(true)
	var rd := RenderingServer.get_rendering_device()
	var texture := RID()
	if game_texture:
		var format := RDTextureFormat.new()
		format.format = RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT
		format.width = SIZE.x
		format.height = SIZE.y
		format.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_COLOR_ATTACHMENT_BIT \
				| RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT
		texture = rd.texture_create(format, RDTextureView.new())
		if not check(texture.is_valid(), label + ": the game texture is created"):
			return false
		if not check(ClassDB.class_call_static("LiberaRenderTargets", "register_render_target", SLOT, texture),
				label + ": the game texture is registered for the slot"):
			return false
	# The undistorted checkerboard.
	for i in range(4):
		await process_frame
	await RenderingServer.frame_post_draw
	var before: Image = load("res://liberafx_test_capture.gd").save(scene.viewport.get_texture().get_image(), "scene-viewport")
	var player: Variant = await play(scene, name)
	if player == null:
		return false
	var after: Image = load("res://liberafx_test_capture.gd").save(scene.viewport.get_texture().get_image(), "scene-viewport")
	# #285 stage 1: with compute, a CPU sprite under a Render Texture target draws through the GPU sprite chain.
	if (name == "cpu-distortion" or name == "direct-distortion") and rd != null:
		var gpu_draws: int = player.get_render_stats().get("cpu_sprite_gpu_draws", 0)
		if not check(gpu_draws > 0, label + ": the CPU sprite under the target is built on the GPU (%d)" % gpu_draws):
			return false
	var changed := 0
	if before.get_data() != after.get_data():
		for y in range(SIZE.y):
			for x in range(SIZE.x):
				var a := before.get_pixel(x, y)
				var b := after.get_pixel(x, y)
				if absf(a.r - b.r) + absf(a.g - b.g) + absf(a.b - b.b) > 0.05:
					changed += 1
	var drawn_in_scene := tinted_pixels(after)
	save(before, name + "-before")
	save(after, name + ("-game" if game_texture else "-runtime"))
	var texels := 0
	var blended := 0
	var sum := Vector2.ZERO
	if game_texture:
		var bytes := rd.texture_get_data(texture, 0)
		if not check(bytes.size() == SIZE.x * SIZE.y * 8, label + ": the slot texture reads back"):
			return false
		for y in range(SIZE.y):
			for x in range(SIZE.x):
				var offset := (y * SIZE.x + x) * 8
				if absf(bytes.decode_half(offset)) + absf(bytes.decode_half(offset + 2)) > 0.001:
					texels += 1
					sum += Vector2(x, y)
					if absf(bytes.decode_half(offset) - 0.2) + absf(bytes.decode_half(offset + 2) - 0.2) > 0.002:
						blended += 1
	var centroid := sum / maxf(texels, 1)
	print("OBS ", label, ": gpu-built CPU sprites ", player.get_render_stats().get("cpu_sprite_gpu_draws", 0))
	print("OBS ", label, ": changed ", changed, " tinted ", drawn_in_scene, " slot texels ", texels, " centroid ", centroid,
			" unbound ", ClassDB.class_call_static("LiberaRenderTargets", "get_unbound_slots_in_use"))
	finish(scene, player)
	if game_texture:
		ClassDB.class_call_static("LiberaRenderTargets", "unregister_render_target", SLOT)
		ClassDB.class_call_static("LiberaRenderTargets", "register_render_target_format", SLOT, 0, 1.0)
		rd.free_rid(texture)
		if not check(texels > 50, label + ": the sprites draw into the slot texture (%d texels)" % texels):
			return false
		# #343: a masked material's pixels reach the slot whole (0.2, 0.2), whatever their opacity; the cut ones are not there.
		if name == "direct-masked-distortion" and not check(blended == 0,
				label + ": every texel has the material's colour (%d do not)" % blended):
			return false
		# The fixtures emit around the effect's origin, the middle of the view: y down in the texture as on screen.
		if not check(centroid.distance_to(Vector2(SIZE) * 0.5) < SIZE.x * 0.25,
				label + ": the slot texture is centred (%s)" % [centroid]):
			return false
		# Upright: the CPU particles sit where the same particles draw into the scene without a target.
		if name == "cpu-distortion" and not check(centroid.distance_to(framebuffer_centroid) < 16.0,
				label + ": the slot texture is upright (%s, scene %s)" % [centroid, framebuffer_centroid]):
			return false
	if not check(drawn_in_scene == 0, label + ": nothing under the target draws into the scene (%d)" % drawn_in_scene):
		return false
	return check(changed > 20, label + ": the module Distortion moves scene pixels (%d)" % changed)


# #580: a play that the game shows to chosen cameras only reaches the slot of those cameras.
func chosen_cameras(name: String) -> bool:
	var scene := make_scene(true)
	for i in range(4):
		await process_frame
	await RenderingServer.frame_post_draw
	var before: Image = scene.viewport.get_texture().get_image()
	var player: Variant = await play(scene, name, "Left")
	if player == null:
		return false
	var without := moved_pixels(before, scene.viewport.get_texture().get_image())
	scene.camera.add_to_group("libera_view_Left")
	for i in range(3):
		player._advance(0.0)
		await process_frame
	await RenderingServer.frame_post_draw
	var within := moved_pixels(before, scene.viewport.get_texture().get_image())
	finish(scene, player)
	return check(without == 0, name + ": a camera that does not draw the Render View Left is not bent (%d)" % without) and \
			check(within > 20, name + ": a camera that draws it is (%d)" % within)


func moved_pixels(before: Image, after: Image) -> int:
	var moved := 0
	for y in range(SIZE.y):
		for x in range(SIZE.x):
			var a := before.get_pixel(x, y)
			var b := after.get_pixel(x, y)
			if absf(a.r - b.r) + absf(a.g - b.g) + absf(a.b - b.b) > 0.05:
				moved += 1
	return moved


# A renderer drawn through the slot's layer view (#132), the game's RGBA16F texture registered for the slot.
func layer(name: String, occluded: bool) -> bool:
	var label := name + (" (occluded)" if occluded else "")
	var scene := make_scene(true)
	if occluded:
		# An opaque quad between the camera and the effect: the slot's depth test hides the effect.
		var cover := MeshInstance3D.new()
		var quad := QuadMesh.new()
		quad.size = Vector2(16, 16)
		cover.mesh = quad
		var grey := StandardMaterial3D.new()
		grey.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
		grey.albedo_color = Color(0.5, 0.5, 0.5)
		cover.material_override = grey
		cover.position = Vector3(0, 0, 10)
		scene.viewport.add_child(cover)
	var rd := RenderingServer.get_rendering_device()
	var format := RDTextureFormat.new()
	format.format = RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT
	format.width = SIZE.x
	format.height = SIZE.y
	format.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_COLOR_ATTACHMENT_BIT \
			| RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT
	var texture := rd.texture_create(format, RDTextureView.new())
	if not check(texture.is_valid() and ClassDB.class_call_static("LiberaRenderTargets", "register_render_target", SLOT, texture),
			label + ": the game texture is registered for the slot"):
		return false
	var player: Variant = await play(scene, name)
	if player == null:
		return false
	var after: Image = load("res://liberafx_test_capture.gd").save(scene.viewport.get_texture().get_image(), "scene-viewport")
	var tinted := tinted_pixels(after)
	save(after, name + ("-occluded" if occluded else "-layer"))
	var bytes := rd.texture_get_data(texture, 0)
	var texels := 0
	var negative := 0
	var greenest := 0.0
	var blended := 0
	for i in range(SIZE.x * SIZE.y):
		var r := bytes.decode_half(i * 8)
		var g := bytes.decode_half(i * 8 + 2)
		if absf(r) + absf(g) > 0.001:
			texels += 1
			if absf(r - 0.2) + absf(g - 0.2) > 0.004:
				blended += 1
		greenest = maxf(greenest, g)
		if r < -0.1:
			negative += 1
	var gpu_draws: int = player.get_render_stats().get("cpu_sprite_gpu_draws", 0)
	print("OBS ", label, ": slot texels ", texels, " negative ", negative, " greenest ", greenest, " tinted ", tinted, " gpu-built CPU sprites ", gpu_draws)
	# #285 stage 1: the Engine Material sprite on the slot's layer is built on the GPU sprite chain too.
	if name == "slot-engine-material" and not check(gpu_draws > 0, label + ": the sprite is built on the GPU (%d)" % gpu_draws):
		finish(scene, player)
		return false
	finish(scene, player)
	ClassDB.class_call_static("LiberaRenderTargets", "unregister_render_target", SLOT)
	ClassDB.class_call_static("LiberaRenderTargets", "register_render_target_format", SLOT, 0, 1.0)
	rd.free_rid(texture)
	if not check(tinted == 0, label + ": nothing under the target draws into the scene (%d)" % tinted):
		return false
	if occluded:
		return check(texels == 0, label + ": the scene in front hides the layer from the slot (%d texels)" % texels)
	if not check(texels > 20, label + ": the renderer draws into the slot through its layer (%d texels)" % texels):
		return false
	# #489: a slot that adds takes the material's values (0.2, 0.2) as they are, although its alpha is 0.25.
	if name == "direct-material-metaball-distortion" and not check(blended == 0,
			label + ": every texel has the material's colour (%d of %d do not)" % [blended, texels]):
		return false
	# The Engine Material writes G = 0.5; the Mobile renderer's 10 bit colour buffer keeps half of what a material writes.
	if name == "slot-engine-material" and not check(absf(greenest - 0.5) < 0.01, label + ": the slot holds the value the material writes (%f, not 0.5)" % greenest):
		return false
	# The Engine Material writes R = -0.25: signed values reach the slot (Forward+: the Mobile renderer's colour buffer
	# keeps no negative values).
	return name != "slot-engine-material" or RenderingServer.get_current_rendering_method() != "forward_plus" or check(negative > 20, label + ": signed values reach the slot (%d)" % negative)


# A sprite drawn into the scene would tint the grey/white board; the composite only moves texels.
func tinted_pixels(image: Image) -> int:
	return load("res://liberafx_test_pixels.gd").where(image, func(color: Color) -> bool:
		return absf(color.r - color.g) > 0.05 or absf(color.g - color.b) > 0.05).size()


# The assets the #132 fixtures name: a green unshaded cube, a white ribbon texture and the Engine Material.
func bind(player: Variant) -> bool:
	var cube := BoxMesh.new()
	var green := StandardMaterial3D.new()
	green.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	green.albedo_color = Color(0.0, 0.6, 0.0)
	cube.material = green
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = "shader_type spatial;\nrender_mode unshaded, cull_disabled;\n" \
			+ "void fragment() { ALBEDO = vec3(-0.25, 0.5, 0.0); ALPHA = 1.0; }\n"
	return player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", cube) == 0 \
			and player.set_texture_binding("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture",
				ImageTexture.create_from_image(image)) == 0 \
			and player.set_material_binding("/Game/Materials/M_SlotLayer", material) == 0


func make_scene(board: bool) -> Dictionary:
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
	camera.size = 16.0
	camera.position = Vector3(0, 0, 20)
	camera.far = 100.0
	viewport.add_child(camera)
	camera.make_current()
	viewport.add_child(ClassDB.instantiate("LiberaPostProcessController"))
	if board:
		# A grey/white checkerboard behind the effect (8 texels per square): distortion shows as moved edges.
		var image := Image.create(SIZE.x, SIZE.y, false, Image.FORMAT_RGBA8)
		for y in range(SIZE.y):
			for x in range(SIZE.x):
				image.set_pixel(x, y, Color(0.9, 0.9, 0.9) if ((x >> 3) + (y >> 3)) % 2 == 0 else Color(0.3, 0.3, 0.3))
		var material := StandardMaterial3D.new()
		material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
		material.albedo_texture = ImageTexture.create_from_image(image)
		material.texture_filter = BaseMaterial3D.TEXTURE_FILTER_NEAREST
		var quad := QuadMesh.new()
		quad.size = Vector2(16, 16)
		var mesh := MeshInstance3D.new()
		mesh.mesh = quad
		mesh.material_override = material
		mesh.position = Vector3(0, 0, -5)
		viewport.add_child(mesh)
	return {"viewport": viewport, "camera": camera}


func play(scene: Dictionary, name: String, view := "") -> Variant:
	var package := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
	if not check(not package.is_empty(), name + ": compiler fixture exists"):
		return null
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	if not check(player != null, name + ": extension class loaded"):
		return null
	scene.viewport.add_child(player)
	if name.begins_with("slot-") and not check(bind(player), name + ": assets bind"):
		return null
	player.render_view = view
	if not check(player._play_package(package) == 0 and player.is_playing(), name + ": package loads and plays"):
		return null
	player.set_process_internal(false)
	# GPU particles emit one per second: advance past the first births.
	var steps := 120
	for i in range(steps):
		if not check(player._advance(2.0 / steps) == 0, name + ": package advances"):
			return null
		await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	return player


func finish(scene: Dictionary, player: Variant) -> void:
	player.stop()
	player.queue_free()
	scene.viewport.queue_free()


func save(image: Image, name: String) -> void:
	if not artifact_dir.is_empty():
		image.save_png(artifact_dir.path_join(name + ".png"))


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
