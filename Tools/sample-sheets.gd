extends SceneTree
## Plays bundled samples and saves pictures of them, or lays such pictures out on sheets. Started by
## Tools/Write-SampleSheets.py, which writes the plan (JSON) this script gets as its only argument. #368

const STEP := 1.0 / 60.0
## Where the first pass looks at the effect: often at the start (hits live half a second), then more seldom.
const LOOKS := [0.05, 0.1, 0.2, 0.35, 0.5, 0.65, 0.8, 1.0, 1.2, 1.5, 1.8, 2.1, 2.5, 3.0, 3.5, 4.0, 4.7, 5.4, 6.0]
## The pictures, as parts of the time in which the effect draws something.
const MOMENTS := [0.1, 0.32, 0.56, 0.82]
const FILL := 0.8
const FIELD_OF_VIEW := 40.0
const FIRST_DISTANCE := 40.0
const MAX_PASSES := 7
## Drawn so many times larger and then made smaller, for smooth thin lines.
const SMOOTH := 2
const SMALL := Vector2i(240, 180)
## So much a pixel has to change (sum of red, green and blue, 0 to 765) before it counts as drawn by the effect.
const CHANGE := 12
## What this script calls of the plugin's effect node. A name that is gone is an error, not an empty picture.
const EFFECT := "LiberaFxEffect"
const CALLS := ["_play_package", "_advance", "is_playing", "stop", "send_signal", "get_gpu_error", "set_mesh_binding",
		"set_material_binding", "set_point_set_splines", "set_point_set_points"]
const UNLIT := "shader_type spatial;
render_mode unshaded;
uniform vec4 Color : source_color = vec4(1.0);
void fragment() { ALBEDO = Color.rgb; }"
const SLOT := '[{"name":"Distortion","channels":[{"label":"U","range":"signed"},{"label":"V","range":"signed"},{"label":"","range":"unit"},{"label":"","range":"unit"}],"blend":"Add","clear":[0,0,0,0],"clearMode":"%s","depthTest":true}]'

var view: SubViewport
var camera: Camera3D
var player: Node
var sources: Array = []
var error := ""


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	var plan: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(OS.get_cmdline_user_args()[0]))
	if plan.has("sheets"):
		for sheet: Dictionary in plan["sheets"]:
			await write_sheet(sheet, plan)
	else:
		if not GDExtensionManager.is_extension_loaded("res://liberafx.gdextension"):
			GDExtensionManager.load_extension("res://liberafx.gdextension")
		for sample: Dictionary in plan["samples"]:
			print("SAMPLE ", sample["name"])
			var result := await play_sample(sample, plan)
			var file := FileAccess.open(sample["result"], FileAccess.WRITE)
			file.store_string(JSON.stringify(result, "  "))
			file.close()
	quit(0)


# --- One sample -------------------------------------------------------------------------------------------------------
func play_sample(sample: Dictionary, plan: Dictionary) -> Dictionary:
	var length: float = plan["length"]
	error = ""
	ClassDB.class_call_static("LiberaRenderTargets", "set_slot_definitions",
			ClassDB.class_call_static("LiberaRenderTargets", "convert_slot_definitions", SLOT % sample.get("clearMode", "EveryFrame")))
	make_scene(sample, Vector2i(int(plan["width"]), int(plan["height"])))
	var package := FileAccess.get_file_as_bytes(sample["package"])
	var found := {}
	if sample.has("view"):   # the camera and the times of an earlier run, to compare with it
		found = sample["view"]
		found["target"] = Vector3(found["target"][0], found["target"][1], found["target"][2])
		place_camera(sample, found["target"], found["distance"])
		await empty_picture()
		await play(sample, package, [found["times"][-1]], true)   # compiles the shaders
	else:
		found = await find_view(sample, package, length)
	var target: Vector3 = found["target"]
	var result := {"name": sample["name"], "seconds": found["seconds"], "distance": found["distance"], "target": [target.x, target.y, target.z],
			"times": found["times"], "error": error, "empty": []}
	if error == "":
		place_camera(sample, target, found["distance"])
		await empty_picture()
		var nothing := final_picture().get_data()
		var pictures := await play(sample, package, found["times"], false)
		for index in pictures.size():
			if pictures[index].get_data() == nothing:
				result["empty"].append(index)
			pictures[index].save_png("%s_%d.png" % [sample["picture"], index])
		result["error"] = error
	view.queue_free()
	await process_frame
	return result


