extends SceneTree

# #526 (docs/design/post-process.md §5.3, §8): the Controller, the entries of a Compositor and the rects after tone mapping. Two SubViewports with
# cameras of their own look at a wall of small squares in one world. modules.lfxp gives the values of all modules, and
# direct-distortion.lfxp draws into the buffer Distortion, and direct-front-distortion.lfxp says too that its right half stands in front (#525).
# Checks: without a Controller nothing changes and the log says once what to place; with one module on, the picture is the plain one
# with the module's formula worked out here, in both views; the order in the Compositor changes the picture; weights and switches work; a
# Compositor of the game stays as it is until it gets the passes; a rect takes its module over, also after a change of the size.
# Fixtures: CommentImageSmokeTests --post-process-fixtures and --render-target-fixtures. Needs a RenderingDevice.

const SIZE := Vector2i(256, 160)
const COMPARED := {"RadialBlur": 2, "ChromaticAberration": 3, "Negative": 4, "Vignette": 5, "Flash": 6}

class Ear extends Logger:
	var missing := 0
	var passes := 0
	var second := 0
	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor: bool, _type: int, _traces: Array[ScriptBacktrace]) -> void:
		var text := code + rationale
		if text.contains("the world already has a LiberaPostProcessController"):
			second += 1
		if text.contains("has no Controller for it"):
			missing += 1
		if text.contains("has none of the passes"):
			passes += 1

var ear := Ear.new()
var world := World3D.new()
var views: Array[SubViewport] = []
var cameras: Array[Camera3D] = []
var controller: Variant
var failures := 0


