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
## #400 (docs/design/fluid-images.md): a sequence of pictures in linear light. One message carries at most this many bytes of
## pixels before compression; with base64 it stays below 1 MiB even when nothing compresses.
const MAX_PART_BYTES := 640 * 1024
const MAX_PACKAGE_BYTES := 16 * 1024 * 1024
const MAX_SEQUENCE_STEP := 4200

var _running := false
var _sequence := ""
var _cancelled := false


## Stops the sequence of pictures of this request, or any when the id is empty.
func cancel(request_id := "") -> void:
	if _running and not _sequence.is_empty() and (request_id.is_empty() or request_id == _sequence):
		_cancelled = true


## Draws the pictures of a package that came with the request: each one before black and before white, from which the editor
## takes light and cover. `send` takes one text and gives false when nobody listens any more; it may await. The last text is the
## result. The preview's own effect and time stay as they are.
func stream(request: Dictionary, preview: RefCounted, send: Callable) -> void:
	var answer := {"type": "preview_pictures_result", "requestId": str(request.get("requestId", "")), "operation": "pictureSequence",
			"pictures": 0, "error": null}
	if _running:
		answer["error"] = "The engine is still drawing the pictures of an earlier request."
		await send.call(JSON.stringify(answer))
		return
	_running = true
	_cancelled = false
	_sequence = answer["requestId"]
	answer["error"] = await _draw_sequence(request, preview, answer, send)
	_running = false
	_sequence = ""
	if not _cancelled:
		await send.call(JSON.stringify(answer))


func _draw_sequence(request: Dictionary, preview: RefCounted, answer: Dictionary, send: Callable) -> Variant:
	const INVALID := "Invalid picture sequence request."
	var size := Vector2i(int(request.get("width", 0)), int(request.get("height", 0)))
	var box: Variant = request.get("view")
	var steps: Variant = request.get("steps")
	var bytes := int(request.get("packageBytes", 0))
	if request.get("format") != "rgb16f" or size.x < 16 or size.x > 2048 or size.y < 16 or size.y > 2048 or not box is Dictionary \
			or not steps is Array or steps.is_empty() or bytes < 1 or bytes > MAX_PACKAGE_BYTES:
		return INVALID
	if not _numbers(box.get("center"), 3) or not _numbers(box.get("forward"), 3) or not _numbers(box.get("up"), 3) \
			or not _numbers([box.get("width"), box.get("height"), box.get("depth")], 3) \
			or float(box["width"]) <= 0 or float(box["height"]) <= 0 or float(box["depth"]) < 0:
		return INVALID
	var frames: Array[int] = []
	for step in steps:
		var frame := int(step) if (step is float or step is int) and is_finite(float(step)) else -1
		if frame < 0 or frame > MAX_SEQUENCE_STEP or (not frames.is_empty() and frame <= frames[-1]):
			return INVALID
		frames.append(frame)
	if DisplayServer.get_name() == "headless":
		return "Godot runs without a renderer (headless)."
	var package := Marshalls.base64_to_raw(str(request.get("package", ""))).decompress(bytes, FileAccess.COMPRESSION_DEFLATE)
	if package.size() != bytes:
		return INVALID

	var view := _add_linear_view(size)
	var environment := _add_box_scene(view, box)
	var instance_seed := int(request.get("seed", 1))
	# The first pass compiles the shaders, so that no picture misses what was not ready yet.
	var warm: Array[int] = [mini(frames[0], 2)]
	var error: Variant = await _play(view, preview, package, instance_seed, warm, {})
	if error == null:
		error = await _play(view, preview, package, instance_seed, frames, answer, func(index: int) -> Variant:
			return await _send_picture(view, environment, index, answer["requestId"], send))
	view.queue_free()
	return error


func _add_linear_view(size: Vector2i) -> SubViewport:
	var view := SubViewport.new()
	view.size = size
	view.own_world_3d = true
	view.world_3d = World3D.new()
	view.use_hdr_2d = true # linear half floats, light above 1 included
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	add_child(view)
	return view