# The camera goes as near as it can with everything the effect draws in the picture: look, move, look again.
func find_view(sample: Dictionary, package: PackedByteArray, length: float) -> Dictionary:
	var target := Vector3.ZERO
	var distance: float = sample.get("from", FIRST_DISTANCE)
	var last := 0.0
	var looks := LOOKS.filter(func(time: float) -> bool: return time <= length)
	for turn in MAX_PASSES:
		place_camera(sample, target, distance)
		var empty := await empty_picture()
		var pictures := await play(sample, package, looks, true)
		if error != "":
			break
		var seen := changed_part(empty, pictures, looks)
		last = maxf(last, seen["last"])
		if sample.has("eye"):
			break
		var box: Rect2 = seen["box"]
		print("  %.2f m, seen %s until %.2f s" % [distance, box, seen["last"]])
		if box.size.x <= 0.0:
			if turn == 0:   # too small to be seen from far, or nothing is drawn
				distance = 6.0
				continue
			break
		var height := 2.0 * distance * tan(deg_to_rad(FIELD_OF_VIEW / 2.0))
		var middle := box.get_center() - Vector2(0.5, 0.5)
		var part := maxf(box.size.x, box.size.y)
		if part > 0.7 and Rect2(0.03, 0.03, 0.94, 0.94).encloses(box):
			break
		if part > 0.97:
			distance *= 2.5
			continue
		var basis := camera.global_transform.basis
		target += basis.x * middle.x * height * SMALL.x / SMALL.y - basis.y * middle.y * height
		distance = clampf(distance * part / FILL, 0.3, 5000.0)
	if sample.has("times"):
		return {"target": target, "distance": distance, "seconds": last, "times": sample["times"]}
	var times: Array = MOMENTS.map(func(part: float) -> float: return maxf(roundf((last if last > 0.0 else length) * part / STEP) * STEP, STEP))
	return {"target": target, "distance": distance, "seconds": last, "times": times}


func make_scene(sample: Dictionary, size: Vector2i) -> void:
	view = SubViewport.new()
	view.size = size * SMOOTH
	view.own_world_3d = true
	view.world_3d = World3D.new()
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(view)
	var world := WorldEnvironment.new()
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.background_color = Color(0.16, 0.18, 0.22)
	world.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	world.environment.ambient_light_color = Color.WHITE
	world.environment.ambient_light_energy = 0.35
	view.add_child(world)
	var sun := DirectionalLight3D.new()
	view.add_child(sun)
	sun.rotation_degrees = Vector3(-50, -30, 0)
	camera = Camera3D.new()
	view.add_child(camera)
	if ClassDB.class_exists("LiberaPostProcessController"): # without one no effect changes the screen (#526)
		view.add_child(ClassDB.instantiate("LiberaPostProcessController"))
	camera.fov = FIELD_OF_VIEW
	camera.far = 10000.0
	camera.near = 0.02
	camera.make_current()
	if sample.get("ground", false):   # squares of one metre
		add_mesh(checker_plane(Vector2(60, 60)), Transform3D(Basis(), Vector3(0, -0.002, 0)))
	if sample.get("wall", false):     # something to bend, 3 m behind the effect
		add_mesh(checker_plane(Vector2(24, 24), Color(0.55, 0.56, 0.58), Color(0.14, 0.15, 0.17)), Transform3D(Basis(Vector3.RIGHT, PI / 2.0), Vector3(0, 0, -3)))
	for box: Array in sample.get("boxes", []):   # centre and size, effect space
		var mesh := BoxMesh.new()
		mesh.size = Vector3(box[3], box[4], box[5])
		mesh.material = plain(Color(0.45, 0.42, 0.38))
		add_mesh(mesh, Transform3D(Basis(), at(box)))


