extends SceneTree

# #146/#185 quality and LOD on ribbons, decals and Render Texture slot layers in Godot (docs/design/quality-lod.md §3.5),
# like Unreal and Unity. Fixtures: CommentImageSmokeTests --draw-order-fixtures <dir> (DrawOrderTests.QualityLodViews.cs).
# - quality-lod-views.lfxp: the visual-check scene with its red Decal (Godot (-2.5, 0, 0)) and its HDR ribbon ring
#   (Godot (-1.5, 0.5, -10)) drawn only on High within 20 m of the owner; the green Marker box draws everywhere. Two
#   SubViewports of one World3D look straight down from 5 m and 30 m above (0, 0, -5): the near view shows decal, ring
#   and marker, the far view only the marker.
# - quality-lod-slot-*.lfxp (Forward+ and Mobile: slots need a RenderingDevice): a Direct ribbon, a Direct model and a
#   GPU model under the Distortion slot, limited the same way. A slot is not per camera: with the camera 5 m away they
#   draw into the slot (game texture read back), with it 40 m away they do not.
# Needs a real window; LIBERAFX_PIXEL_ARTIFACTS keeps the captures.
const SIZE := Vector2i(320, 240)
const SLOT := "Distortion"
var artifact_dir := ""
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func fail(message: String) -> void:
	push_error("FAIL: " + message)
	failures += 1


func run() -> void:
	artifact_dir = OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	if DisplayServer.get_name() == "headless":
		push_error("FAIL: a real display backend is required")
		quit(1)
		return
	ClassDB.class_call_static("LiberaFxQuality", "set_tier", 2)
	await views()
	if RenderingServer.get_rendering_device() != null:
		for name in ["quality-lod-slot-direct-ribbon", "quality-lod-slot-direct-model", "quality-lod-slot-gpu-model"]:
			await slot(name)
	ClassDB.class_call_static("LiberaFxQuality", "set_tier", -1)
	if failures == 0:
		print("PASS: Godot limits ribbons, decals and Render Texture slot layers by quality and LOD")
		quit(0)
	else:
		push_error("FAIL: %d LOD renderer checks failed" % failures)
		quit(1)


func views() -> void:
	var package := FileAccess.get_file_as_bytes("res://quality-lod-views.lfxp")
	if package.is_empty():
		fail("compiler fixture res://quality-lod-views.lfxp is missing")
		return
	var world := World3D.new()
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	world.environment = environment
	var near_view := view_port(world)
	var far_view := view_port(world)
	var near_camera := top_down(near_view, 5.0)
	var far_camera := top_down(far_view, 30.0)
	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(40, 40)
	ground.mesh = plane
	var gray := StandardMaterial3D.new()
	gray.albedo_color = Color(0.5, 0.5, 0.5)
	ground.material_override = gray
	near_view.add_child(ground)
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-90, 0, 0)
	near_view.add_child(light)
	var owner := Node3D.new()
	near_view.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if player._play_package(package) != 0 or not player.is_playing():
		fail("quality-lod-views.lfxp does not play")
		return
	player.set_process_internal(false)
	for i in range(6):
		player._advance(1.0 / 60.0)
		await process_frame
	await RenderingServer.frame_post_draw
	var near_image := near_view.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(near_image, "near_image")
	var far_image := far_view.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(far_image, "far_image")
	save(near_image, "lod-renderers.near")
	save(far_image, "lod-renderers.far")
	var near := sample(near_image, near_camera)
	var far := sample(far_image, far_camera)
	print("OBS: near ", near, " far ", far)
	if not near.marker or not far.marker:
		fail("the green marker draws in both views: near %s far %s" % [near, far])
	if not near.decal or not near.ring:
		fail("5 m: the decal and the ribbon ring draw: %s" % near)
	if far.decal or far.ring:
		fail("30 m: neither the decal nor the ribbon ring draws: %s" % far)
	player.stop()
	near_view.queue_free()
	far_view.queue_free()


