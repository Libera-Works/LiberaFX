extends SceneTree

# Render targets in Godot (docs/design/post-process.md §2.1, #131): sprites under a Render Texture target draw into
# the slot's texture, not into the scene, and the Distortion slot feeds the distortion composite.
# Fixtures: CommentImageSmokeTests --render-target-fixtures <dir> (framebuffer-default, cpu-, gpu- and
# direct-distortion.lfxp, whose sprites sit under the Distortion target with the distortion ring material).
# Each distortion fixture plays twice in front of a checkerboard: once with the game's own RenderingDevice texture
# registered for the slot (LiberaRenderTargets.register_render_target; its texels are read back), once with the
# runtime-owned texture (the default). Both times the scene must change only through the distortion composite
# (Forward+; the Mobile renderer has no composite, so its scene must not change at all).
# Needs a real window (GPU sprites); set LIBERAFX_PIXEL_ARTIFACTS to keep the captures.
const SIZE := Vector2i(256, 256)
const SLOT := "Distortion"
var artifact_dir := ""
# Where the Framebuffer CPU particle draws (the same simulation as cpu-distortion): the slot must match it.
var framebuffer_centroid := Vector2.ZERO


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
	var names: PackedStringArray = ClassDB.class_call_static("LiberaRenderTargets", "get_slot_names")
	if not check(names == PackedStringArray([SLOT]), "The default slot list is Distortion (%s)" % [names]):
		return
	if not await framebuffer():
		return
	for name in ["cpu-distortion", "gpu-distortion", "direct-distortion"]:
		if not await distortion(name, true):
			return
		if not await distortion(name, false):
			return
	print("PASS: Godot draws sprites under a Render Texture target into the slot and composites the distortion")
	quit(0)


# The same CPU particle without a target draws into the scene as before.
func framebuffer() -> bool:
	var scene := make_scene(false)
	var player: Variant = await play(scene, "framebuffer-default")
	if player == null:
		return false
	var image: Image = scene.viewport.get_texture().get_image()
	var count := 0
	var sum := Vector2.ZERO
	for y in range(image.get_height()):
		for x in range(image.get_width()):
			var color := image.get_pixel(x, y)
			if maxf(color.r, maxf(color.g, color.b)) > 0.02:
				count += 1
				sum += Vector2(x, y)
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
	var before: Image = scene.viewport.get_texture().get_image()
	var player: Variant = await play(scene, name)
	if player == null:
		return false
	var after: Image = scene.viewport.get_texture().get_image()
	var changed := 0
	var drawn_in_scene := 0
	for y in range(SIZE.y):
		for x in range(SIZE.x):
			var a := before.get_pixel(x, y)
			var b := after.get_pixel(x, y)
			if absf(a.r - b.r) + absf(a.g - b.g) + absf(a.b - b.b) > 0.05:
				changed += 1
			# A sprite drawn into the scene would tint the grey/white board; the composite only moves texels.
			if absf(b.r - b.g) > 0.05 or absf(b.g - b.b) > 0.05:
				drawn_in_scene += 1
	save(before, name + "-before")
	save(after, name + ("-game" if game_texture else "-runtime"))
	var texels := 0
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
	var centroid := sum / maxf(texels, 1)
	print("OBS ", label, ": changed ", changed, " tinted ", drawn_in_scene, " slot texels ", texels, " centroid ", centroid,
			" unbound ", ClassDB.class_call_static("LiberaRenderTargets", "get_unbound_slots_in_use"))
	finish(scene, player)
	if game_texture:
		ClassDB.class_call_static("LiberaRenderTargets", "unregister_render_target", SLOT)
		ClassDB.class_call_static("LiberaRenderTargets", "register_render_target_format", SLOT, 0, 1.0)
		rd.free_rid(texture)
		if not check(texels > 50, label + ": the sprites draw into the slot texture (%d texels)" % texels):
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
	# The composite needs an RGBA16F storage scene colour (Forward+); the Mobile renderer skips it (and says so).
	if RenderingServer.get_current_rendering_method() != "forward_plus":
		return check(changed == 0, label + ": without the composite the scene stays as it was (%d)" % changed)
	return check(changed > 20, label + ": the distortion composite moves scene pixels (%d)" % changed)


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


func play(scene: Dictionary, name: String) -> Variant:
	var package := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
	if not check(not package.is_empty(), name + ": compiler fixture exists"):
		return null
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	if not check(player != null, name + ": extension class loaded"):
		return null
	scene.viewport.add_child(player)
	if not check(player.play_package(package) == 0 and player.is_playing(), name + ": package loads and plays"):
		return null
	player.set_process(false)
	# GPU particles emit one per second: advance past the first births.
	var steps := 120
	for i in range(steps):
		if not check(player.advance(2.0 / steps) == 0, name + ": package advances"):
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
