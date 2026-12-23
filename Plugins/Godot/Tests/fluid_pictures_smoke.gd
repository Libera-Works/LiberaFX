extends SceneTree

# #400 liberafx_preview_pictures.gd, a sequence of pictures of one fluid without the connection: linear light with its cover
# from two backgrounds, a surface whose light above 1 and cover are known, all rows in order, the same request twice, and a cancel. The way from the
# editor to the files is checked by godot_editor_preview.

const SIZE := 128


class Preview extends RefCounted:
	func prepare_player(_player: Node) -> void:
		pass


class Reader extends RefCounted:
	var pictures: Array = [] # each one: [black, white] as Image
	var rows := [PackedByteArray(), PackedByteArray()]
	var result := {}
	var wrong := ""
	var stop_after := -1
	var pictures_node: Node

	func take(text: String) -> bool:
		if text.length() > 1024 * 1024:
			wrong = "A message is larger than 1 MiB."
		var message: Dictionary = JSON.parse_string(text)
		if message["type"] == "preview_pictures_result":
			result = message
			return true
		if int(message["index"]) != pictures.size() or int(message["row"]) * SIZE * 6 != rows[0].size():
			wrong = "A part is out of order."
		var bytes := int(message["rows"]) * SIZE * 6
		rows[0].append_array(Marshalls.base64_to_raw(message["black"]).decompress(bytes, FileAccess.COMPRESSION_DEFLATE))
		rows[1].append_array(Marshalls.base64_to_raw(message["white"]).decompress(bytes, FileAccess.COMPRESSION_DEFLATE))
		if rows[0].size() == SIZE * SIZE * 6:
			pictures.append(rows.map(func(data: PackedByteArray) -> Image: return Image.create_from_data(SIZE, SIZE, false, Image.FORMAT_RGBH, data)))
			rows = [PackedByteArray(), PackedByteArray()]
			if pictures.size() == stop_after:
				pictures_node.cancel("a")
		return true


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	var pictures: Node = load("res://liberafx_preview_pictures.gd").new()
	root.add_child(pictures)
	if not check(await known_surface(pictures), "A surface of light 4 with half cover gives light 2 and cover 0.5"):
		return
	for fx: String in ["Fluid3DSmoke", "Fluid3DFire", "Fluid3DWater"]:
		var reader := await ask(pictures, fx, {})
		if not check(reader.result.get("error") == null and reader.wrong.is_empty() and reader.pictures.size() == 3 and int(reader.result["pictures"]) == 3,
				"%s: three pictures: %s %s" % [fx, reader.result, reader.wrong]):
			return
		var most := 0.0
		var covered := 0
		var clear := 0
		for y in SIZE:
			for x in SIZE:
				var dark: Color = reader.pictures[2][0].get_pixel(x, y)
				var bright: Color = reader.pictures[2][1].get_pixel(x, y)
				var cover := 1.0 - (bright.r - dark.r + bright.g - dark.g + bright.b - dark.b) / 3.0
				if not check(is_finite(cover) and cover > -0.02 and cover < 1.02, "%s: cover %f at %d, %d" % [fx, cover, x, y]):
					return
				most = maxf(most, maxf(dark.r, maxf(dark.g, dark.b)))
				if cover > 0.02 or dark.r > 0.02:
					covered += 1
				elif cover < 0.002 and dark.r < 0.002:
					clear += 1
		print("OBS: %s after 1 s: %d pixels covered, %d clear, brightest light %.3f" % [fx, covered, clear, most])
		for index in 3:
			load("res://liberafx_test_capture.gd").save(reader.pictures[index][0], "%s_%d" % [fx, index])
		if not check(covered > 200, fx + " is in the picture"):
			return
		if not check(fx == "Fluid3DWater" or clear > 200, fx + " does not fill the picture; the rest is quite empty"):
			return
	var first := await ask(pictures, "Fluid3DSmoke", {})
	var again := await ask(pictures, "Fluid3DSmoke", {})
	if not check(first.pictures[2][0].get_data() == again.pictures[2][0].get_data(), "The same request gives the same pictures"):
		return
	var stopped := await ask(pictures, "Fluid3DSmoke", {}, 1)
	if not check(stopped.pictures.size() == 1 and stopped.result.is_empty(), "A cancel stops after the first picture, without a result"):
		return
	for wrong in [{"steps": [5, 5]}, {"width": 8}, {"format": "png"}, {"view": {}}, {"packageBytes": 5}]:
		var refused := await ask(pictures, "Fluid3DSmoke", wrong)
		if not check(str(refused.result.get("error")).begins_with("Invalid") and refused.pictures.is_empty(), "Refused: " + str(wrong)):
			return
	print("PASS: fluid pictures")
	quit(0)


# The numbers are known here: the light is linear, not cut at 1, and no curve lies over it. It covers the left half only.
func known_surface(pictures: Node) -> bool:
	var view: SubViewport = pictures._add_linear_view(Vector2i(SIZE, SIZE))
	var environment: Environment = pictures._add_box_scene(view, {"center": [0, 0, 0], "forward": [0, 0, 1], "up": [0, 1, 0],
			"width": 2, "height": 2, "depth": 1})
	var surface := MeshInstance3D.new()
	var quad := QuadMesh.new()
	quad.size = Vector2(1, 2)
	surface.mesh = quad
	surface.position.x = -0.5
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = "shader_type spatial; render_mode unshaded, blend_mix, cull_disabled; void fragment() { ALBEDO = vec3(4.0); ALPHA = 0.5; }"
	surface.material_override = material
	view.add_child(surface)
	await process_frame
	var reader := Reader.new()
	var error: Variant = await pictures._send_picture(view, environment, 0, "a", reader.take)
	view.queue_free()
	if error != null or reader.pictures.size() != 1:
		push_error(str(error))
		return false
	var dark: Color = reader.pictures[0][0].get_pixel(SIZE / 4, SIZE / 2)
	var bright: Color = reader.pictures[0][1].get_pixel(SIZE / 4, SIZE / 2)
	var beside_dark: Color = reader.pictures[0][0].get_pixel(SIZE * 3 / 4, SIZE / 2)
	var beside_bright: Color = reader.pictures[0][1].get_pixel(SIZE * 3 / 4, SIZE / 2)
	print("OBS: surface ", dark, " before black, ", bright, " before white; beside it ", beside_dark, ", ", beside_bright)
	return absf(dark.r - 2.0) < 0.01 and absf(bright.g - 2.5) < 0.01 and beside_dark.b < 0.001 and absf(beside_bright.b - 1.0) < 0.001


func ask(pictures: Node, fx: String, changes: Dictionary, stop_after := -1) -> Reader:
	var package := FileAccess.get_file_as_bytes("res://" + fx + ".lfxp")
	var request := {"type": "preview_pictures", "requestId": "a", "format": "rgb16f", "steps": [0, 30, 60], "width": SIZE, "height": SIZE, "seed": 1,
			"package": Marshalls.raw_to_base64(package.compress(FileAccess.COMPRESSION_DEFLATE)), "packageBytes": package.size(),
			"view": {"center": [0.5, 0.5, 0.5], "forward": [0, 0, 1], "up": [0, 1, 0], "width": 1, "height": 1, "depth": 1}}
	request.merge(changes, true)
	var reader := Reader.new()
	reader.stop_after = stop_after
	reader.pictures_node = pictures
	await pictures.stream(request, Preview.new(), reader.take)
	return reader


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
