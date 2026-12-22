@tool
extends Node
## #354 Pictures of the previewed effect at given times, for libera_preview_pictures (docs/design/preview-pictures.md).
## A player of its own in a world of its own: the preview in the viewport, its time and the open scene stay as they are.
## One request at a time; the node lives under the live preview node.

const ResourceAdapter := preload("liberafx_resource_adapter.gd")
const STEP := 1.0 / 60.0
const MAX_FRAME := 1800
const STEPS_PER_DRAW := 4
## The reply is one text message of at most 1 MiB; base64 takes 4 bytes for 3.
const MAX_IMAGE_BYTES := 720 * 1024
const JPEG_QUALITY := 0.95

var _running := false


## The reply for one request, as JSON text. `preview` is the package receiver (liberafx_package_preview.gd).
func reply(request: Dictionary, preview: RefCounted, program_sequence: int) -> String:
	var answer := {"type": "preview_pictures_result", "requestId": str(request.get("requestId", "")), "operation": "pictures",
			"programSequence": program_sequence, "mime": "image/jpeg", "size": 0, "images": [], "ended": [], "error": null}
	if _running:
		answer["error"] = "The engine is still drawing the pictures of an earlier request."
		return JSON.stringify(answer)
	_running = true
	answer["error"] = await _draw(request, preview, answer)
	_running = false
	if answer["error"] != null:
		answer["images"] = []
		answer["ended"] = []
	return JSON.stringify(answer)


static func _numbers(value: Variant, count: int) -> bool:
	if not value is Array or value.size() != count:
		return false
	for lane in value:
		if not (lane is float or lane is int) or not is_finite(float(lane)):
			return false
	return true


# Null when the pictures are in `answer`, else what went wrong.
func _draw(request: Dictionary, preview: RefCounted, answer: Dictionary) -> Variant:
	var times: Variant = request.get("times")
	var size := int(request.get("size", 0))
	if not times is Array or times.is_empty() or times.size() > 16 or size < 64 or size > 512 \
			or not _numbers(request.get("background"), 3) or not _numbers(request.get("camera"), 3) \
			or not _numbers(request.get("target"), 3):
		return "Invalid preview picture request."
	var frames: Array[int] = []
	for time in times:
		var frame := roundi(float(time) / STEP) if (time is float or time is int) and is_finite(float(time)) else -1
		if frame < 0 or frame > MAX_FRAME or (not frames.is_empty() and frame <= frames[-1]):
			return "Invalid preview picture times."
		frames.append(frame)
	if DisplayServer.get_name() == "headless":
		return "Godot runs without a renderer (headless)."
	var package: PackedByteArray = preview.call("get_package")
	if package.is_empty():
		return "Godot has not received an effect yet."
	if not str(preview.get("error")).is_empty():
		return "The effect does not compile: " + str(preview.get("error"))

	var view := SubViewport.new()
	view.size = Vector2i(size, size)
	view.own_world_3d = true
	view.world_3d = World3D.new()
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	add_child(view)
	_add_scene(view, request)
	var error: Variant = null
	# The first pass compiles the shaders, so that no picture misses what was not ready yet.
	for keep in [false, true]:
		error = await _play(view, preview, package, int(request.get("seed", 1)), frames, answer if keep else {})
		if error != null:
			break
	view.queue_free()
	answer["size"] = size
	return error


func _add_scene(view: SubViewport, request: Dictionary) -> void:
	var background: Array = request["background"]
	var world := WorldEnvironment.new()
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.background_color = Color(background[0], background[1], background[2])
	world.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	world.environment.ambient_light_color = Color.WHITE
	world.environment.ambient_light_energy = 0.3
	view.add_child(world)
	var sun := DirectionalLight3D.new()
	view.add_child(sun)
	sun.rotation_degrees = Vector3(-50, -30, 0)
	# Effect space (X right, Y up, Z forward) is Godot's with Z turned round.
	var from := Vector3(request["camera"][0], request["camera"][1], -float(request["camera"][2]))
	var to := Vector3(request["target"][0], request["target"][1], -float(request["target"][2]))
	var up := Vector3.FORWARD if absf((to - from).normalized().y) > 0.999 else Vector3.UP
	var camera := Camera3D.new()
	view.add_child(camera)
	camera.fov = 45.0
	camera.far = 10000.0
	camera.look_at_from_position(from, to, up)
	camera.make_current()


func _play(view: SubViewport, preview: RefCounted, package: PackedByteArray, instance_seed: int, frames: Array[int],
		answer: Dictionary) -> Variant:
	var player: Node = ClassDB.instantiate(&"LiberaEffectPlayer")
	view.add_child(player)
	player.set_process(false)
	preview.call("prepare_player", player)
	var resources := ResourceAdapter.resolve_package_resources(package)
	if not resources.is_empty():
		ResourceAdapter.bind_resources(player, resources)
	player.set("seed", instance_seed)
	var error: Variant = null
	var result := int(player.call("play_package", package, -1.0))
	player.set_process(false)
	if result == 0:
		result = int(player.call("advance", 0.0))
	var frame := 0
	var bytes := 0
	for wanted in frames:
		while result == 0 and frame < wanted and player.call("is_playing"):
			result = int(player.call("advance", STEP))
			frame += 1
			if frame % STEPS_PER_DRAW == 0:
				await get_tree().process_frame
		if result != 0:
			error = "Godot could not play the effect (result %d at %.3f s): %s" % [result, frame * STEP, str(player.call("get_gpu_error"))]
			break
		await get_tree().process_frame
		RenderingServer.force_draw(false)
		if answer.is_empty():
			continue
		var image := view.get_texture().get_image()
		if image == null or image.is_empty():
			error = "Godot gave no picture."
			break
		image.convert(Image.FORMAT_RGB8)
		var jpeg := image.save_jpg_to_buffer(JPEG_QUALITY)
		bytes += jpeg.size()
		if bytes > MAX_IMAGE_BYTES:
			error = "The pictures do not fit into one message. Ask for smaller or fewer pictures."
			break
		answer["images"].append(Marshalls.raw_to_base64(jpeg))
		answer["ended"].append(not player.call("is_playing"))
	if player.call("is_playing"):
		player.call("stop")
	player.queue_free()
	return error