## Effect space (X right, Y up, Z forward) is Godot's with Z turned round.
func at(values: Array) -> Vector3:
	return Vector3(values[0], values[1], -float(values[2]))


func add_mesh(mesh: Mesh, where: Transform3D) -> void:
	var instance := MeshInstance3D.new()
	instance.mesh = mesh
	view.add_child(instance)
	instance.transform = where


func plain(color: Color) -> StandardMaterial3D:
	var material := StandardMaterial3D.new()
	material.albedo_color = color
	return material


func checker_plane(size: Vector2, light := Color(0.30, 0.31, 0.33), dark := Color(0.24, 0.25, 0.27)) -> PlaneMesh:
	var image := Image.create(2, 2, false, Image.FORMAT_RGB8)
	image.fill(light)
	image.set_pixel(0, 0, dark)
	image.set_pixel(1, 1, dark)
	var mesh := PlaneMesh.new()
	mesh.size = size
	var material := plain(Color.WHITE)
	material.albedo_texture = ImageTexture.create_from_image(image)
	material.texture_filter = BaseMaterial3D.TEXTURE_FILTER_NEAREST
	material.uv1_scale = Vector3(size.x / 2.0, size.y / 2.0, 1)
	mesh.material = material
	return mesh


func place_camera(sample: Dictionary, target: Vector3, distance: float) -> void:
	if sample.has("eye"):
		camera.look_at_from_position(at(sample["eye"]), at(sample["look"]), Vector3.UP)
		return
	var yaw := deg_to_rad(sample.get("yaw", 25.0))
	var pitch := deg_to_rad(sample.get("pitch", 15.0))
	var way := Vector3(sin(yaw) * cos(pitch), sin(pitch), cos(yaw) * cos(pitch))
	camera.look_at_from_position(target + way * distance, target, Vector3.UP)


func empty_picture() -> PackedByteArray:
	for frame in 3:
		await process_frame
	return small(picture())


func picture() -> Image:
	RenderingServer.force_draw(false)
	var image := view.get_texture().get_image()
	image.convert(Image.FORMAT_RGB8)
	return image


func final_picture() -> Image:
	var image := picture()
	image.resize(view.size.x / SMOOTH, view.size.y / SMOOTH, Image.INTERPOLATE_BILINEAR)
	return image


func small(image: Image) -> PackedByteArray:
	image.resize(SMALL.x, SMALL.y, Image.INTERPOLATE_BILINEAR)
	return image.get_data()


func play(sample: Dictionary, package: PackedByteArray, times: Array, reduce: bool) -> Array:
	var pictures := []
	var holder := Node3D.new()
	view.add_child(holder)
	player = ClassDB.instantiate(EFFECT) if ClassDB.class_exists(EFFECT) else null
	var missing := CALLS.filter(func(method: String) -> bool: return player == null or not player.has_method(method))
	if not missing.is_empty():
		error = "the plugin has no %s" % (EFFECT if player == null else "%s.%s" % [EFFECT, ", ".join(missing)])
		if player != null:
			player.free()
		holder.queue_free()
		return pictures
	holder.add_child(player)
	player.set_process_internal(false)
	player.set("seed", 1)
	prepare(sample, holder)
	var result := int(player.call("_play_package", package))
	# What other nodes publish (Field Sources, Point Sources) comes in when the player runs with the scene.
	var with_scene: bool = sample.has("source") or sample.has("chandeliers")
	player.set_process_internal(with_scene)
	if result == 0 and not with_scene:
		result = int(player.call("_advance", 0.0))
	var frame := 0
	for time: float in times:
		while result == 0 and frame < roundi(time / STEP):
			result = during(sample, frame * STEP)
			if result == 0 and player.call("is_playing") and not with_scene:
				result = int(player.call("_advance", STEP))
			frame += 1
			await process_frame
		if result != 0:
			error = "result %d at %.2f s: %s" % [result, frame * STEP, str(player.call("get_gpu_error"))]
			break
		pictures.append(small(picture()) if reduce else final_picture())
	if player.call("is_playing"):
		player.call("stop")
	sources.clear()
	holder.queue_free()
	await process_frame
	return pictures


