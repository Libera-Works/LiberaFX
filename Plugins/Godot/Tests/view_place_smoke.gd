extends SceneTree

# #125 the View Place (docs/design/ui-effects.md §2, §5.5) in the three renderers. It prints its numbers (OBS) and saves pictures.
#  1. On the layer of a tag additive light is drawn without opacity; it looks as in the view Game, with and without fog.
#  2. An effect in a place looks as the same effect seen by a 3D camera over the same background: at two UI scales, and in a
#     viewport with HDR 2D.
#  3. Places that overlap, with a button between them and one in a CanvasLayer: none erases what was drawn before it.
#  4. A place without a playing effect draws no picture and copies no screen; of ten places only the one that plays does.
#  5. The names, the refusals, sizes and margin, PlaceSize, removal, and effects of the game that stand on a stage.
#  6. follow_canvas: a point of the level is on the same pixel in the level and in the place, whatever the Camera2D does.
# The effects of 1 and 2 with procedural textures need Forward+ or Mobile; Compatibility has the hit mark and a soft quad.
const PackageScript := preload("res://liberafx_package.gd")
const CELL := Vector2i(300, 240)
const DT := 1.0 / 60.0
const BACK := 1 << 10 # the layer of the 3D reference's background
# package, frames, height in metres, the picture's centre above the effect
const EFFECTS := [["HitMarkCritical", 9, 3.0, 0.0], ["ReferenceSmoke", 120, 5.0, 1.6], ["ReferenceFire", 90, 3.6, 1.2]]
var capture: Object
var place_class: Variant
var failures := 0
var compatibility := false
var pattern: ImageTexture
var bytes := {}
var hdr_told := false


func _initialize() -> void:
	run.call_deferred()


func fail(message: String) -> void:
	push_error("FAIL: " + message)
	failures += 1


func check(ok: bool, message: String) -> void:
	if not ok:
		fail(message)


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	capture = load("res://liberafx_test_capture.gd")
	compatibility = RenderingServer.get_current_rendering_method() == "gl_compatibility"
	pattern = ImageTexture.create_from_image(background())
	for name in ["HitMarkCritical", "ReferenceSmoke", "ReferenceFire", "render-view-game", "render-view-minimap", "place-size"]:
		bytes[name] = FileAccess.get_file_as_bytes("res://%s.lfxp" % name)
		if bytes[name].is_empty():
			fail("res://%s.lfxp is missing" % name)
	if failures == 0:
		refusals()
		await additive_keeps_its_pixels()
		await looks_like_the_3d_scene()
		await neighbours()
		await costs_nothing()
		await sizes()
		await effects_of_the_game()
		await follows()
	if failures == 0:
		print("PASS: the View Place shows effects as the 3D scene does, and only while they play")
	quit(0 if failures == 0 else 1)


# ---- helpers ------------------------------------------------------------------------------------------------------------

func add_place(parent: Node, view: String, position := Vector2.ZERO, size := Vector2.ZERO, pixels_per_metre := 100.0) -> Variant:
	return ClassDB.class_call_static("LiberaFxViewPlace", "add_view_place", parent, view, position, size, pixels_per_metre)


func package(name: String) -> Resource:
	var resource: Resource = PackageScript.new()
	resource.package_bytes = bytes[name]
	return resource


# An effect of a place that this test advances.
func add_effect(place: Variant, name: String, frames := 1) -> Variant:
	var effect: Variant = place.add_effect(package(name))
	if effect == null or not effect.is_playing():
		fail(name + " does not play in a place")
		return null
	effect.set_process(false)
	for frame in frames:
		effect._advance(DT)
	return effect


func screen_of(size: Vector2i) -> SubViewport:
	var screen := SubViewport.new()
	screen.size = size
	screen.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(screen)
	return screen


func ui_of(screen: SubViewport) -> Control:
	var ui := Control.new()
	ui.set_anchors_preset(Control.PRESET_FULL_RECT)
	screen.add_child(ui)
	return ui


func settle() -> void:
	for frame in 2:
		await process_frame
		await RenderingServer.frame_post_draw