func _initialize() -> void:
	OS.add_logger(ear)
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	build()
	await frames(4)
	var plain := await picture("plain")
	var all: Variant = play("modules")
	await frames(6)
	expect(different(plain, await picture("no-controller")) == 0, "Without a Controller no module changes the screen")
	expect(ear.missing == 1, "The log says once what to place (%d)" % ear.missing)
	expect(warned(all), "The scene dock says it at the effect")
	all.free()

	for camera in cameras:
		camera.compositor = null
	controller = ClassDB.instantiate("LiberaPostProcessController")
	views[0].add_child(controller)
	await frames(3)
	expect(different(plain, await picture("controller-alone")) == 0, "A Controller without an effect changes nothing")
	expect(cameras[0].compositor == null, "and adds nothing to a camera")
	all = play("modules")
	expect(not warned(all), "With a Controller the scene dock says nothing")
	for name: String in COMPARED:
		only(COMPARED[name])
		var now := await picture("new-" + name)
		var other := different(expected(COMPARED[name], plain, all.global_position), now)
		print("OBS: ", name, " changes ", different(plain, now), " pixels, differs from its formula in ", other)
		expect(different(plain, now) > 1000 and other <= 40, name + " is its formula")
	var effects: Array[CompositorEffect] = cameras[1].compositor.compositor_effects
	expect(effects.size() == 7 and effects[0].is_class("LiberaPostProcessEffect") and effects[6].module == 6, "The camera got the buffers and six passes in the shipped order")
	only(2)
	await frames(3)
	for side in 2:
		var values: PackedFloat32Array = controller.get_module_values(cameras[side], 2)
		var at := cameras[side].unproject_position(all.global_position) / Vector2(SIZE)
		expect(values.size() == 3 and absf(values[0] - 0.8) < 1e-3 and Vector2(values[1], values[2]).distance_to(at) < 3e-3, "View %d has the centre of the blur in its own place: %s, %s" % [side, values, at])
	expect(controller.get_module_values(cameras[0], 6).is_empty(), "A module that the game has turned off is off")

	# The order, on a Compositor of the game.
	only(0)
	var order_a := await order(all, [2, 5])
	var order_b := await order(all, [5, 2])
	expect(different(order_a, order_b) > 300, "The order in the Compositor is the order on the screen")
	expect(ear.passes == 0, "Nothing to say about a Compositor with passes")
	for camera in cameras:
		var own: Array[CompositorEffect] = [CompositorEffect.new()]
		camera.compositor = Compositor.new()
		camera.compositor.compositor_effects = own
	weights(1.0)
	expect(different(plain, await picture("game-compositor")) == 0 and ear.passes == 1, "A Compositor of the game stays as it is, and the log says once what to press")
	for camera in cameras:
		expect(controller.add_passes(camera.compositor) and not controller.add_passes(camera.compositor), "The passes are added once")
	var everything := await picture("all")
	expect(different(plain, everything) > 1000, "All modules together")
	for on in [false, true]:
		var other: Variant = ClassDB.instantiate("LiberaPostProcessController")
		other.enabled = on
		controller.get_parent().add_child(other)
		expect(ear.second == (1 if on else 0), "Only a second Controller that is on is one too many")
		other.free()
	controller.weight = 0.0
	expect(different(plain, await picture("weight-0")) == 0, "Weight 0 is off")
	controller.weight = 1.0
	controller.enabled = false
	expect(different(plain, await picture("off")) == 0, "A Controller that is off is none")
	controller.enabled = true
	expect(different(everything, await picture("on-again")) == 0, "and on again")
	all.free()

	# The buffer.
	for camera in cameras:
		camera.compositor = null
	only(1)
	var ring := await shown("direct-distortion", "new-Distortion")
	print("OBS: Distortion changes ", different(plain, ring))
	expect(different(plain, ring) > 100, "Distortion moves the picture")
	# Over the left edge of the first view: at its right edge the buffer does not begin again.
	# The ring stands 3 m ahead, 1 m to the right and 2 m up, wherever its effect is: the cameras move.
	for camera in cameras:
		camera.position = Vector3(1 + 3.0 * SIZE.x / SIZE.y, 2, 0)
	await frames(3)
	var without := await picture("edge-plain")
	var edge := await shown("direct-distortion", "edge-Distortion")
	var left := Rect2i(0, 0, SIZE.x / 2, SIZE.y)
	var right := Rect2i(SIZE.x / 2, 0, SIZE.x / 2, SIZE.y)
	var near := different(without.get_region(left), edge.get_region(left))
	var far := different(without.get_region(right), edge.get_region(right))
	print("OBS: Distortion at the left edge changes ", near, " pixels on the left and ", far, " on the right")
	expect(near > 20 and far == 0, "Distortion at the left edge ends there")
	for camera in cameras:
		camera.position = Vector3.ZERO
	await frames(3)
	controller.set_module_weight(1, 0.5)
	expect(different(ring, await shown("direct-distortion", "half-Distortion")) > 20, "Half the weight is half the distortion")
	controller.set_module_weight(1, 1.0)

	# #525: what is in front stays where it is, once the buffer keeps B. One that keeps only R and G shows the picture of before.
	var changed := columns(plain, ring)
	expect(different(ring, await shown("direct-front-distortion", "front-not-kept")) == 0, "A buffer of two channels knows nothing in front")
	await keep_channels(1)
	expect(different(ring, await shown("direct-distortion", "front-nothing")) == 0, "Nothing in front is the same picture in a wider buffer")
	var in_front := columns(plain, await shown("direct-front-distortion", "front"))
	print("OBS: Distortion changes the columns ", changed, ", with its right half in front ", in_front)
	expect(in_front.x == changed.x and in_front.y <= (changed.x + changed.y) / 2 + 2, "The right half is not bent, and nothing of it is in the left one")

	# After tone mapping: with a linear tone mapper Distortion and Radial Blur show nearly the same there.
	var rects: Array[Control] = []
	for viewport in views:
		var layer := CanvasLayer.new()
		viewport.add_child(layer)
		var rect: Control = ClassDB.instantiate("LiberaScreenRect")
		rect.module = 1
		layer.add_child(rect)
		rects.append(rect)
	var rect_ring := await shown("direct-distortion", "rect-Distortion")
	print("OBS: Distortion in a rect: ", different(ring, rect_ring, 0.08), " pixels are far from the entry's, ", different(plain, rect_ring), " from the plain picture")
	expect(different(ring, rect_ring, 0.08) < different(plain, ring) / 4, "A rect draws the module, and the entry leaves it to the rect")
	in_front = columns(plain, await shown("direct-front-distortion", "rect-front"))
	expect(in_front.y > in_front.x and in_front.y <= (changed.x + changed.y) / 2 + 2, "A rect spares what is in front too")
	await keep_channels(0)
	expect(different(plain, await picture("rect-idle")) == 0, "A rect without an effect draws nothing")
	for viewport in views:
		viewport.size = SIZE / 2
	var small_plain := await picture("small-plain")
	var small := await shown("direct-distortion", "small-rect")
	expect(different(small_plain, small) > 25, "The rect draws after a change of the size too")
	for viewport in views:
		viewport.size = SIZE
	all = play("modules")
	for rect in rects:
		rect.module = 5
	only(5)
	var dark := await picture("rect-Vignette")
	expect(dark.get_pixel(2, 2).get_luminance() < plain.get_pixel(2, 2).get_luminance() * 0.9 and different(plain, dark) > 1000, "Another module in the rect")
	controller.free()
	expect(different(plain, await picture("controller-gone")) == 0, "Without the Controller the rect is gone too")
	expect(ear.missing == 1, "Still said once")
	OS.remove_logger(ear)
	if failures == 0:
		print("PASS: the Compositor and the rects show what the effects ask for, as the Controller lets them.")
	quit(1 if failures else 0)


