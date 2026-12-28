extends SceneTree

# #574 (docs/design/playback-object.md §3 and §4): the events come after the advance and before the picture of the same frame, and a
# handler may do anything. playback-pair.lfxp sends a Signal in its first frame; ReferenceFire.lfxp only draws.

const PackageScript := preload("res://liberafx_package.gd")
const SIZE := 96
const WORLD := "__LiberaFxSharedWorld"

var failures := 0
var viewport: SubViewport
var pictures := {} # by process frame


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	scene()
	await reaches_the_picture()
	await ends_the_world()
	await steps_by_hand()
	await frees_while_drawing()
	if failures == 0:
		print("PASS: handlers of a frame reach its picture, end its world and step effects by hand")
	quit(1 if failures > 0 else 0)


func scene() -> void:
	viewport = SubViewport.new()
	viewport.size = Vector2i(SIZE, SIZE)
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	viewport.world_3d.environment = environment
	var camera := Camera3D.new()
	camera.position = Vector3(0, 1, 6)
	viewport.add_child(camera)
	camera.make_current()


# The handler of one effect moves a box and stops another effect: the picture of that frame shows both.
func reaches_the_picture() -> void:
	var box := MeshInstance3D.new()
	box.mesh = BoxMesh.new()
	var blue := StandardMaterial3D.new()
	blue.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	blue.albedo_color = Color.BLUE
	box.material_override = blue
	box.position = Vector3(0, 1, 100) # behind the camera
	viewport.add_child(box)
	var drawn := effect_of("ReferenceFire")
	RenderingServer.frame_post_draw.connect(keep_picture)
	drawn.play()
	for frame in 60:
		await process_frame
	await RenderingServer.frame_post_draw
	var before := light(pictures[pictures.keys().max()])
	check(before.r > 1.0 and before.b < before.r, "the first effect is drawn: %s" % before)
	var told := [-1]
	var second := effect_of("playback-pair")
	second.signal_received.connect(func(_event: RefCounted) -> void:
		if told[0] >= 0:
			return
		told[0] = Engine.get_process_frames()
		drawn.stop()
		box.position = Vector3(0, 1, 0))
	second.play()
	while told[0] < 0:
		await process_frame
	await process_frame
	if check(pictures.has(told[0]), "a picture of the frame of the handler"):
		var picture: Image = pictures[told[0]]
		load("res://liberafx_test_capture.gd").save(picture, "handler")
		var after := light(picture)
		check(after.b > 1.0, "the box that the handler moved is in it: %s" % after)
		check(after.r < 0.1, "the effect that the handler stopped is not: %s, before %s" % [after, before])
	RenderingServer.frame_post_draw.disconnect(keep_picture)
	for node: Node in [drawn, second, box]:
		node.free()


# The effects go on in a new one, and what was not told yet comes with its next frame.
func ends_the_world() -> void:
	var first := effect_of("playback-pair")
	var second := effect_of("playback-pair")
	var heard: Array[String] = []
	first.signal_received.connect(func(event: RefCounted) -> void:
		heard.append("first " + event.name)
		if heard.size() == 1:
			root.get_node(WORLD).free())
	second.signal_received.connect(func(event: RefCounted) -> void: heard.append("second " + event.name))
	first.play()
	second.play()
	for frame in 4:
		await process_frame
	check(heard == ["first born", "first heard", "second born", "second heard"], "every Signal once, in its order: %s" % [heard])
	check(root.has_node(WORLD) and first.is_playing() and second.is_playing(), "both go on in a new world")
	var time := first.get_effect_time()
	await process_frame
	check(first.get_effect_time() > time, "with their time")
	first.free()
	second.free()


# What a step by hand inside a handler sends comes after the handler.
func steps_by_hand() -> void:
	var first := effect_of("playback-pair")
	var second := effect_of("playback-pair")
	var heard: Array[String] = []
	first.signal_received.connect(func(event: RefCounted) -> void:
		heard.append(event.name)
		if event.name == "born":
			second.play()
			second.set_process_internal(false)
			check(second._advance(0.5) == 0 and is_equal_approx(second.get_effect_time(), 0.5), "a step inside a handler")
			heard.append("stepped"))
	second.signal_received.connect(func(event: RefCounted) -> void: heard.append("second " + event.name))
	first.play()
	for frame in 3:
		await process_frame
	check(heard == ["born", "stepped", "heard", "second born", "second heard"], "one handler at a time: %s" % [heard])
	first.free()
	second.free()


# Drawing adds nodes, and node_added is the game's: it frees the effect that would be drawn next, and restarts the one after it.
func frees_while_drawing() -> void:
	var effects: Array[LiberaFxEffect] = []
	for name: String in ["scope-draws", "ReferenceFire", "ReferenceFire"]:
		effects.append(effect_of(name))
	var first := effects[0]
	var second := effects[1]
	var third := effects[2]
	for effect in effects:
		effect.play()
	var done := [false]
	var result := [0]
	var on_added := func(node: Node) -> void:
		if done[0] or not first.is_ancestor_of(node) or not third.is_playing():
			return
		done[0] = true
		second.free()
		third.restart()
		result[0] = third._advance(0.5)
	node_added.connect(on_added)
	for frame in 60:
		first.send_signal("place", Vector3.ZERO) # a group begins in the next frame
		await process_frame
		if done[0]:
			break
	node_added.disconnect(on_added)
	check(done[0], "a scope that began has added a node")
	check(result[0] != 0 and third.get_effect_time() < 0.4, "a step by hand is refused meanwhile: %d" % result[0])
	for frame in 3:
		await process_frame
	check(not is_instance_valid(second) and first.is_playing() and third.is_playing(), "the others go on")
	check(third.get_effect_time() > 0, "the restarted one with its time")
	first.free()
	third.free()


func effect_of(name: String) -> LiberaFxEffect:
	var effect := LiberaFxEffect.new()
	effect.autoplay = false
	var package: Resource = PackageScript.new()
	package.package_bytes = FileAccess.get_file_as_bytes("res://%s.lfxp" % name)
	effect.package = package
	viewport.add_child(effect)
	return effect


func keep_picture() -> void:
	pictures[Engine.get_process_frames()] = viewport.get_texture().get_image()


# The sum of each channel over the picture.
func light(picture: Image) -> Color:
	var sum := Color(0, 0, 0, 1)
	for y in SIZE:
		for x in SIZE:
			var pixel := picture.get_pixel(x, y)
			sum.r += pixel.r
			sum.g += pixel.g
			sum.b += pixel.b
	return sum


func check(condition: bool, what: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + what)
	return condition