func shot(screen: SubViewport) -> Image:
	var image := screen.get_texture().get_image()
	if screen.use_hdr_2d and not hdr_told:
		hdr_told = true
		print("OBS: HDR 2D | the picture's format is ", image.get_format())
	# With HDR 2D the values are linear light, except in Compatibility.
	if image.get_format() >= Image.FORMAT_RF and image.get_format() <= Image.FORMAT_RGBAH and not compatibility:
		for y in image.get_height(): # Image.linear_to_srgb has 8 bits only
			for x in image.get_width():
				image.set_pixel(x, y, image.get_pixel(x, y).clamp().linear_to_srgb())
	image.convert(Image.FORMAT_RGB8)
	return image


func background() -> Image:
	var image := Image.create(CELL.x, CELL.y, false, Image.FORMAT_RGBA8)
	for band in 3:
		image.fill_rect(Rect2i(band * CELL.x / 3, 0, CELL.x / 3, CELL.y), [Color8(30, 32, 40), Color8(128, 128, 128), Color8(225, 225, 220)][band])
	image.fill_rect(Rect2i(20, CELL.y / 2 - 28, CELL.x - 40, 56), Color8(60, 110, 170))
	return image


# x: the mean, y: the largest difference of a channel, z: the share of the sampled pixels that differ.
func difference(a: Image, b: Image) -> Vector3:
	var sum := 0.0
	var largest := 0.0
	var changed := 0
	var count := 0
	for y in range(0, mini(a.get_height(), b.get_height()), 2):
		for x in range(0, mini(a.get_width(), b.get_width()), 2):
			var c := a.get_pixel(x, y)
			var d := b.get_pixel(x, y)
			var off := maxf(absf(c.r - d.r), maxf(absf(c.g - d.g), absf(c.b - d.b)))
			sum += absf(c.r - d.r) + absf(c.g - d.g) + absf(c.b - d.b)
			largest = maxf(largest, off)
			changed += 1 if off > 0.0 else 0
			count += 1
	return Vector3(sum / (count * 3), largest, float(changed) / count)


func text(value: Vector3) -> String:
	return "mean %.7f, largest %.1f of 255, pixels %.2f %%" % [value.x, value.y * 255.0, value.z * 100.0]


func dark_environment(fog := false) -> Environment:
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_DISABLED
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	environment.fog_enabled = fog
	environment.fog_light_color = Color(0.4, 0.5, 0.9)
	environment.fog_density = 0.05
	return environment


# A 3D camera over the pattern as a picture in the scene: what a place has to look like.
func reference(size: Vector2i, height: float, at: Transform3D, layers: int, fog := false) -> SubViewport:
	var viewport := screen_of(size)
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = height
	camera.far = 200.0
	camera.cull_mask = layers | BACK
	camera.environment = dark_environment(fog)
	viewport.add_child(camera)
	camera.global_transform = at
	camera.make_current()
	var quad := MeshInstance3D.new()
	quad.mesh = QuadMesh.new()
	quad.mesh.size = Vector2(height * CELL.x / CELL.y, height)
	quad.layers = BACK
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.disable_fog = true
	material.albedo_texture = pattern
	material.texture_filter = BaseMaterial3D.TEXTURE_FILTER_NEAREST
	quad.material_override = material
	viewport.add_child(quad)
	quad.global_position = at.origin - Vector3(0, 0, at.origin.z) + Vector3(0, 0, at.origin.z - 60.0)
	return viewport


func pattern_rect(parent: Node, position := Vector2.ZERO) -> TextureRect:
	var item := TextureRect.new()
	item.texture = pattern
	item.position = position
	item.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	parent.add_child(item)
	return item


func names_of_effects() -> Array:
	return EFFECTS.slice(0, 1) if compatibility else EFFECTS


# ---- 1. the additive shader ----------------------------------------------------------------------------------------------

