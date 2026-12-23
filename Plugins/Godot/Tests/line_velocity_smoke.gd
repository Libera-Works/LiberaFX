extends SceneTree

# #350 Line Velocity Field, read by GPU particles: a line that passes at 6 m/s carries a heap of dust further than one that passes at 3 m/s
# (Tests/WorldFieldTests.LineVelocity.cs, LineCarry), and the sample GpuRibbonDust. The pictures are for a person to look at.

const SIZE := 512
const DISTANCE := 6.0
const HEIGHT := 1.8
const SLOW := 1.2
const FAST := 2.4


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
	var carried := await pictures("line-carry", [0.05, 0.8, 1.4, 3.0], [0, HEIGHT, -DISTANCE], [0, HEIGHT, 0])
	if carried.is_empty():
		return
	var still := [reach(carried[0], SLOW), reach(carried[0], FAST)]
	var moved := [reach(carried[3], SLOW), reach(carried[3], FAST)]
	print("OBS: reach of the dust in metres, slow line ", still[0], " -> ", moved[0], ", fast line ", still[1], " -> ", moved[1])
	if not check(still[0] < 0.3 and still[1] < 0.3, "The dust lies still before the lines pass"):
		return
	if not check(moved[0] > 0.6 and moved[0] < 1.4, "The slow line carries the dust along"):
		return
	if not check(moved[1] > moved[0] + 0.5 and moved[1] < 2.3, "The fast line carries the dust further"):
		return
	var dust := await pictures("GpuRibbonDust", [1.0, 3.0, 5.0], [0, 1, -34], [0, 0, 0])
	if dust.is_empty():
		return
	print("PASS: Line Velocity Field")
	quit(0)


func pictures(effect: String, times: Array, camera: Array, target: Array) -> Array[Image]:
	var maker: Node = load("res://liberafx_preview_pictures.gd").new()
	root.add_child(maker)
	var preview := Preview.new()
	preview.package = FileAccess.get_file_as_bytes("res://" + effect + ".lfxp")
	var answer: Dictionary = JSON.parse_string(await maker.reply({"type": "preview_pictures", "requestId": effect, "times": times,
			"size": SIZE, "seed": 1, "background": [0, 0, 0], "camera": camera, "target": target}, preview, 1))
	maker.queue_free()
	var images: Array[Image] = []
	if not check(answer["error"] == null, effect + ": " + str(answer["error"])):
		return images
	for index in times.size():
		var image := Image.new()
		image.load_jpg_from_buffer(Marshalls.base64_to_raw(answer["images"][index]))
		load("res://liberafx_test_capture.gd").save(image, "%s-%02d" % [effect, index])
		images.append(image)
	return images


# How far from the middle the outermost dust of this row is, in metres, to either side.
func reach(image: Image, up: float) -> float:
	var per_metre := SIZE / (2 * DISTANCE * tan(deg_to_rad(22.5)))
	var row := roundi(SIZE / 2.0 - (up - HEIGHT) * per_metre)
	var half := roundi(0.3 * per_metre)
	var furthest := 0.0
	for x in SIZE:
		for y in range(row - half, row + half):
			if image.get_pixel(x, y).get_luminance() > 0.3:
				furthest = maxf(furthest, absf(x + 0.5 - SIZE / 2.0) / per_metre)
	return furthest


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