func warned(effect: Variant) -> bool:
	return effect.has_method("_test_configuration_warnings") and "\n".join(effect._test_configuration_warnings()).contains("LiberaPostProcessController")


func build() -> void:
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.background_color = Color.BLACK
	world.environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	for side in 2:
		var viewport := SubViewport.new()
		viewport.size = SIZE
		viewport.world_3d = world
		viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
		root.add_child(viewport)
		var camera := Camera3D.new()
		camera.fov = 90.0
		camera.rotation_degrees = Vector3(0, -20.0 * side, 0)
		viewport.add_child(camera)
		camera.make_current()
		views.append(viewport)
		cameras.append(camera)
	# Squares of different brightness, so that every shift shows.
	var random := RandomNumberGenerator.new()
	random.seed = 526
	var squares := Image.create(48, 48, false, Image.FORMAT_RGB8)
	for y in 48:
		for x in 48:
			squares.set_pixel(x, y, Color(random.randf() * 0.75, random.randf() * 0.75, random.randf() * 0.75))
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.albedo_texture = ImageTexture.create_from_image(squares)
	var quad := QuadMesh.new()
	quad.size = Vector2(30, 30)
	quad.material = material
	var wall := MeshInstance3D.new()
	wall.mesh = quad
	wall.position = Vector3(0, 0, -7)
	views[0].add_child(wall)


func play(fixture: String) -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	player.position = Vector3(-1, -2, 0) if fixture.begins_with("direct") else Vector3(0.6, 0.4, -3)
	views[0].add_child(player)
	var bytes := FileAccess.get_file_as_bytes("res://" + fixture + ".lfxp")
	expect(not bytes.is_empty() and player._play_package(bytes) == 0, fixture + " plays")
	return player


func shown(fixture: String, label: String) -> Image:
	var player: Variant = play(fixture)
	await frames(6)
	var image := await picture(label)
	player.free()
	await frames(3)
	return image


# The module's formula (Core/Shared/Shaders/PostModules) on the plain picture, with the values of modules.lfxp.
func expected(module: int, plain: Image, at: Vector3) -> Image:
	var result := Image.create(plain.get_width(), plain.get_height(), false, Image.FORMAT_RGBA8)
	for side in 2:
		var view := Image.create(SIZE.x, SIZE.y, false, Image.FORMAT_RGBA8)
		view.blit_rect(plain, Rect2i(Vector2i(SIZE.x * side, 0), SIZE), Vector2i.ZERO)
		view.convert(Image.FORMAT_RGBAF)
		to_linear(view)
		var centre := cameras[side].unproject_position(at) / Vector2(SIZE)
		for y in SIZE.y:
			for x in SIZE.x:
				var uv := (Vector2(x, y) + Vector2(0.5, 0.5)) / Vector2(SIZE)
				var from := uv - Vector2(0.5, 0.5)
				var colour := sampled(view, uv)
				match module:
					2:
						# 24 steps up to a quarter of the way at strength 1, counting less and less, moved by a grain that stands still (#556).
						var mixed := x * 0.06711056 + y * 0.00583715
						var grain := fposmod(52.9829189 * fposmod(mixed, 1.0), 1.0)
						colour *= 0.01
						var weight := 0.01
						for tap in 24:
							var part: float = (tap + grain) / 24.0
							colour += sampled(view, uv.lerp(centre, 0.8 * 0.25 * part)) * (1.0 - part)
							weight += 1.0 - part
						colour /= weight
					3:
						var apart := from * 0.03 * sqrt(2.0)
						colour = Color(sampled(view, uv + apart).r, colour.g, sampled(view, uv - apart).b)
					4:
						colour = colour.lerp(Color(maxf(0, 1 - colour.r), maxf(0, 1 - colour.g), maxf(0, 1 - colour.b)), 0.4)
					5:
						colour *= 1.0 - 0.7 * smoothstep(0.35, 1.0, from.length() * sqrt(2.0))
					6:
						colour += Color(0.5, 0.2, 0.1)
				colour.a = 1.0
				result.set_pixel(SIZE.x * side + x, y, colour.clamp().linear_to_srgb())
	return result