# An effect of the view Game keeps blend_add. On the layer of another view, light has no opacity: that view must look the same.
func additive_keeps_its_pixels() -> void:
	var eye := Camera3D.new() # the game's
	eye.projection = Camera3D.PROJECTION_ORTHOGONAL
	root.add_child(eye)
	for entry in names_of_effects():
		for fog in [false, true]:
			var shots := []
			for tagged in [false, true]:
				var place: Variant = add_place(root_control(), "Hud", Vector2.ZERO, Vector2(8, 8))
				var effect: Variant
				if tagged:
					effect = place.add_effect(package(entry[0]))
				else:
					effect = ClassDB.instantiate("LiberaFxEffect")
					root.add_child(effect)
					effect.global_position = place.place_to_world(Vector2(4, 4))
				eye.global_transform = camera_of(place).global_transform # sparks turn to the camera of their view
				eye.make_current()
				effect.seed = 7 # the same particles both times
				check(effect._play_package(bytes[entry[0]]) == 0, entry[0] + " plays")
				effect.set_process(false)
				for frame in entry[1]:
					effect._advance(DT)
				var at := Transform3D(Basis(), effect.global_position + Vector3(0, entry[3], 10))
				var viewport := reference(CELL, entry[2], at, camera_of(place).cull_mask if tagged else 0xFFFFF & ~BACK, fog)
				await settle()
				shots.append(shot(viewport))
				if not tagged:
					effect.free()
				viewport.free()
				place.free()
				await process_frame
			var off := difference(shots[0], shots[1])
			capture.save(shots[0], "%s_game_%s" % [entry[0], fog])
			capture.save(shots[1], "%s_tag_%s" % [entry[0], fog])
			print("OBS: additive in the 3D scene, view Game against a view with a tag | ", entry[0], " | fog ", fog, " | ", text(off))
			# With fog: Compatibility gives such light no fog; Mobile cuts light brighter than 2 off before the fog, not after it.
			if not fog or not (compatibility or RenderingServer.get_current_rendering_method() == "mobile"):
				check(off.y <= 3.01 / 255.0 and off.x < 0.001, "%s (fog %s): a view with a tag looks different: %s" % [entry[0], fog, text(off)])
	eye.free()


func root_control() -> Control:
	var control: Control = root.get_node_or_null("Ui")
	if control == null:
		control = Control.new()
		control.name = "Ui"
		root.add_child(control)
	return control


# ---- 2. the look ---------------------------------------------------------------------------------------------------------

# A soft round quad on the place's layer: alpha blending without a procedural texture, for every renderer.
func soft_quad(layers: int) -> MeshInstance3D:
	var gradient := GradientTexture2D.new()
	gradient.fill = GradientTexture2D.FILL_RADIAL
	gradient.fill_from = Vector2(0.5, 0.5)
	gradient.fill_to = Vector2(1.0, 0.5)
	gradient.gradient = Gradient.new()
	gradient.gradient.colors = PackedColorArray([Color(0.75, 0.7, 0.65, 0.9), Color(0.75, 0.7, 0.65, 0.0)])
	var quad := MeshInstance3D.new()
	quad.mesh = QuadMesh.new()
	quad.mesh.size = Vector2(2.6, 2.6)
	quad.layers = layers
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	material.albedo_texture = gradient
	quad.material_override = material
	return quad