# The box of what changed against the empty scene, as parts of the picture, and the last time something was seen. Of the
# changed pixels 0.5 % on every side stay out: a single spark that flies far does not send the camera away.
func changed_part(empty: PackedByteArray, pictures: Array, times: Array) -> Dictionary:
	var columns := PackedInt32Array()
	var rows := PackedInt32Array()
	columns.resize(SMALL.x)
	rows.resize(SMALL.y)
	var last := 0.0
	for index in pictures.size():
		var data: PackedByteArray = pictures[index]
		if data == empty:
			continue
		var changed := 0
		for y in SMALL.y:
			for x in SMALL.x:
				var i := (y * SMALL.x + x) * 3
				if absi(data[i] - empty[i]) + absi(data[i + 1] - empty[i + 1]) + absi(data[i + 2] - empty[i + 2]) > CHANGE:
					columns[x] += 1
					rows[y] += 1
					changed += 1
		if changed > 5:
			last = times[index]
	var across := middle_range(columns)
	var down := middle_range(rows)
	return {"last": last, "box": Rect2(across.x / SMALL.x, down.x / SMALL.y, (across.y - across.x) / SMALL.x, (down.y - down.x) / SMALL.y)}


func middle_range(counts: PackedInt32Array) -> Vector2:
	var total := 0
	for count in counts:
		total += count
	if total == 0:
		return Vector2.ZERO
	var before := 0
	var first := -1
	var end := counts.size()
	for index in counts.size():
		before += counts[index]
		if first < 0 and before > total * 0.005:
			first = index
		if before >= total * 0.995:
			end = index + 1
			break
	return Vector2(first, end)


# --- What a game would give the effect ---------------------------------------------------------------------------------
func prepare(sample: Dictionary, holder: Node3D) -> void:
	if sample.has("meshes"):   # the length of their sides
		var material := ShaderMaterial.new()
		material.shader = Shader.new()
		material.shader.code = UNLIT
		var cube := BoxMesh.new()
		cube.size *= float(sample["meshes"])
		var ball := SphereMesh.new()
		ball.radius *= float(sample["meshes"])
		ball.height *= float(sample["meshes"])
		player.call("set_material_binding", "builtin:unlit-color", material)
		player.call("set_mesh_binding", "/Engine/BasicShapes/Cube.Cube", cube)
		player.call("set_mesh_binding", "/Engine/BasicShapes/Sphere.Sphere", ball)
	if sample.has("spline"):
		var path := Path3D.new()
		path.curve = Curve3D.new()
		for knot: Array in sample["spline"]["knots"]:
			path.curve.add_point(at(knot), Vector3(-0.8, 0, 0), Vector3(0.8, 0, 0))
		holder.add_child(path)
		player.call("set_point_set_splines", sample["spline"]["slot"], [path])
	if sample.has("source"):
		var source: Node3D = ClassDB.instantiate("LiberaFieldSource")
		source.set("tags", PackedStringArray([sample["source"]["tag"]]))
		source.set("radius", sample["source"]["radius"])
		holder.add_child(source)
		sources.append(source)
	for place: Array in sample.get("chandeliers", []):
		var source: Node3D = ClassDB.instantiate("LiberaPointSource")
		var points := PackedVector3Array()
		if str(sample["shared"]).ends_with("Chain"):
			var mass := []
			for point in 16:
				points.append(Vector3(point * 0.1, 0, 0))
				mass.append(Vector4(0.0 if point == 0 else 1.0, 0, 0, 0))
			source.set("local_points", points)
			source.call("set_point_attribute", "InvMass", mass)
		else:
			for candle in 8:
				points.append(Vector3(cos(candle * TAU / 8.0), 0, sin(candle * TAU / 8.0)) * 0.5)
			source.set("local_points", points)
		source.set("shared_name", sample["shared"])
		source.position = at(place)
		holder.add_child(source)
	give(sample, 0.0)


