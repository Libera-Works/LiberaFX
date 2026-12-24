extends SceneTree

# #350 Line Velocity Field, read by GPU particles: a line that passes at 6 m/s carries a heap of dust further than one that passes at 3 m/s
# (Tests/WorldFieldTests.LineVelocity.cs, LineCarry), and the samples GpuRibbonDust and GpuRibbonSleeve. The pictures are for a person to look at.

const SIZE := 512
const DISTANCE := 9.0
const HEIGHT := 1.8
const SLOW := 1.2
const FAST := 2.4
# Where the middle of the dust is after 3 s when the CPU moves it by the same rule (LineCarryOnCpu in the same file).
const SLOW_END := 1.69
const FAST_END := 2.89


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
	for line in [[SLOW, SLOW_END, "slow"], [FAST, FAST_END, "fast"]]:
		var start := middle(carried[0], line[0])
		var end := middle(carried[3], line[0])
		print("OBS: middle of the dust in metres, ", line[2], " line ", start, " -> ", end, ", the CPU says ", line[1])
		if not check(absf(start) < 0.1, "The dust of the %s line lies still before the line passes: %.2f m" % [line[2], start]):
			return
		if not check(absf(end - line[1]) < 0.15, "The %s line carries its dust %.2f m, the CPU says %.2f m" % [line[2], end, line[1]]):
			return
	for sample in ["GpuRibbonDust", "GpuRibbonSleeve"]:
		if (await pictures(sample, [1.0, 3.0, 5.0], [0, 1, -34], [0, 0, 0])).is_empty():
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


# The place along x that half of this row's bright pixels lie before, in metres; far away when nothing is drawn.
func middle(image: Image, up: float) -> float:
	var per_metre := SIZE / (2 * DISTANCE * tan(deg_to_rad(22.5)))
	var row := roundi(SIZE / 2.0 - (up - HEIGHT) * per_metre)
	var half := roundi(0.3 * per_metre)
	var places := PackedInt32Array()
	for x in SIZE:
		for y in range(row - half, row + half):
			if image.get_pixel(x, y).get_luminance() > 0.3:
				places.append(x)
	return INF if places.is_empty() else (places[places.size() / 2] + 0.5 - SIZE / 2.0) / per_metre


func check(condition: bool, label: String) -> bool:
	if not condition:
		print("FAIL: ", label)
		push_error(label)
		quit(1)
	return condition
