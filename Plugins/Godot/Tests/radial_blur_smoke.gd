extends SceneTree

# #556 (docs/design/post-process.md §10): the places of the radial blur. A camera looks at a wall of small squares 9 m away, with a plate 2 m away in
# front of its right half. radial-blur.lfxp takes every value of a place from outside, so several players are several places.
# Checks: the blur ends at its reach, as far across as down; what stands in front of the blast stays sharp, and without the depth test
# it does not; behind the camera there is no blur, except for one in the middle of the screen; two blasts each blur around themselves;
# a number of taps; a rect after tone mapping shows the same; without a place there is no pass and no texture;
# the particles of a Radial Blur Renderer are places too.
# Fixtures: CommentImageSmokeTests --post-process-fixtures. Compatibility has no RenderingDevice: there only the rect is checked.

const SIZE := Vector2i(320, 180)

var viewport := SubViewport.new()
var camera := Camera3D.new()
var plate: MeshInstance3D
var controller: Variant
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	build()
	controller = ClassDB.instantiate("LiberaPostProcessController")
	viewport.add_child(controller)
	plate.visible = false
	var plain := await picture("plain")
	if RenderingServer.get_rendering_device() == null:
		await compatibility(plain)
		quit(1 if failures else 0)
		return
	# A first blur makes what stays (shaders, the camera's compositor); after it the textures are the same again.
	var first: Variant = place(Vector3(0, 0, -5), {})
	expect(different(plain, await picture("whole"), Rect2i(Vector2i.ZERO, SIZE)) > 5000, "Without a reach the whole screen is blurred")
	first.free()
	await frames(4)
	var idle := textures()

	# 5 m away with 90 degrees the view is 10 m high, so a reach of 2 m is 36 pixels.
	var one: Variant = place(Vector3(0, 0, -5), {"Reach": 2.0, "Length": 0.6})
	var ball := await picture("reach")
	print("OBS: bytes of textures without a place ", idle, ", with one ", textures())
	expect(textures() > idle, "A place needs its buffer")
	var middle := SIZE / 2
	var inside := different(plain, ball, Rect2i(middle - Vector2i(24, 24), Vector2i(48, 48)))
	var beside := different(plain, ball, Rect2i(Vector2i.ZERO, Vector2i(middle.x - 38, SIZE.y))) + different(plain, ball, Rect2i(Vector2i.ZERO, Vector2i(SIZE.x, middle.y - 38)))
	expect(inside > 1000 and beside == 0, "The blur ends at its reach, across and down (%d inside, %d outside)" % [inside, beside])
	var rows := spread(plain, ball)
	expect(absi(rows.x - rows.y) <= 6, "It is round: %s" % rows)
	one.set_property("InnerRadius", 0.6)
	one.set_property("Softness", 0.1)
	expect(different(plain, await picture("inner"), Rect2i(middle - Vector2i(12, 12), Vector2i(24, 24))) == 0, "The middle stays sharp")
	one.set_property("InnerRadius", 0.0)
	one.set_property("Opacity", 0.5)
	var half := await picture("half")
	expect(different(ball, half, whole()) > 500 and different(plain, half, whole()) > 500, "Half the opacity lies between")
	one.set_property("Opacity", 1.0)
	one.set_property("Length", 0.0)
	one.set_property("Spin", 30.0)
	expect(different(ball, await picture("spin"), whole()) > 1000, "A turn is another picture")
	one.set_property("Spin", 0.0)
	one.set_property("Length", 0.6)
	controller.radial_blur_taps = 8
	expect(controller.radial_blur_taps == 8 and different(ball, await picture("taps-8"), whole(), 0.004) > 100, "Fewer taps are coarser")
	controller.radial_blur_taps = 24
	one.free()

	# In front: the plate is nearer than the blast.
	plate.visible = true
	var plated := await picture("plate")
	one = place(Vector3(0, 0, -6), {"Reach": 4.0, "Length": 0.6})
	var front := await picture("in-front")
	var on_plate := Rect2i(middle.x + 4, 20, middle.x - 24, SIZE.y - 40)
	var on_wall := Rect2i(middle.x - 60, 40, 54, SIZE.y - 80)
	expect(different(plated, front, on_plate) == 0 and different(plated, front, on_wall) > 1500, "What stands in front of the blast stays sharp (%d, %d)" % [different(plated, front, on_plate), different(plated, front, on_wall)])
	# The plate is bright green: none of it gets into the wall behind it.
	var green := 0
	for y in range(on_wall.position.y, on_wall.end.y):
		for x in range(on_wall.position.x, on_wall.end.x):
			var pixel := front.get_pixel(x, y)
			green += 1 if pixel.g > pixel.r + 0.3 and pixel.g > pixel.b + 0.3 else 0
	expect(green == 0, "The light of what stands in front does not smear into what is behind it (%d)" % green)
	one.set_property("DepthTest", false)
	expect(different(plated, await picture("no-test"), on_plate) > 300, "Without the test it is blurred too")
	one.free()
	plate.visible = false

	# Behind the camera, and in the middle of the screen whatever the camera sees.
	one = place(Vector3(0, 0, 5), {})
	expect(different(plain, await picture("behind"), whole()) == 0 and controller.get_module_values(camera, 2).is_empty(), "A blast behind the camera blurs nothing")
	expect(textures() <= idle, "and has no buffer (%d, %d)" % [textures(), idle])
	one.set_property("AtScreenCenter", true)
	expect(different(plain, await picture("at-centre"), whole()) > 5000, "In the middle of the screen it is seen from everywhere")
	one.free()

	# At the left edge: the buffer does not begin again at the right one.
	one = place(Vector3(-5 * 16.0 / 9.0, 0, -5), {"Reach": 1.5, "Length": 0.6})
	var edge := await picture("at-the-edge")
	expect(different(plain, edge, Rect2i(0, 0, 60, SIZE.y)) > 200 and different(plain, edge, Rect2i(60, 0, SIZE.x - 60, SIZE.y)) == 0, "A blur at the left edge ends there")
	one.free()

	# A small blast beside a large one: around it the picture is the one that it makes alone.
	var small := {"Reach": 1.0, "Length": 0.6}
	one = place(Vector3(3.5, 0, -5), small)
	var alone := await picture("small-alone")
	var large: Variant = place(Vector3(-3.5, 0, -5), {"Reach": 4.5, "Length": 0.6})
	var both := await picture("both")
	var around := Rect2i(middle + Vector2i(63 - 9, -9), Vector2i(18, 18))
	expect(different(alone, both, around) == 0 and different(alone, both, whole()) > 1500, "Each blast blurs around itself (%d)" % different(alone, both, around))

	# After tone mapping, with the same buffer and the depth that a canvas has not.
	plate.visible = true
	var entry := await picture("entry")
	var layer := CanvasLayer.new()
	viewport.add_child(layer)
	var rect: Control = ClassDB.instantiate("LiberaScreenRect")
	rect.module = 2
	layer.add_child(rect)
	var drawn := await picture("rect")
	print("OBS: the rect differs from the entry in ", different(entry, drawn, whole(), 0.08), " pixels, the entry from the plain picture in ", different(plated, entry, whole()))
	expect(different(entry, drawn, whole(), 0.08) < different(plated, entry, whole()) / 8, "A rect shows the same")
	one.free()
	large.free()
	expect(different(plated, await picture("rect-idle"), whole()) == 0, "and nothing without a place")
	await cards(plain)
	if failures == 0:
		print("PASS: the places of the radial blur: reach, depth, behind the camera, several at once, after tone mapping, nothing left when there is none.")
	quit(1 if failures else 0)