func during(sample: Dictionary, time: float) -> int:
	give(sample, time)
	for signal_at: Array in sample.get("signals", []):   # name, time, x, y, z
		if absf(time - float(signal_at[1])) < STEP * 0.5:
			var result := int(player.call("send_signal", signal_at[0], at(signal_at.slice(2))))   # a place in the world
			if result != 0:
				return result
	return 0


func give(sample: Dictionary, time: float) -> void:
	for source: Node3D in sources:   # goes through the effect in six seconds
		var way: Dictionary = sample["source"]
		source.position = at(way["from"]).lerp(at(way["to"]), clampf(time / 6.0, 0.0, 1.0))
	if sample.has("points"):         # rings of bullets that fly outwards
		var points := PackedVector3Array()
		for ring in 6:
			var radius := fmod(time * 1.5 + ring, 6.0)
			for bullet in 36:
				var angle := bullet * TAU / 36.0 + ring * 0.3
				points.append(Vector3(cos(angle) * radius, sin(angle) * radius, 0))
		player.call("set_point_set_points", sample["points"], points, PackedColorArray())


# --- The sheets --------------------------------------------------------------------------------------------------------
func write_sheet(sheet: Dictionary, plan: Dictionary) -> void:
	const TITLE := 84
	const NAME := 46
	const GAP := 4
	const BETWEEN := 36
	var size := Vector2i(int(plan["width"]), int(plan["height"]))
	var count: int = MOMENTS.size()
	var columns := int(sheet["columns"])
	var wide := count * (size.x + GAP) - GAP
	var rows := ceili(sheet["rows"].size() / float(columns))
	var page := SubViewport.new()
	page.size = Vector2i(columns * wide + (columns + 1) * BETWEEN, TITLE + rows * (size.y + NAME) + GAP)
	page.disable_3d = true
	page.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(page)
	var paper := ColorRect.new()
	paper.color = Color(0.07, 0.07, 0.08)
	paper.size = page.size
	page.add_child(paper)
	write_text(page, sheet["title"], Vector2(BETWEEN, 16), 40, Color.WHITE)
	for index: int in sheet["rows"].size():
		var row: Dictionary = sheet["rows"][index]
		var corner := Vector2(BETWEEN + index / rows * (wide + BETWEEN), TITLE + index % rows * (size.y + NAME))
		for moment in count:
			var image := Image.new()
			var path := "%s_%d.png" % [row["picture"], moment]
			if FileAccess.file_exists(path) and image.load(path) == OK:
				var rect := TextureRect.new()
				rect.texture = ImageTexture.create_from_image(image)
				rect.position = corner + Vector2(moment * (size.x + GAP), 0)
				page.add_child(rect)
		var below := corner + Vector2(4, size.y + 2)
		write_text(page, row["name"], below, 27, Color.WHITE)
		write_text(page, row["note"], below + Vector2(480, 5), 21, Color(0.72, 0.76, 0.82))
	for frame in 4:
		await process_frame
	RenderingServer.force_draw(false)
	page.get_texture().get_image().save_jpg(sheet["file"], 0.92)
	page.queue_free()
	await process_frame


func write_text(page: Node, text: String, where: Vector2, size: int, color: Color) -> void:
	var label := Label.new()
	label.text = text
	label.position = where
	label.add_theme_font_size_override("font_size", size)
	label.add_theme_color_override("font_color", color)
	page.add_child(label)
