extends SceneTree

# #354 The hit mark samples, drawn by the preview pictures (liberafx_preview_pictures.gd) on grey: each is brightest in its
# first tenth of a second, its body ends in time, and nothing is left after a second. The pictures are for a person to look at.

## Each with the picture at which its body is over: 0.2 s, but the ring and the cross of a critical hit stay to 0.33 s.
const MARKS := {"HitMarkBasic": 6, "HitMarkFire": 6, "HitMarkCritical": 8}
const TIMES := [0, 0.0333, 0.0667, 0.1, 0.1333, 0.1667, 0.2, 0.2667, 0.3333, 0.4333, 0.5667, 1.2]
const GREY := 0.35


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
	for mark in MARKS:
		for instance_seed in [1, 2]:
			var preview := Preview.new()
			preview.package = FileAccess.get_file_as_bytes("res://" + mark + ".lfxp")
			var answer: Dictionary = JSON.parse_string(await pictures.reply({"type": "preview_pictures", "requestId": mark, "times": TIMES,
					"size": 320, "seed": instance_seed, "background": [GREY, GREY, GREY], "camera": [0, 0, -9], "target": [0, 0, 0]}, preview, 1))
			if not check(answer["error"] == null, mark + ": " + str(answer["error"])):
				return
			var light: Array[float] = []
			for index in TIMES.size():
				var image := Image.new()
				image.load_jpg_from_buffer(Marshalls.base64_to_raw(answer["images"][index]))
				load("res://liberafx_test_capture.gd").save(image, "%s-%d-%02d" % [mark, instance_seed, index])
				light.append(difference(image))
				if mark == "HitMarkBasic" and index == MARKS[mark] and not check(middle(image) < 0.25,
						"Only sparks are left of HitMarkBasic at 0.2 s, no glow in the middle: %.2f" % middle(image)):
					return
			print("OBS: ", mark, " seed ", instance_seed, " ", light)
			if not check(maxf(light[1], light[2]) > 2 * light[MARKS[mark]] and light[1] > 0.02, mark + " is strongest before 0.1 s and its body ends in time"):
				return
			if not check(light[-1] < 0.001, mark + " leaves nothing"):
				return
	print("PASS: hit marks")
	quit(0)


# How much the picture differs from the background, 0..1.
func difference(image: Image) -> float:
	var sum := 0.0
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			var pixel := image.get_pixel(x, y)
			sum += maxf(absf(pixel.r - GREY), maxf(absf(pixel.g - GREY), absf(pixel.b - GREY)) ) if absf(pixel.r - GREY) > 0.03 or absf(pixel.b - GREY) > 0.03 else 0.0
	return snappedf(sum * 4 / image.get_width() / image.get_height(), 0.0001)


# The part of the middle that is not background, 0..1.
func middle(image: Image) -> float:
	var centre := image.get_size() / 2
	var reach := image.get_width() / 8
	var count := 0
	for y in range(-reach, reach):
		for x in range(-reach, reach):
			var pixel := image.get_pixel(centre.x + x, centre.y + y)
			if absf(pixel.r - GREY) > 0.03:
				count += 1
	return count / float(4 * reach * reach)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
