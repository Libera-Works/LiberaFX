extends SceneTree

# #357 The samples FireBreath, LightningStrike, LightningStrikeToon and LightningStrikeInk, drawn by the preview pictures (liberafx_preview_pictures.gd). The breath in the
# air: from the side and from behind the mouth; the game calls Finish at 1.5 s and the effect ends when the last smoke is gone. The strikes on a floor: from
# the front, from above and from the front with the engine's own bloom (glow) and from near; the leader comes from the sky first, the bolt stands on its place, and all is over by itself. The pictures are for a person to look at.

const GREY := 0.35
const SIZE := 512
const FINISH := 1.5
const VIEWS := [
	{"effect": "FireBreath", "view": "side", "camera": [9.5, 0.6, 3.6], "target": [0, 0.5, 3.6], "times": [0.1, 0.3, 0.6, 1, 1.5, 1.7, 1.9, 2.2, 3.5]},
	{"effect": "FireBreath", "view": "behind", "camera": [-1.2, 1.6, -4], "target": [0, 0.3, 4], "times": [0.1, 0.3, 0.6, 1, 1.5, 1.7, 1.9, 2.2, 3.5]},
	{"effect": "LightningStrike", "view": "front", "camera": [0, 4, -13], "target": [0, 4.2, 0], "times": [0.05, 0.1, 0.15, 0.2, 0.3, 0.4, 0.6, 1, 1.6]},
	{"effect": "LightningStrike", "view": "above", "camera": [0, 11, -10], "target": [0, 2, 0], "times": [0.05, 0.1, 0.15, 0.2, 0.3, 0.4, 0.6, 1, 1.6]},
	{"effect": "LightningStrike", "view": "bloom", "camera": [0, 4, -13], "target": [0, 4.2, 0], "times": [0.05, 0.1, 0.15, 0.2, 0.3, 0.4, 0.6, 1, 1.6]},
	{"effect": "LightningStrike", "view": "near", "camera": [0, 2, -5.5], "target": [0, 2, 0], "times": [0.05, 0.1, 0.15, 0.2, 0.3, 0.4, 0.6, 1, 1.6]},
	{"effect": "LightningStrikeToon", "view": "front", "camera": [0, 4, -13], "target": [0, 4.2, 0], "times": [0.02, 0.1, 0.15, 0.2, 0.3, 0.4, 0.6, 1, 1.6]},
	{"effect": "LightningStrikeToon", "view": "above", "camera": [0, 11, -10], "target": [0, 2, 0], "times": [0.02, 0.1, 0.15, 0.2, 0.3, 0.4, 0.6, 1, 1.6]},
	{"effect": "LightningStrikeToon", "view": "bloom", "camera": [0, 4, -13], "target": [0, 4.2, 0], "times": [0.02, 0.1, 0.15, 0.2, 0.3, 0.4, 0.6, 1, 1.6]},
	{"effect": "LightningStrikeToon", "view": "near", "camera": [0, 2, -5.5], "target": [0, 2, 0], "times": [0.02, 0.1, 0.15, 0.2, 0.3, 0.4, 0.6, 1, 1.6]},
	{"effect": "LightningStrikeInk", "view": "front", "camera": [0, 4, -13], "target": [0, 4.2, 0], "times": [0.02, 0.1, 0.15, 0.2, 0.3, 0.4, 0.6, 1, 1.6]},
]


class Preview extends RefCounted:
	var package := PackedByteArray()
	var error := ""
	var player: Node

	func get_package() -> PackedByteArray:
		return package

	func prepare_player(next: Node) -> void:
		player = next


