extends SceneTree

# #357 The samples DarkFlame and ToonFlame, drawn by the preview pictures (liberafx_preview_pictures.gd) over their loop of 3 seconds: in the
# air, on a floor and from behind (there the small flames in front of the soft flame are the other ones). The heart of the flame is filled at every time, beside its tip is nothing, and no dashes of the foot stand above it. The pictures are for a person to look at.

const FLAMES := ["DarkFlame", "ToonFlame"]
const TIMES := [0.1, 0.5, 1, 1.5, 2, 2.5, 3.1]
const GREY := 0.35
const SIZE := 512
const HEIGHT := 1.1
const DISTANCE := 5.0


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
	for place in ["air", "floor", "behind"]:
		var pictures: Node = load("res://liberafx_preview_pictures.gd").new()
		root.add_child(pictures)
		if place == "floor":
			pictures.child_entered_tree.connect(add_floor)
		for flame in FLAMES:
			var preview := Preview.new()
			preview.package = FileAccess.get_file_as_bytes("res://" + flame + ".lfxp")
			var answer: Dictionary = JSON.parse_string(await pictures.reply({"type": "preview_pictures", "requestId": flame, "times": TIMES,
					"size": SIZE, "seed": 1, "background": [GREY, GREY, GREY], "camera": [0, HEIGHT, DISTANCE if place == "behind" else -DISTANCE], "target": [0, HEIGHT, 0]}, preview, 1))
			if not check(answer["error"] == null, flame + ": " + str(answer["error"])):
				return
			for index in TIMES.size():
				var image := Image.new()
				image.load_jpg_from_buffer(Marshalls.base64_to_raw(answer["images"][index]))
				load("res://liberafx_test_capture.gd").save(image, "%s-%s-%02d" % [flame, place, index])
				var heart := drawn(image, 0, 0.6)
				var beside := drawn(image, 1.7, 1.9)
				print("OBS: ", flame, " ", place, " ", TIMES[index], " s, heart ", heart, ", beside ", beside)
				if not check(heart > 0.98, "%s is filled in its heart at %s s" % [flame, TIMES[index]]):
					return
				if not check(beside < 0.05, "%s draws nothing beside its tip at %s s" % [flame, TIMES[index]]):
					return
				var dashes := line_at_top(image)
				if not check(dashes < 6, "%s has no dashes at the top edge of its sprite at %s s: %d pixels" % [flame, TIMES[index], dashes]):
					return
		pictures.queue_free()
	print("PASS: flame samples")
	quit(0)


func add_floor(view: Node) -> void:
	if not view is SubViewport:
		return
	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(20, 20)
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.albedo_color = Color(0.2, 0.2, 0.21)
	plane.material = material
	ground.mesh = plane
	view.add_child(ground)


# The part of a square of 0.3 m around this place that is not background, 0..1.
func drawn(image: Image, across: float, up: float) -> float:
	var per_metre := SIZE / (2 * DISTANCE * tan(deg_to_rad(22.5)))
	var middle := Vector2i(roundi(SIZE / 2.0 + across * per_metre), roundi(SIZE / 2.0 - (up - HEIGHT) * per_metre))
	var reach := roundi(0.15 * per_metre)
	var count := 0
	for y in range(-reach, reach):
		for x in range(-reach, reach):
			var pixel := image.get_pixel(middle.x + x, middle.y + y)
			if maxf(absf(pixel.r - GREY), maxf(absf(pixel.g - GREY), absf(pixel.b - GREY))) > 0.03:
				count += 1
	return count / float(4 * reach * reach)


# Pixels of a thin line where the sprite of the large flame ends, 2.4 m up: a repeating picture shows its bottom row there.
func line_at_top(image: Image) -> int:
	var edge := roundi(SIZE / 2.0 - (2.4 - HEIGHT) * SIZE / (2 * DISTANCE * tan(deg_to_rad(22.5))))
	var longest := 0
	for y in range(edge - 2, edge + 3):
		var count := 0
		for x in range(SIZE / 4, SIZE * 3 / 4):
			var pixel := image.get_pixel(x, y)
			var apart := 1.0
			for other in [image.get_pixel(x, y - 4), image.get_pixel(x, y + 4)]:
				apart = minf(apart, maxf(absf(pixel.r - other.r), maxf(absf(pixel.g - other.g), absf(pixel.b - other.b))))
			if apart > 0.06:
				count += 1
		longest = maxi(longest, count)
	return longest


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
