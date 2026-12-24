extends SceneTree

# #348 The HitShield sample on an owner that is moved, turned and scaled: the shield is there and quiet, a hit lights the tiles
# around its place first, then those further away, two hits have their own waves, and after a second the picture is the quiet one.

const STEP := 1.0 / 60.0
const SIZE := 480

var view: SubViewport
var camera: Camera3D
var player: Node


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	view = SubViewport.new()
	view.size = Vector2i(SIZE, SIZE)
	view.own_world_3d = true
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(view)
	var surroundings := WorldEnvironment.new()
	surroundings.environment = Environment.new()
	surroundings.environment.background_mode = Environment.BG_COLOR
	surroundings.environment.background_color = Color(0.1, 0.1, 0.12)
	view.add_child(surroundings)
	camera = Camera3D.new()
	view.add_child(camera)
	camera.fov = 40.0
	camera.look_at_from_position(Vector3(5, 5, 9), Vector3(5, 2.4, 0), Vector3.UP)
	camera.make_current()

	var owner := Node3D.new()
	view.add_child(owner)
	owner.transform = Transform3D(Basis(Vector3.UP, 1.04).scaled(Vector3.ONE * 1.3), Vector3(5, 1, 0))
	player = ClassDB.instantiate(&"LiberaFxEffect")
	owner.add_child(player)
	player.set_process_internal(false)
	player.set("seed", 1)
	if not check(int(player.call("_play_package", FileAccess.get_file_as_bytes("res://HitShield.lfxp"))) == 0, "HitShield plays"):
		return
	player.set_process_internal(false)
	var quiet := await picture_after(3, "quiet")
	var front := light(quiet, around(hit_place(Vector3(0, 0.3, 1))))
	print("OBS: the quiet shield %.3f on %.3f" % [front, light(quiet, Rect2i(0, 0, 40, 40))])
	if not check(front > light(quiet, Rect2i(0, 0, 40, 40)) + 0.05, "the shield is seen without a hit"):
		return

	# A hit low on the left side, on the surface of the dome: its radius is 2 m times the scale.
	var low := hit(Vector3(-0.75, 0.35, 0.56))
	var near := await picture_after(5, "hit-05")
	var top := around(hit_place(Vector3(0.1, 0.95, 0.3)))
	print("OBS: at the hit %.3f, before %.3f; above %.3f, before %.3f" % [light(near, low), light(quiet, low), light(near, top), light(quiet, top)])
	if not check(light(near, low) > light(quiet, low) * 1.5, "the tiles where the hit was light up"):
		return
	if not check(absf(light(near, top) - light(quiet, top)) < 0.01, "the wave has not come far yet"):
		return
	var later := await picture_after(28, "hit-33")
	print("OBS: later, at the hit %.3f, above %.3f" % [light(later, low), light(later, top)])
	if not check(light(later, low) < light(near, low) and light(later, top) > light(quiet, top) + 0.01, "the wave has gone on from the hit"):
		return
	# A second hit while the first is on its way.
	var right := hit(Vector3(0.7, 0.45, 0.55))
	var both := await picture_after(5, "both")
	if not check(light(both, right) > light(quiet, right) * 1.5, "the second hit has its own wave"):
		return
	var after := await picture_after(70, "after")
	var rest := 0.0
	for y in range(0, SIZE, 4):
		for x in range(0, SIZE, 4):
			rest = maxf(rest, absf(after.get_pixel(x, y).b - quiet.get_pixel(x, y).b))
	if not check(rest < 0.02, "nothing is left of the hits, and the shield stays (%.3f)" % rest):
		return
	print("PASS: hit shield")
	quit(0)


## The place in the world of a direction from the middle of the shield, as the player's parent has it.
func hit_place(direction: Vector3) -> Vector3:
	return Vector3(5, 1, 0) + direction.normalized() * 2.0 * 1.3


func hit(direction: Vector3) -> Rect2i:
	check(player.call("send_signal", "ShieldHit", hit_place(direction)) == 0, "the shield takes a hit")
	return around(hit_place(direction))


func around(place: Vector3) -> Rect2i:
	var at := Vector2i(camera.unproject_position(place))
	return Rect2i(at - Vector2i(20, 20), Vector2i(40, 40)).intersection(Rect2i(0, 0, SIZE, SIZE))


func picture_after(steps: int, name: String) -> Image:
	for step in steps:
		check(int(player.call("_advance", STEP)) == 0, "a step: " + str(player.call("get_gpu_error")))
	for frame in 3:
		await process_frame
	RenderingServer.force_draw(false)
	var image := view.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(image, name)
	image.convert(Image.FORMAT_RGB8)
	return image


func light(image: Image, part: Rect2i) -> float:
	var sum := 0.0
	for y in range(part.position.y, part.end.y):
		for x in range(part.position.x, part.end.x):
			sum += image.get_pixel(x, y).get_luminance()
	return sum / maxi(part.get_area(), 1)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