func looks_like_the_3d_scene() -> void:
	var rows := []
	for entry in names_of_effects():
		rows.append(entry + [false])
	rows.append(["HitMarkCritical", 9, 3.0, 0.0, true])
	var sheet := Image.create(CELL.x * 3 + 16, rows.size() * (CELL.y + 8), false, Image.FORMAT_RGB8)
	for index in rows.size():
		var entry: Array = rows[index]
		var title: String = entry[0] + (" and a soft quad" if entry[4] else "")
		for way in [[1.0, false], [1.5, false], [1.0, true]]:
			var scale: float = way[0]
			var hdr: bool = way[1]
			var screen := screen_of(Vector2i(Vector2(CELL) * scale))
			screen.use_hdr_2d = hdr
			var ui := Control.new()
			ui.scale = Vector2.ONE * scale
			screen.add_child(ui)
			pattern_rect(ui)
			var place: Variant = add_place(ui, "Hud", Vector2.ZERO, Vector2(CELL))
			place.height_in_metres = entry[2]
			var effect: Variant = add_effect(place, entry[0], entry[1])
			if effect == null:
				return
			effect.position = Vector3(0, -entry[3], 0)
			effect._advance(0.0)
			if entry[4]:
				effect.add_child(soft_quad(camera_of(place).cull_mask))
			await settle()
			var centre: Vector3 = place.place_to_world(Vector2(CELL) / 2.0)
			var viewport := reference(screen.size, entry[2], Transform3D(Basis(), centre + Vector3(0, 0, 10)), camera_of(place).cull_mask)
			var plain: SubViewport = null
			if scale == 1.0 and not hdr:
				plain = screen_of(CELL)
				pattern_rect(plain)
				var picture := Sprite2D.new()
				picture.centered = false
				picture.texture = place.get_child(0, true).get_texture()
				picture.material = CanvasItemMaterial.new()
				picture.material.blend_mode = CanvasItemMaterial.BLEND_MODE_PREMULT_ALPHA
				plain.add_child(picture)
			await settle()
			var wanted := shot(viewport)
			var shown := shot(screen)
			var off := difference(wanted, shown)
			print("OBS: in a place | ", title, " | UI scale ", scale, " | HDR 2D ", hdr, " | ", text(off), " | without the effect ", text(difference(wanted, pattern_image(screen.size))))
			if not compatibility: # reported only: Compatibility adds sRGB values in its 3D scene too
				check(off.x < 0.002, "%s at UI scale %s, HDR 2D %s, does not look as in the 3D scene: %s" % [title, scale, hdr, text(off)])
			if plain:
				var simple := shot(plain)
				print("OBS: in a place | ", title, " | added as sRGB values (premultiplied, no copy of the screen) | ", text(difference(wanted, simple)))
				for column in 3:
					sheet.blit_rect([wanted, shown, simple][column], Rect2i(Vector2i.ZERO, CELL), Vector2i(column * (CELL.x + 8), index * (CELL.y + 8)))
				plain.free()
			viewport.free()
			screen.free()
			await process_frame
	capture.save(sheet, "look")


func pattern_image(size: Vector2i) -> Image:
	var image := background()
	image.convert(Image.FORMAT_RGB8)
	image.resize(size.x, size.y, Image.INTERPOLATE_NEAREST)
	return image


func camera_of(place: Variant) -> Camera3D:
	return place.get_child(0, true).get_camera_3d()


# ---- 3. neighbours -------------------------------------------------------------------------------------------------------

func neighbours() -> void:
	var screen := screen_of(Vector2i(640, 360))
	var ui := ui_of(screen)
	pattern_rect(ui).size = Vector2(640, 360)
	var first: Variant = add_place(ui, "Hud", Vector2(40, 60), Vector2(300, 240))
	var button := ColorRect.new() # drawn after the first place, so the screen that one copied does not have it
	button.color = Color8(40, 160, 60)
	button.position = Vector2(200, 130)
	button.size = Vector2(320, 100)
	ui.add_child(button)
	var second: Variant = add_place(button, "Hud", Vector2.ZERO, button.size)
	second.margin = 60.0
	var layer := CanvasLayer.new()
	layer.transform = Transform2D(0.0, Vector2(15, -10))
	screen.add_child(layer)
	var title := ColorRect.new()
	title.color = Color8(170, 60, 60)
	title.position = Vector2(400, 200)
	title.size = Vector2(200, 60)
	layer.add_child(title)
	var third: Variant = add_place(layer, "Hud", Vector2(400, 170), Vector2(200, 120))
	await settle()
	var before := shot(screen)
	var places := [first, second, third]
	var effects := []
	for index in places.size():
		var effect: Variant = add_effect(places[index], "HitMarkCritical", 9)
		if effect == null:
			return
		effects.append(effect)
		await settle()
		var after := shot(screen)
		capture.save(places[index].get_child(0, true).get_texture().get_image(), "place_%d" % index)
		var area: Rect2i = places[index]._test_state().copy
		var darker := 0
		var lighter := 0
		var outside := 0
		for y in range(0, 360, 2):
			for x in range(0, 640, 2):
				var c := after.get_pixel(x, y)
				var d := before.get_pixel(x, y)
				if c.r < d.r - 0.006 or c.g < d.g - 0.006 or c.b < d.b - 0.006:
					darker += 1
				elif c.get_luminance() > d.get_luminance() + 0.02:
					lighter += 1
				if c != d and not area.has_point(Vector2i(x, y)):
					outside += 1
		print("OBS: place ", index + 1, " of three over each other | copies ", area, " | pixels lighter ", lighter, ", darker ", darker, ", changed outside it ", outside)
		check(lighter > 100, "place %d shows its light" % (index + 1))
		check(darker == 0, "place %d erases what was drawn before it (%d pixels)" % [index + 1, darker])
		check(outside == 0, "place %d changes pixels outside itself" % (index + 1))
		before = after
	capture.save(before, "neighbours")
	check(second._test_state().copy == Rect2i(140, 70, 440, 220), "the second place copies its rectangle with the margin: %s" % second._test_state().copy)
	check(third._test_state().copy == Rect2i(415, 160, 200, 120), "the place in a CanvasLayer copies where the layer is: %s" % third._test_state().copy)
	first.modulate.a = 0.0
	await settle()
	var gone := shot(screen)
	first.visible = false
	await settle()
	check(difference(gone, shot(screen)).y == 0.0, "a place faded to nothing shows nothing")
	screen.free()