# radial-blur-cards*.lfxp: three particles with a Radial Blur Renderer, 1 m apart, each with a reach of 2 m; 18 pixels are a metre.
func cards(plain: Image) -> void:
	plate.visible = false
	var root_picture: Image
	for file: String in ["radial-blur-cards", "radial-blur-cards-group"]:
		var player: Variant = place(Vector3(1, 0, -5), {}, file)
		var seen := await picture(file)
		var size := spread(plain, seen)
		var most := Rect2i(SIZE / 2 - Vector2i(58, 40), Vector2i(116, 80))
		expect(different(plain, seen, most) > 1000 and different(plain, seen, whole()) == different(plain, seen, most), file + ": each particle blurs up to its reach")
		expect(size.x > size.y + 20, file + ": the three places lie side by side: %s" % size)
		if root_picture == null:
			root_picture = seen
		else:
			expect(different(root_picture, seen, whole()) == 0, "In a group the cards are the same")
		player.free()
		player = place(Vector3(1, 0, 5), {}, file) # a new one: the particles stay where they were born
		expect(different(plain, await picture(file + "-behind"), whole()) == 0, file + ": behind the camera there is no blur")
		player.free()


# No compositor and no buffer: the rect adds up the places itself, without the depth of the scene.
func compatibility(plain: Image) -> void:
	var layer := CanvasLayer.new()
	viewport.add_child(layer)
	var rect: Control = ClassDB.instantiate("LiberaScreenRect")
	rect.module = 2
	layer.add_child(rect)
	expect(different(plain, await picture("idle"), whole()) == 0, "Nothing without a place")
	var one: Variant = place(Vector3(-3.5, 0, -5), {"Reach": 1.0, "Length": 0.6})
	var other: Variant = place(Vector3(3.5, 0, -5), {"Reach": 1.0, "Length": 0.6})
	var now := await picture("compatibility")
	var left := different(plain, now, Rect2i(80, 72, 34, 36))
	var right := different(plain, now, Rect2i(206, 72, 34, 36))
	expect(left > 200 and right > 200 and different(plain, now, Rect2i(120, 0, 80, SIZE.y)) == 0, "Two places blur around themselves (%d, %d)" % [left, right])
	one.free()
	other.free()
	if failures == 0:
		print("PASS: the places of the radial blur in the Compatibility renderer.")