func to_linear(image: Image) -> void:
	for y in image.get_height():
		for x in image.get_width():
			image.set_pixel(x, y, image.get_pixel(x, y).srgb_to_linear())


# As the sampler reads, between four texels.
func sampled(image: Image, uv: Vector2) -> Color:
	var at := uv.clamp(Vector2.ZERO, Vector2.ONE) * Vector2(SIZE) - Vector2(0.5, 0.5)
	var low := Vector2i(at.floor())
	var part := at - at.floor()
	var texel := func(x: int, y: int) -> Color: return image.get_pixelv(Vector2i(x, y).clamp(Vector2i.ZERO, SIZE - Vector2i.ONE))
	var above: Color = texel.call(low.x, low.y).lerp(texel.call(low.x + 1, low.y), part.x)
	return above.lerp(texel.call(low.x, low.y + 1).lerp(texel.call(low.x + 1, low.y + 1), part.x), part.y)


func order(_player: Variant, modules: Array) -> Image:
	for camera in cameras:
		var list: Array[CompositorEffect] = [ClassDB.instantiate("LiberaPostProcessEffect")]
		for module: int in modules:
			var effect: Variant = ClassDB.instantiate("LiberaScreenEffect")
			effect.module = module
			list.append(effect)
		camera.compositor = Compositor.new()
		camera.compositor.compositor_effects = list
	for module: int in modules:
		controller.set_module_weight(module, 1.0)
	return await picture("order-%d-%d" % modules)


func weights(value: float) -> void:
	for module in range(1, 7):
		controller.set_module_weight(module, value)


func only(module: int) -> void:
	for other in range(1, 7):
		controller.set_module_weight(other, 1.0 if other == module else 0.0)


# Both views, one beside the other.
func picture(label: String) -> Image:
	await frames(3)
	await RenderingServer.frame_post_draw
	var size := views[0].size
	var both := Image.create(size.x * 2, size.y, false, Image.FORMAT_RGBA8)
	for side in 2:
		var image := views[side].get_texture().get_image()
		image.convert(Image.FORMAT_RGBA8)
		both.blit_rect(image, Rect2i(Vector2i.ZERO, size), Vector2i(size.x * side, 0))
	load("res://liberafx_test_capture.gd").save(both, label)
	return both


# What the buffer Distortion keeps: 0 = R and G, 1 = all four. A view keeps its texture until its size changes.
func keep_channels(format: int) -> void:
	expect(ClassDB.class_call_static("LiberaRenderTargets", "register_render_target_format", "Distortion", format, 1.0), "The buffer takes the format")
	for size: Vector2i in [SIZE / 2, SIZE]:
		for viewport in views:
			viewport.size = size
		await frames(3)


# The first and the last column of the first view that differ.
func columns(a: Image, b: Image) -> Vector2i:
	var found := Vector2i(SIZE.x, -1)
	for x in SIZE.x:
		var column := Rect2i(x, 0, 1, SIZE.y)
		if different(a.get_region(column), b.get_region(column)) > 0:
			found = Vector2i(mini(found.x, x), x)
	return found


func different(a: Image, b: Image, allowed := 0.02) -> int:
	var count := 0
	for y in a.get_height():
		for x in a.get_width():
			var p := a.get_pixel(x, y)
			var q := b.get_pixel(x, y)
			if maxf(absf(p.r - q.r), maxf(absf(p.g - q.g), absf(p.b - q.b))) > allowed:
				count += 1
	return count


func frames(count: int) -> void:
	for _frame in count:
		await process_frame


func expect(condition: bool, what: String) -> void:
	if condition:
		return
	failures += 1
	push_error("FAIL: " + what)