# ---- 4. an empty place ---------------------------------------------------------------------------------------------------

func costs_nothing() -> void:
	var screen := screen_of(Vector2i(640, 360))
	var ui := ui_of(screen)
	pattern_rect(ui)
	var places := []
	for index in 10:
		places.append(add_place(ui, "Button", Vector2(60 * index, 40), Vector2(56, 56)))
	await settle()
	check(awake(places) == 0, "ten empty places are asleep")
	var effect: Variant = add_effect(places[3], "HitMarkCritical", 3)
	await settle()
	check(awake(places) == 1 and places[3]._test_state().awake, "only the place that plays is awake: %d" % awake(places))
	var viewport: SubViewport = places[3].get_child(0, true)
	check(viewport.render_target_update_mode == SubViewport.UPDATE_ALWAYS and viewport.size == Vector2i(64, 64), "its picture is drawn: %s" % viewport.size)
	places[3].visible = false
	await settle()
	check(awake(places) == 0, "a hidden place sleeps")
	places[3].visible = true
	places[3].position.x = 5000.0
	await settle()
	check(awake(places) == 0, "a place off the screen sleeps")
	places[3].position.x = 180.0
	await settle()
	check(awake(places) == 1, "it wakes when it is back")
	effect.stop()
	await settle()
	check(awake(places) == 0 and viewport.render_target_update_mode == SubViewport.UPDATE_DISABLED and places[3]._test_state().copy == Rect2i(),
		"after the effect no picture is drawn and nothing is copied")
	effect.play()
	await settle()
	check(awake(places) == 1, "played again, it is awake")
	screen.free()
	await process_frame
	check(not is_instance_valid(effect), "the effect goes with its place")


func awake(places: Array) -> int:
	return places.filter(func(place: Variant) -> bool: return place._test_state().awake).size()


# ---- 5. names, sizes, effects of the game ----------------------------------------------------------------------------------

# Each refusal is one error in the log, on purpose.
func refusals() -> void:
	var parent := Control.new()
	root.add_child(parent)
	check(add_place(null, "Hud") == null, "no place without a parent")
	check(add_place(Node.new(), "Hud") == null, "no place in a plain Node")
	for view in ["", "Game", "two words"]:
		check(add_place(parent, view) == null, "no place for the tag '%s'" % view)
	check(add_place(parent, "Hud", Vector2.ZERO, Vector2.ZERO, 0.0) == null, "no place with 0 pixels per metre")
	var place: Variant = add_place(parent, "Hud") # the tags of this test: Hud, Button, Minimap, Battle
	for view in ["Button", "Minimap", "Battle"]:
		var other: Variant = add_place(parent, view)
		check(other != null, "a place for " + view)
	check(add_place(parent, "Fifth") == null, "a fifth tag is refused")
	check(place.add_effect(null) == null, "no effect without a package")
	place.view = "Battle"
	check(place.view == "Hud", "a place keeps its tag")
	check(place.mouse_filter == Control.MOUSE_FILTER_IGNORE, "a place takes no clicks")
	parent.free()