func build() -> void:
	viewport.size = SIZE
	viewport.own_world_3d = true
	viewport.world_3d = World3D.new()
	viewport.world_3d.environment = Environment.new()
	viewport.world_3d.environment.background_mode = Environment.BG_COLOR
	viewport.world_3d.environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	camera.fov = 90.0
	viewport.add_child(camera)
	camera.make_current()
	var random := RandomNumberGenerator.new()
	random.seed = 556
	var squares := Image.create(96, 96, false, Image.FORMAT_RGB8)
	for y in 96:
		for x in 96:
			var grey := random.randf() * 0.75
			squares.set_pixel(x, y, Color(grey, grey, grey))
	viewport.add_child(quad(Vector2(44, 44), Vector3(0, 0, -9), Color.WHITE, ImageTexture.create_from_image(squares)))
	# Its left edge stands in the middle of the view.
	plate = quad(Vector2(6, 6), Vector3(3, 0, -2), Color(0.1, 0.9, 0.1), ImageTexture.create_from_image(squares))
	(plate.mesh.surface_get_material(0) as StandardMaterial3D).emission_enabled = true
	(plate.mesh.surface_get_material(0) as StandardMaterial3D).emission = Color(0.0, 0.6, 0.0)
	viewport.add_child(plate)


func quad(size: Vector2, at: Vector3, tint: Color, texture: Texture2D) -> MeshInstance3D:
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.albedo_texture = texture
	material.albedo_color = tint
	var mesh := QuadMesh.new()
	mesh.size = size
	mesh.material = material
	var node := MeshInstance3D.new()
	node.mesh = mesh
	node.position = at
	return node


func place(at: Vector3, values: Dictionary, file := "radial-blur") -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	player.position = at
	viewport.add_child(player)
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % file)
	expect(not bytes.is_empty() and player._play_package(bytes) == 0, file + " plays")
	if file == "radial-blur":
		expect(player.set_property("Strength", 1.0) == 0, "The strength is set from outside")
	for key: String in values:
		expect(player.set_property(key, values[key]) == 0, key + " is set from outside")
	return player


func textures() -> int:
	return RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TEXTURE_MEM_USED)


func whole() -> Rect2i:
	return Rect2i(Vector2i.ZERO, SIZE)


# How wide and how high the changed part is.
func spread(a: Image, b: Image) -> Vector2i:
	var box := Rect2i()
	for y in SIZE.y:
		for x in SIZE.x:
			if differs(a.get_pixel(x, y), b.get_pixel(x, y), 0.03):
				box = Rect2i(x, y, 1, 1) if box.size == Vector2i.ZERO else box.expand(Vector2i(x, y))
	return box.size


func differs(p: Color, q: Color, allowed: float) -> bool:
	return maxf(absf(p.r - q.r), maxf(absf(p.g - q.g), absf(p.b - q.b))) > allowed


func different(a: Image, b: Image, part: Rect2i, allowed := 0.02) -> int:
	var count := 0
	for y in range(part.position.y, part.end.y):
		for x in range(part.position.x, part.end.x):
			count += 1 if differs(a.get_pixel(x, y), b.get_pixel(x, y), allowed) else 0
	return count


func picture(label: String) -> Image:
	await frames(5)
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	image.convert(Image.FORMAT_RGBA8)
	load("res://liberafx_test_capture.gd").save(image, label)
	return image


func frames(count: int) -> void:
	for _frame in count:
		await process_frame


func expect(condition: bool, what: String) -> void:
	if condition:
		return
	failures += 1
	push_error("FAIL: " + what)
