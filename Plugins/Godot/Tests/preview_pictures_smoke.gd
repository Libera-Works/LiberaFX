extends SceneTree

# #354 liberafx_preview_pictures.gd (libera_preview_pictures of the MCP server) with a real package, without the
# connection: the pictures show the effect, the same request gives the same pictures, another seed gives others, an ended
# effect says so, and requests it cannot draw get a reason instead of pictures. The whole way from the MCP tool is
# checked by godot_editor_preview.

const FX := "ReferenceHitImpact"
const GREY := [0.35, 0.35, 0.35]


class Preview extends RefCounted:
	var package := PackedByteArray()
	var error := ""

	func get_package() -> PackedByteArray:
		return package

	func prepare_player(_player: Node) -> void:
		pass


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	var pictures: Node = load("res://liberafx_preview_pictures.gd").new()
	root.add_child(pictures)
	var preview := Preview.new()
	var nothing := await ask(pictures, preview, {})
	if not check(str(nothing["error"]).contains("not received"), "No effect yet: " + str(nothing["error"])):
		return
	preview.package = FileAccess.get_file_as_bytes("res://" + FX + ".lfxp")
	var first := await ask(pictures, preview, {})
	if not check(first["error"] == null and first["images"].size() == 4 and first["programSequence"] == 7, "Four pictures: " + str(first["error"])):
		return
	var shown: Array[Image] = []
	for index in 4:
		var image := Image.new()
		if not check(image.load_jpg_from_buffer(Marshalls.base64_to_raw(first["images"][index])) == OK and image.get_size() == Vector2i(256, 256),
				"Picture %d is a 256 x 256 JPEG" % index):
			return
		load("res://liberafx_test_capture.gd").save(image, "picture%d" % index)
		shown.append(image)
	var drawn := changed(shown[1])
	print("OBS: pixels that differ from the background ", changed(shown[0]), " ", drawn, " ", changed(shown[2]), " ", changed(shown[3]))
	if not check(drawn > 200 and changed(shown[3]) == 0, "The hit is seen at 0.05 s and gone at 1 s"):
		return
	if not check(first["ended"] == [false, false, false, true], "Only the last picture is after the end: " + str(first["ended"])):
		return
	var again := await ask(pictures, preview, {})
	if not check(again["images"] == first["images"], "The same request gives the same pictures"):
		return
	var other := await ask(pictures, preview, {"seed": 2})
	if not check(other["error"] == null and other["images"][1] != first["images"][1], "Another seed gives another picture"):
		return
	var far := await ask(pictures, preview, {"camera": [0, 0, -40]})
	var far_image := Image.new()
	far_image.load_jpg_from_buffer(Marshalls.base64_to_raw(far["images"][1]))
	if not check(changed(far_image) < drawn / 2, "Four times as far away it is smaller"):
		return
	for wrong in [{"times": [0.1, 0.1]}, {"times": [31]}, {"size": 32}, {"camera": [0, 0]}]:
		var refused := await ask(pictures, preview, wrong)
		if not check(str(refused["error"]).begins_with("Invalid") and refused["images"].is_empty(), "Refused: " + str(wrong)):
			return
	preview.error = "Node X has no input."
	var broken := await ask(pictures, preview, {})
	if not check(str(broken["error"]).contains("Node X"), "A compile error is told: " + str(broken["error"])):
		return
	print("PASS: preview pictures of ", FX)
	quit(0)


func ask(pictures: Node, preview: RefCounted, changes: Dictionary) -> Dictionary:
	var request := {"type": "preview_pictures", "requestId": "a", "times": [0, 0.05, 0.1, 1], "size": 256, "seed": 1,
			"background": GREY, "camera": [0, 0, -10], "target": [0, 0, 0]}
	request.merge(changes, true)
	return JSON.parse_string(await pictures.reply(request, preview, 7))


func changed(image: Image) -> int:
	var count := 0
	for y in image.get_height():
		for x in image.get_width():
			var pixel := image.get_pixel(x, y)
			if absf(pixel.r - GREY[0]) + absf(pixel.g - GREY[1]) + absf(pixel.b - GREY[2]) > 0.08:
				count += 1
	return count


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