func sizes() -> void:
	var screen := screen_of(Vector2i(640, 360))
	var panel := Control.new()
	panel.size = Vector2(400, 200)
	screen.add_child(panel)
	var place: Variant = add_place(panel, "Hud")
	check(place.size == Vector2(400, 200), "size (0, 0) fills the parent: %s" % place.size)
	var centre: Vector3 = place.place_to_world(Vector2(200, 100))
	check(place.place_to_world(Vector2(300, 100)).is_equal_approx(centre + Vector3(1, 0, 0)) and place.place_to_world(Vector2(200, 0)).is_equal_approx(centre + Vector3(0, 1, 0)),
		"100 pixels are a metre, Y down on the screen is Y down in the world")
	var effect: Variant = add_effect(place, "place-size")
	check(effect.global_position.is_equal_approx(centre), "an effect starts at the centre")
	check(effect.get_property("PlaceSize") == Vector2(4, 2), "PlaceSize is there from the first step: %s" % effect.get_property("PlaceSize"))
	place.height_in_metres = 3.0
	place.margin = 40.0
	await settle()
	check((effect.get_property("PlaceSize") as Vector2).is_equal_approx(Vector2(6, 3)), "PlaceSize follows the size, without the margin: %s" % effect.get_property("PlaceSize"))
	check(is_equal_approx(place.place_to_world(Vector2(200, 0)).y, centre.y + 1.5), "the height in metres wins")
	exact(place, "with a margin", Transform2D.IDENTITY)
	panel.scale = Vector2(1.5, 1.5)
	panel.position = Vector2(12.25, 7.5)
	await settle()
	exact(place, "at UI scale 1.5", panel.get_global_transform())
	panel.size = Vector2(320, 100)
	await settle()
	check(place.size == Vector2(320, 100) and (effect.get_property("PlaceSize") as Vector2).is_equal_approx(Vector2(9.6, 3)), "the place follows its parent")
	var level := Node2D.new()
	screen.add_child(level)
	var filling: Variant = add_place(level, "Hud")
	add_effect(filling, "render-view-game")
	await settle()
	check(filling.size == Vector2(640, 360), "size (0, 0) in a Node2D fills the screen: %s" % filling.size)
	screen.free()


# Points of the place, seen by its camera, against where the canvas has them: the exact check, without pixels.
func exact(place: Variant, title: String, to_screen: Transform2D) -> void:
	var worst := 0.0
	var state: Dictionary = place._test_state()
	var viewport: SubViewport = place.get_child(0, true)
	var texels := to_screen.get_scale().x
	for point in [Vector2.ZERO, place.size, Vector2(37, 11), place.size / 2.0]:
		var in_picture: Vector2 = viewport.get_camera_3d().unproject_position(place.place_to_world(point))
		var wanted: Vector2 = (point + Vector2.ONE * float(place.margin)) * texels
		worst = maxf(worst, in_picture.distance_to(wanted))
	print("OBS: ", title, " | picture ", state.picture, " | a point is off by at most ", snappedf(worst, 0.0001), " pixels")
	check(worst < 0.05, "%s: a point is off by %f pixels" % [title, worst])


func effects_of_the_game() -> void:
	var screen := screen_of(Vector2i(640, 360))
	var ui := ui_of(screen)
	var black := ColorRect.new()
	black.color = Color.BLACK
	black.size = Vector2(640, 360)
	ui.add_child(black)
	var left: Variant = add_place(ui, "Minimap", Vector2(0, 0), Vector2(300, 300))
	var right: Variant = add_place(ui, "Minimap", Vector2(320, 0), Vector2(300, 300))
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(effect)
	effect.global_position = right.place_to_world(Vector2(150, 150))
	check(effect._play_package(bytes["render-view-minimap"]) == 0, "an effect with the tag plays")
	effect.set_process(false)
	effect._advance(DT)
	await settle()
	check(right._test_state().awake and not left._test_state().awake, "an effect with the tag wakes the place on whose stage it stands, alone")
	var seen := bounds_of_light(shot(screen))
	print("OBS: an effect of the game on the stage of the right place is seen in ", seen)
	check(seen.position.x >= 320 and seen.size.x > 60, "it is seen in the right place only: %s" % seen)
	var other: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(other)
	other.global_position = left.place_to_world(Vector2(150, 150))
	check(other._play_package(bytes["render-view-game"]) == 0, "an effect of the view Game plays")
	other.set_process(false)
	other._advance(DT)
	await settle()
	check(not left._test_state().awake, "an effect of the view Game on a stage is not of the place")
	other.free()
	screen.free()
	await process_frame
	check(is_instance_valid(effect) and effect.is_playing(), "an effect of the game stays when the place goes")
	effect.free()