var preview: Preview
var breath := false


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	process_frame.connect(finish_in_time)
	for view: Dictionary in VIEWS:
		breath = view["effect"] == "FireBreath"
		var pictures: Node = load("res://liberafx_preview_pictures.gd").new()
		root.add_child(pictures)
		if not breath:
			pictures.child_entered_tree.connect(add_floor)
		if view["view"] == "bloom":
			pictures.child_entered_tree.connect(add_bloom)
		preview = Preview.new()
		preview.package = FileAccess.get_file_as_bytes("res://" + view["effect"] + ".lfxp")
		var title: String = view["effect"] + " " + view["view"]
		var times: Array = view["times"]
		var answer: Dictionary = JSON.parse_string(await pictures.reply({"type": "preview_pictures", "requestId": title, "times": times,
				"size": SIZE, "seed": 3, "background": [GREY, GREY, GREY], "camera": view["camera"], "target": view["target"]}, preview, 1))
		if not check(answer["error"] == null, title + ": " + str(answer["error"])):
			return
		var images: Array[Image] = []
		for index in times.size():
			var image := Image.new()
			image.load_jpg_from_buffer(Marshalls.base64_to_raw(answer["images"][index]))
			load("res://liberafx_test_capture.gd").save(image, "%s-%s-%02d" % [view["effect"], view["view"], index])
			images.append(image)
		# The last picture shows the place without the effect.
		var parts: Array[float] = []
		for image in images:
			parts.append(changed(image, images[-1], Rect2i(0, 0, SIZE, SIZE)))
		print("OBS: ", title, " times ", times, " part of the picture ", parts, " ended ", answer["ended"])
		if not check(answer["ended"][-1] and not answer["ended"][-3], title + " is over at the last picture and not two before it"):
			return
		if breath:
			if not check(parts[3] > 0.03 and parts[4] > 0.03 and parts[7] < parts[4], title + " burns until Finish and then goes out"):
				return
		else:
			# The painted ones begin with small pieces along the whole bolt, not with a leader that comes down.
			var painted: bool = view["effect"] != "LightningStrike"
			# From near, the leader is still above the picture. The foot stands at the origin. It ends in a point, so it fills only a part of this place.
			var foot := project(view["camera"], view["target"])
			var place := Rect2i(foot - Vector2i(8, 20), Vector2i(16, 20))
			var leader := changed(images[0], images[-1], place)
			var strike := changed(images[1], images[-1], place)
			print("OBS: ", title, " foot ", foot, " leader ", leader, " strike ", strike)
			if not check((parts[0] > (0.0002 if painted else 0.0005) or view["view"] == "near") and leader < (0.15 if painted else 0.05) and strike > 0.2, title + ": the first sign, then the bolt stands on its place"):
				return
		pictures.queue_free()
	print("PASS: breath and lightning samples")
	quit(0)


func finish_in_time() -> void:
	if breath and preview != null and is_instance_valid(preview.player) and preview.player.is_playing() and preview.player.get_effect_time() >= FINISH - 0.001:
		preview.player.finish()
		preview.player = null


func add_floor(view: Node) -> void:
	if not view is SubViewport:
		return
	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(60, 60)
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.albedo_color = Color(0.2, 0.2, 0.21)
	plane.material = material
	ground.mesh = plane
	view.add_child(ground)


# The environment enters the view after the view itself.
func add_bloom(view: Node) -> void:
	if view is SubViewport:
		view.child_entered_tree.connect(func(node: Node) -> void:
			if node is WorldEnvironment:
				node.environment.glow_enabled = true
				node.environment.glow_blend_mode = Environment.GLOW_BLEND_MODE_SCREEN
				node.environment.glow_hdr_threshold = 1.0
				node.environment.glow_intensity = 1.6
				node.environment.glow_strength = 1.2
				for level in 5:
					node.environment.set_glow_level(level, 1.0))


# The pixel of the origin. Both cameras stand in front of it, at X = 0.
func project(camera: Array, target: Array) -> Vector2i:
	var down := atan2(camera[1], -camera[2]) - atan2(camera[1] - target[1], -camera[2])
	return Vector2i(SIZE / 2, roundi(SIZE / 2.0 + SIZE / 2.0 * tan(down) / tan(deg_to_rad(22.5))))


# The part of these pixels that differs, 0..1.
func changed(image: Image, empty: Image, place: Rect2i) -> float:
	var count := 0
	for y in range(place.position.y, place.end.y):
		for x in range(place.position.x, place.end.x):
			var a := image.get_pixel(x, y)
			var b := empty.get_pixel(x, y)
			if maxf(absf(a.r - b.r), maxf(absf(a.g - b.g), absf(a.b - b.b))) > 0.05:
				count += 1
	return count / float(place.get_area())


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