# The colours at the decal, the ring's rim and the marker, from the camera's projection of their Godot positions.
func sample(image: Image, camera: Camera3D) -> Dictionary:
	var decal := average(image, camera.unproject_position(Vector3(-2.5, 0, 0)))
	var ring := average(image, camera.unproject_position(Vector3(-2.5, 0.5, -10)))
	var marker := average(image, camera.unproject_position(Vector3(2.5, 0.05, 0)))
	return {
		"decal": decal.r > 1.5 * decal.g and decal.r > 0.1,
		# The HDR ring (tint 4, 2, 1) saturates to near white over the gray (0.5) ground; the lit marker is light green.
		"ring": ring.r + ring.g + ring.b > 2.4,
		"marker": marker.g > marker.r + 0.2,
		"colors": [decal, ring, marker],
	}


func average(image: Image, at: Vector2) -> Color:
	var sum := Color(0, 0, 0, 0)
	var n := 0
	for dy in range(-1, 2):
		for dx in range(-1, 2):
			var x := int(at.x) + dx
			var y := int(at.y) + dy
			if x < 0 or y < 0 or x >= image.get_width() or y >= image.get_height():
				continue
			sum += image.get_pixel(x, y)
			n += 1
	return sum / maxf(1.0, n)


func slot(name: String) -> void:
	var package := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
	if package.is_empty():
		fail("compiler fixture res://%s.lfxp is missing" % name)
		return
	var viewport := view_port(World3D.new())
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	viewport.world_3d.environment = environment
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 16.0
	camera.far = 200.0
	viewport.add_child(camera)
	camera.make_current()
	var rd := RenderingServer.get_rendering_device()
	var format := RDTextureFormat.new()
	format.format = RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT
	format.width = SIZE.x
	format.height = SIZE.y
	format.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_COLOR_ATTACHMENT_BIT \
			| RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT
	var texture := rd.texture_create(format, RDTextureView.new())
	if not ClassDB.class_call_static("LiberaRenderTargets", "register_render_target", SLOT, texture):
		fail(name + ": the game texture is not registered for the slot")
		return
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(player)
	bind(player)
	if player._play_package(package) != 0 or not player.is_playing():
		fail(name + ": does not play")
		return
	player.set_process_internal(false)
	var texels := {}
	for distance in [5.0, 40.0]:
		camera.position = Vector3(0, 0, distance)
		for i in range(60):
			player._advance(1.0 / 30.0)
			await process_frame
		await process_frame
		await RenderingServer.frame_post_draw
		texels[distance] = count_texels(rd.texture_get_data(texture, 0))
	print("OBS ", name, ": slot texels at 5 m ", texels[5.0], ", at 40 m ", texels[40.0])
	if texels[5.0] <= 20:
		fail("%s: with a camera 5 m away the renderer draws into the slot (%d texels)" % [name, texels[5.0]])
	if texels[40.0] != 0:
		fail("%s: with every camera 40 m away the renderer draws nothing into the slot (%d texels)" % [name, texels[40.0]])
	player.stop()
	player.queue_free()
	viewport.queue_free()
	ClassDB.class_call_static("LiberaRenderTargets", "unregister_render_target", SLOT)
	ClassDB.class_call_static("LiberaRenderTargets", "register_render_target_format", SLOT, 0, 1.0)
	rd.free_rid(texture)


func count_texels(bytes: PackedByteArray) -> int:
	var texels := 0
	for i in range(SIZE.x * SIZE.y):
		if absf(bytes.decode_half(i * 8)) + absf(bytes.decode_half(i * 8 + 2)) > 0.001:
			texels += 1
	return texels


# The assets the #132 slot fixtures name (as in render_target_smoke.gd).
func bind(player: Variant) -> void:
	var cube := BoxMesh.new()
	var green := StandardMaterial3D.new()
	green.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	green.albedo_color = Color(0.0, 0.6, 0.0)
	cube.material = green
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", cube)
	player.set_texture_binding("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture", ImageTexture.create_from_image(image))


func view_port(world: World3D) -> SubViewport:
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = world
	viewport.own_world_3d = false
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	return viewport


# An orthographic camera height metres above (0, 0, -5), looking down: screen up = Godot -Z.
func top_down(viewport: SubViewport, height: float) -> Camera3D:
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 16.0
	camera.far = 100.0
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(0, height, -5), Vector3(0, 0, -5), Vector3(0, 0, -1))
	camera.make_current()
	return camera


func save(image: Image, name: String) -> void:
	if not artifact_dir.is_empty():
		DirAccess.make_dir_recursive_absolute(artifact_dir)
		image.save_png(artifact_dir.path_join(name + ".png"))