func bounds_of_light(image: Image) -> Rect2i:
	var found := Rect2i()
	for y in image.get_height():
		for x in image.get_width():
			if image.get_pixel(x, y).get_luminance() > 0.1:
				found = Rect2i(x, y, 1, 1) if found.size == Vector2i.ZERO else found.merge(Rect2i(x, y, 1, 1))
	return found


# ---- 6. follow_canvas ----------------------------------------------------------------------------------------------------

const MARK := Vector2(900, 500)


func follows() -> void:
	var screen := screen_of(Vector2i(640, 360))
	var level := Node2D.new()
	level.position = Vector2(35, -20) # the place's own parent may stand anywhere
	screen.add_child(level)
	var camera := Camera2D.new()
	camera.ignore_rotation = false
	screen.add_child(camera)
	camera.make_current()
	var place: Variant = add_place(level, "Battle")
	place.follow_canvas = true
	var effect: Variant = add_effect(place, "HitMarkCritical", 9)
	effect.global_position = place.place_to_world(Vector2(-3000, 0)) # it keeps the place awake, out of sight
	# A white square of 20 level pixels at the point, drawn by the place.
	var square := MeshInstance3D.new()
	square.mesh = QuadMesh.new()
	square.mesh.size = Vector2(0.2, 0.2)
	square.material_override = StandardMaterial3D.new()
	square.material_override.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	square.layers = camera_of(place).cull_mask
	effect.add_child(square)
	square.global_position = place.place_to_world(MARK)
	var worst := 0.0
	var worst_pixels := 0.0
	for view in [[Vector2(1000, 460), 1.0, 0.0], [Vector2(1180, 560), 1.0, 0.0], [Vector2(980, 480), 2.0, 0.0], [Vector2(1040, 440), 0.75, 0.35], [Vector2(890, 505), 1.37, -1.2]]:
		camera.position = view[0]
		camera.zoom = Vector2.ONE * float(view[1])
		camera.rotation = view[2]
		await process_frame # one frame: the place must not come a frame late
		await RenderingServer.frame_post_draw
		var image := shot(screen)
		var wanted: Vector2 = screen.canvas_transform * MARK
		var by_camera := camera_of(place).unproject_position(place.place_to_world(MARK))
		var by_pixels := centre_of_light(image)
		worst = maxf(worst, by_camera.distance_to(wanted))
		worst_pixels = maxf(worst_pixels, by_pixels.distance_to(wanted))
		print("OBS: Camera2D ", view, " | the point is at ", wanted, " | by the place's camera ", by_camera, " | drawn at ", by_pixels)
	print("OBS: follow_canvas | the point is off by at most ", snappedf(worst, 0.0001), " pixels, as drawn ", snappedf(worst_pixels, 0.01))
	check(worst < 0.05, "a point of the level is off by %f pixels" % worst)
	check(worst_pixels < 0.35, "a square drawn at a point of the level is off by %f pixels" % worst_pixels)
	screen.free()


func centre_of_light(image: Image) -> Vector2:
	var sum := Vector2.ZERO
	var weight := 0.0
	for y in image.get_height():
		for x in image.get_width():
			var light := image.get_pixel(x, y).get_luminance()
			if light > 0.5: # the clear colour is 0.3
				light -= 0.3
				sum += Vector2(x + 0.5, y + 0.5) * light
				weight += light
	return sum / weight if weight > 0.0 else Vector2(-1000, -1000)