func _add_box_scene(view: SubViewport, box: Dictionary) -> Environment:
	var environment := _add_light(view)
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var center := Vector3(box["center"][0], box["center"][1], -float(box["center"][2]))
	var forward := Vector3(box["forward"][0], box["forward"][1], -float(box["forward"][2])).normalized()
	var up := Vector3(box["up"][0], box["up"][1], -float(box["up"][2]))
	var camera := Camera3D.new()
	view.add_child(camera)
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.keep_aspect = Camera3D.KEEP_HEIGHT
	camera.size = float(box["height"])
	# As far in front of the box as it is deep.
	var away := maxf(float(box["depth"]) * 1.5, 0.1)
	camera.near = away * 0.01
	camera.far = away * 3.0
	camera.look_at_from_position(center - forward * away, center, up)
	camera.make_current()
	return environment


# Null when the picture is on its way, "" when it was cancelled, else what went wrong.
func _send_picture(view: SubViewport, environment: Environment, index: int, id: String, send: Callable) -> Variant:
	var both: Array[PackedByteArray] = []
	for background: Color in [Color.BLACK, Color.WHITE]:
		environment.background_color = background
		RenderingServer.force_draw(false)
		var image := view.get_texture().get_image()
		if image == null or image.is_empty():
			return "Godot gave no picture."
		if image.get_format() != Image.FORMAT_RGBAH and image.get_format() != Image.FORMAT_RGBH:
			return "Godot gave a picture without linear light. Use the Forward+ or the Mobile renderer."
		image.convert(Image.FORMAT_RGBH)
		both.append(image.get_data())
	var stride := view.size.x * 6
	@warning_ignore("integer_division")
	var rows := maxi(1, MAX_PART_BYTES / (stride * 2))
	for row in range(0, view.size.y, rows):
		var count := mini(rows, view.size.y - row)
		var part := {"type": "preview_pictures_part", "requestId": id, "operation": "pictureSequence", "index": index,
				"row": row, "rows": count}
		for shade in 2:
			part["white" if shade == 1 else "black"] = Marshalls.raw_to_base64(
					both[shade].slice(row * stride, (row + count) * stride).compress(FileAccess.COMPRESSION_DEFLATE))
		if not await send.call(JSON.stringify(part)):
			_cancelled = true
		if _cancelled:
			return ""
	return null


## The reply for one request, as JSON text. `preview` is the package receiver (liberafx_package_preview.gd).
func reply(request: Dictionary, preview: RefCounted, program_sequence: int) -> String:
	var answer := {"type": "preview_pictures_result", "requestId": str(request.get("requestId", "")), "operation": "pictures",
			"programSequence": program_sequence, "mime": "image/jpeg", "size": 0, "images": [], "ended": [], "error": null}
	if _running:
		answer["error"] = "The engine is still drawing the pictures of an earlier request."
		return JSON.stringify(answer)
	_running = true
	_cancelled = false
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
	_add_light(view).background_color = Color(background[0], background[1], background[2])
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


# The light of every picture: one sun and an even ambient colour, whatever the background.
func _add_light(view: SubViewport) -> Environment:
	var world := WorldEnvironment.new()
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	world.environment.ambient_light_color = Color.WHITE
	world.environment.ambient_light_energy = 0.3
	view.add_child(world)
	view.add_child(ClassDB.instantiate(&"LiberaPostProcessController"))
	var sun := DirectionalLight3D.new()
	view.add_child(sun)
	sun.rotation_degrees = Vector3(-50, -30, 0)
	return world.environment


# `take` gets the number of each picture instead of a JPEG in `answer`.
func _play(view: SubViewport, preview: RefCounted, package: PackedByteArray, instance_seed: int, frames: Array[int],
		answer: Dictionary, take := Callable()) -> Variant:
	var player: Node = ClassDB.instantiate(&"LiberaFxEffect")
	view.add_child(player)
	player.set_process_internal(false)
	preview.call("prepare_player", player)
	var resources := ResourceAdapter.resolve_package_resources(package)
	if not resources.is_empty():
		ResourceAdapter.bind_resources(player, resources)
	player.set("seed", instance_seed)
	var error: Variant = null
	var result := int(player.call("_play_package", package))
	player.set_process_internal(false)
	if result == 0:
		result = int(player.call("_advance", 0.0))
	var frame := 0
	var bytes := 0
	for wanted in frames:
		while result == 0 and frame < wanted and player.call("is_playing") and not _cancelled:
			result = int(player.call("_advance_for_picture", STEP))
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
		if take.is_valid():
			error = await take.call(answer["pictures"])
			if error != null:
				break
			answer["pictures"] += 1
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
