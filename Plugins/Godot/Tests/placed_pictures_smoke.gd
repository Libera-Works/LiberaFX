extends SceneTree

# Pairs of plays that must give the same picture (Tests/PlacedPicturesFixture.cs, --effect-node-fixtures), as Unity's
# LiberaPlacedPicturesVerification and Unreal's Libera.Runtime.PlacedPictures:
#  - #377: an effect with Point Sets, topologies or constraints whose owner stands at a place, and the same effect in an
#    Effect node whose Matrix is that place.
#  - #408: a half transparent ribbon of a GPU particle at the origin and 1000 m from it, without dots where its pieces meet.

const SIZE := 640


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	var directory := OS.get_environment("LIBERAFX_EFFECT_NODE_FIXTURES")
	var lines := FileAccess.get_file_as_string(directory.path_join("placed-pictures.txt")).strip_edges().split("\n")
	if not check(lines.size() >= 3 and lines.size() % 3 == 0, "placed-pictures.txt names pairs"):
		return
	var failed := false
	for line in range(0, lines.size(), 3):
		var setup := lines[line].strip_edges().split(" ")
		var pictures: Array[PackedFloat32Array] = []
		for play in [1, 2]:
			var picture := await draw(directory, setup, lines[line + play].strip_edges().split(" "), "%s-%d" % [setup[1], play])
			if picture.is_empty():
				return
			pictures.append(picture)
		var covered := 0
		var different := 0
		for pixel in range(SIZE * SIZE):
			if maxf(pictures[0][pixel], pictures[1][pixel]) > 0.1:
				covered += 1
			if absf(pictures[0][pixel] - pictures[1][pixel]) > 0.1:
				different += 1
		var spots := [dots(pictures[0]), dots(pictures[1])]
		print("OBS: %s: %d pixels drawn, %d differ, dots %d and %d" % [setup[1], covered, different, spots[0], spots[1]])
		for item in [[covered > 300, "%s is drawn (%d pixels)" % [setup[1], covered]],
				[different * 50 <= covered, "%s looks the same in both plays (%d of %d pixels differ)" % [setup[1], different, covered]],
				[spots[1] <= spots[0] + 10, "%s has no dots of its own in the second play (%d, %d)" % [setup[1], spots[0], spots[1]]]]:
			if not item[0]:
				failed = true
				push_error(item[1])
	if failed:
		quit(1)
		return
	print("PASS: Godot draws placed effects like the ones that stand there, and a ribbon 1000 m away like a near one")
	quit(0)


# The picture of one play, seen from behind and above: the largest colour channel, 0 to 1.
func draw(directory: String, setup: PackedStringArray, words: PackedStringArray, label: String) -> PackedFloat32Array:
	var nothing := PackedFloat32Array()
	var bytes := FileAccess.get_file_as_bytes(directory.path_join(words[1]))
	if not check(not bytes.is_empty(), words[1] + " exists"):
		return nothing
	var viewport := SubViewport.new()
	viewport.size = Vector2i(SIZE, SIZE)
	viewport.own_world_3d = true
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-90, 0, 0)
	viewport.add_child(light)
	var plain := Environment.new()
	plain.background_mode = Environment.BG_COLOR
	plain.background_color = Color.BLACK
	plain.ambient_light_source = Environment.AMBIENT_SOURCE_DISABLED
	plain.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	plain.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var camera := Camera3D.new()
	camera.environment = plain
	camera.fov = 40
	viewport.add_child(camera)
	var target := place(words, 5) + place(setup, 4)
	var distance := float(setup[3]) / (2.0 * tan(deg_to_rad(20.0)))
	camera.look_at_from_position(target + distance * Vector3(0, sin(deg_to_rad(25.0)), cos(deg_to_rad(25.0))), target)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(player)
	player.position = place(words, 2)
	if not check(player._play_package(bytes) == 0, words[1] + " plays: " + str(player.get_gpu_error())):
		return nothing
	player.set_process_internal(false)
	if not check(player._advance(0.0) == 0, "The effect starts"):
		return nothing
	for step in range(int(setup[2])):
		if not check(player._advance(1.0 / 60.0) == 0, "%s advances step %d: %s" % [label, step, player.get_gpu_error()]):
			return nothing
		await process_frame
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	var image: Image = load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), label)
	player.stop()
	viewport.queue_free()
	await process_frame
	var picture := PackedFloat32Array()
	for y in range(SIZE):
		for x in range(SIZE):
			var color := image.get_pixel(x, y)
			picture.append(maxf(color.r, maxf(color.g, color.b)))
	return picture


# Three words of a line from the effect's axes; its forward is Godot's -Z.
func place(words: PackedStringArray, at: int) -> Vector3:
	return Vector3(float(words[at]), float(words[at + 1]), -float(words[at + 2]))


# Pixels far darker or far brighter than all four neighbours, inside the shape.
func dots(picture: PackedFloat32Array) -> int:
	var count := 0
	for y in range(1, SIZE - 1):
		for x in range(1, SIZE - 1):
			var at := y * SIZE + x
			var low := minf(minf(picture[at - 1], picture[at + 1]), minf(picture[at - SIZE], picture[at + SIZE]))
			if low <= 0.1:
				continue
			var high := maxf(maxf(picture[at - 1], picture[at + 1]), maxf(picture[at - SIZE], picture[at + SIZE]))
			if picture[at] < low - 0.08 or picture[at] > high + 0.08:
				count += 1
	return count


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
